# USRP B210 802.11b DSSS RID 解碼流程

本文件只描述目前使用的 USRP B210 接收與 DSSS/DBPSK 解碼路徑。

## 簡報總覽

```mermaid
flowchart LR
    A["USRP B210<br/>2.437 GHz RF"] --> B["Complex IQ<br/>Sampling"]
    B --> C["Rate Normalization<br/>& Burst Detection"]
    C --> D["DSSS Synchronization<br/>& Despreading"]
    D --> E["DBPSK Demodulation<br/>& Descrambling"]
    E --> F["PLCP / SFD<br/>& FCS Validation"]
    F --> G["802.11 Beacon<br/>& OpenDroneID Parsing"]
    G --> H["MAC / PSDU<br/>PCAP & RID Output"]

    classDef rf fill:#FFF2CC,stroke:#C58A00,stroke-width:2px,color:#3D2A00
    classDef phy fill:#EAF2FF,stroke:#3973C6,stroke-width:2px,color:#172B4D
    classDef mac fill:#E8F5E9,stroke:#388E3C,stroke-width:2px,color:#173A19
    class A,B rf
    class C,D,E,F phy
    class G,H mac
```

## 中間處理詳細流程

```mermaid
flowchart TB
    subgraph S1["1. RF 與 IQ 接收"]
        direction LR
        A1["B210 RX2<br/>中心頻率 2.437 GHz<br/>頻寬 20 MHz"]
        A2["UHD Continuous RX<br/>sc16 → fc32 Complex IQ"]
        A3["累積 IQ chunk<br/>預設約 0.1024 秒"]
        A4["20.8 MS/s → 20 MS/s<br/>取樣率正規化"]
        A1 --> A2 --> A3 --> A4
    end

    subgraph S2["2. 訊號區段偵測"]
        direction LR
        B1["CUDA Power Estimation<br/>每 400 samples 一個 power bin"]
        B2{"連續高功率區段<br/>至少 8 bins？"}
        B3["擷取候選 burst<br/>前後各保留 4000 samples"]
        B1 --> B2
        B2 -- Yes --> B3
    end

    subgraph S3["3. DSSS 同步與解展頻"]
        direction LR
        C1["20 MS/s → 11 MS/s<br/>polyphase resampling"]
        C2["11-chip Barker<br/>correlation / despreading"]
        C3["比較 11 個 chip phases<br/>選擇能量最高的 symbol timing"]
        C1 --> C2 --> C3
    end

    subgraph S4["4. DBPSK 解調與位元還原"]
        direction LR
        D1["相鄰 symbols<br/>differential correlation"]
        D2["估計並補償<br/>phase step"]
        D3["DBPSK hard decision<br/>轉成 0 / 1 bits"]
        D4["7-bit descrambler<br/>還原傳送位元"]
        D1 --> D2 --> D3 --> D4
    end

    subgraph S5["5. 802.11b PHY frame 驗證"]
        direction LR
        E1["搜尋 Long SFD<br/>建立 frame boundary"]
        E2{"PLCP SIGNAL = 0x0A<br/>且 length 合理？"}
        E3["依 PLCP length<br/>bits → PSDU bytes"]
        E4{"CRC32 / FCS<br/>正確？"}
        E1 --> E2
        E2 -- Yes --> E3 --> E4
    end

    subgraph S6["6. MAC 與 OpenDroneID 解析"]
        direction LR
        F1{"802.11 Management<br/>Beacon frame？"}
        F2["讀取 source MAC、SSID<br/>與 Information Elements"]
        F3{"找到 Vendor IE 221<br/>FA:0B:BC:0D？"}
        F4["解析 ODID Message Pack<br/>message size / quantity"]
        F5["Type 0：UAS ID<br/>Type 1：Latitude / Longitude"]
        F6{"ID 與 Location<br/>都有取得？"}
        F1 -- Yes --> F2 --> F3
        F3 -- Yes --> F4 --> F5 --> F6
    end

    subgraph S7["7. 解碼結果與原始 frame 輸出"]
        direction LR
        G1["建立 RidPosition<br/>ID / lat / lon / counter / sample"]
        G2["保留原始 PSDU<br/>position.psdu"]
        G3["ID + counter + 座標<br/>重複資料過濾"]
        G4["輸出 RID JSON<br/>並寫入 Radiotap PCAP"]
        G1 --> G2 --> G3 --> G4
    end

    X["丟棄候選資料<br/>繼續下一個 burst / chunk"]

    A4 --> B1
    B2 -- No --> X
    B3 --> C1
    C3 --> D1
    D4 --> E1
    E2 -- No --> X
    E4 -- Yes --> F1
    E4 -- No --> X
    F1 -- No --> X
    F3 -- No --> X
    F6 -- Yes --> G1
    F6 -- No --> X

    classDef acquisition fill:#FFF2CC,stroke:#C58A00,stroke-width:1.5px,color:#3D2A00
    classDef phy fill:#EAF2FF,stroke:#3973C6,stroke-width:1.5px,color:#172B4D
    classDef mac fill:#E8F5E9,stroke:#388E3C,stroke-width:1.5px,color:#173A19
    classDef reject fill:#FDECEC,stroke:#C62828,stroke-width:1.5px,color:#5A1111
    class A1,A2,A3,A4 acquisition
    class B1,B2,B3,C1,C2,C3,D1,D2,D3,D4,E1,E2,E3,E4 phy
    class F1,F2,F3,F4,F5,F6,G1,G2,G3,G4 mac
    class X reject
```

## 各階段在做什麼

1. **RF 與 IQ 接收**
   B210 的 RX2 鎖定 Wi-Fi channel 6（2.437 GHz），以 20.8 MS/s 接收。UHD
   傳輸格式是 `sc16`，程式端取得 `fc32` 複數 IQ。IQ 的 I 與 Q 分別保存訊號的
   同相與正交分量，讓後續可以計算振幅及相位。

2. **取樣率正規化與排程**
   共用 B210 路徑先將 20.8 MS/s 轉成解碼器使用的 20 MS/s，再把預設約
   0.1024 秒的資料交給背景解碼執行緒。解碼 queue 最多保留 8 個工作；滿載時
   會丟棄最舊的 chunk。

3. **找出可能包含封包的 burst**
   CUDA 將每 400 個 IQ samples 計算成一個平均功率值。程式只處理連續高於
   threshold、而且至少 8 個 power bins 長的區段，並在區段前後各多保留
   4000 samples，避免切掉封包的前導碼或尾端。

4. **DSSS 同步與解展頻**
   候選 burst 先由 20 MS/s 轉成 11 MS/s，對應 802.11b 的 11 Mchip/s。
   每個資料 symbol 使用 11-chip Barker code。程式測試 11 種 chip phase，
   對每組做 Barker correlation，選出相關能量最高的一組作為 symbol timing。

5. **DBPSK 解調與 descrambling**
   程式將相鄰 symbols 做差分相關，以相位是否翻轉判定 DBPSK bit；接著估計
   phase step 並補償，再執行 hard decision。得到的 bits 還要通過 7-bit
   descrambler，才能恢復 802.11b 傳送前的位元內容。

6. **SFD、PLCP 與 FCS 驗證**
   descramble 後搜尋 Long SFD 來決定 frame 邊界。程式要求 PLCP SIGNAL 為
   `0x0A`（1 Mb/s），並用 PLCP length 取出 PSDU。PSDU 尾端的 FCS 會與程式
   計算的 CRC32 比較；不一致就丟棄。

7. **MAC 與 OpenDroneID 解析**
   通過 FCS 的資料必須是 802.11 Beacon。程式讀取 source MAC、SSID 與
   Information Elements，尋找 ID 221、識別值 `FA:0B:BC:0D` 的 Vendor IE，
   再解析 OpenDroneID Message Pack。目前輸出要求同時取得 Type 0 UAS ID 與
   Type 1 經緯度。

8. **原始 PSDU 與 RID 結果輸出**
   成功結果保存為 `RidPosition`，同時保留原始 `psdu`。程式先依 ID、counter
   與座標去除重複資料，再將 RID 位置送成 localhost UDP JSON；原始 PSDU
   則加上 Radiotap header 寫入 `/tmp/b210-rid-live.pcap`，供 PCAP/tshark
   檢視與交叉驗證。

## 程式碼依據

- B210、UHD、chunk 與 decoder queue：`src/runtime/usrp_wifi_rid_rx.cpp`
- CUDA power bins：`/home/user/rid_position_simulator/native_receiver/cuda_power.cu`
- DSSS/DBPSK、SFD、PLCP 與 FCS：
  `/home/user/rid_position_simulator/native_receiver/rid_usrp_receiver.cpp`
- MAC、OpenDroneID、PSDU 與 PCAP 輸出：同一個 `rid_usrp_receiver.cpp`
