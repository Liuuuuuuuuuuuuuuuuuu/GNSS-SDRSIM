# 開發與執行環境

## 已驗證組合

本分支曾在以下開發環境完成乾淨建置與自動測試：

| 項目 | 已驗證版本 |
|---|---|
| 作業系統 | Ubuntu 26.04 LTS（WSL2） |
| GCC / G++ | 15.2.0 |
| CUDA Toolkit / nvcc | 12.4 |
| Qt | 6.10.2 |
| UHD | 4.9.0.1 |
| 語言標準 | C11、C++17 |

這是已驗證組合，不代表最低版本保證。CUDA driver、Toolkit、GPU architecture
必須彼此相容；USRP、Wi-Fi monitor mode 與 Bluetooth HCI 仍須在目標硬體上
另行驗證。

## 必要與選用相依

| 套件／工具 | 用途 | 必要性 |
|---|---|---|
| GCC、G++、GNU Make | C/C++ build | 必要 |
| CUDA Toolkit、`nvcc`、`libcudart` | CUDA signal generation | 必要 |
| Qt 6 Widgets/Network | GUI、HTTP map/route | 必要 |
| UHD headers/library | USRP runtime | 必要 |
| BlueZ development headers | BLE bridge build | 必要 |
| `ccache` | 加速重編譯 | 選用 |
| `uhd-host`, `usbutils` | USRP discovery/diagnostics | 實機建議 |
| `iw`, `tshark` | Wi-Fi Remote ID | 功能選用 |
| `bluez` | BLE Remote ID | 功能選用 |
| `dpkg-deb` | Debian package | 打包選用 |
| AppImage tools | AppImage package | 打包選用 |

Makefile 優先使用 Qt 6，找不到時才嘗試 Qt 5。請執行 `make check-deps`，不要依
套件版本名稱（例如不存在的 `libboost-system1.90-dev`）猜測依賴。本分支不需要
Boost.System。

## BNC 星曆資料與 `BRDM` 掛載

GNSS-SDRSIM 使用 [BKG Ntrip Client (BNC)](https://igs.bkg.bund.de/ntrip/bnc)
自動取得廣播星曆，而不將星曆檔包入原始碼或建置產物。專案的固定資料源為：

| BNC 設定 | 值 |
|---|---|
| Caster / host | `products.igs-ip.net` |
| Port | `443` |
| Mountpoint | `BCEP00BKG0` |
| 輸出週期 | 每小時一份 |
| RINEX 版本 | 4 |
| 本地輸出目錄 | `<GNSS-SDRSIM repository>/BRDM/` |

因此，一套可完整
執行訊號模擬的環境除了編譯相依外，還必須具備：

- 可連線上述 caster/mountpoint 的 BNC 帳號或存取憑證；
- 從官方下載頁安裝的 BNC 本地程式；
- 已完成的本機認證及自動掛載設定；
- 可供程式讀取的專案內 `BRDM/` 目錄。

本專案約定的星曆根目錄為：

```text
<GNSS-SDRSIM repository>/BRDM/
```

設定 BNC 時，應將上述絕對路徑指定為每小時 RINEX 4 檔案的輸出目錄。例如 repository
位於 `/home/user/GNSS-SDRSIM` 時，目標路徑就是
`/home/user/GNSS-SDRSIM/BRDM`。實際登入、自動啟動及檔名設定應以 BNC 官方文件
為準；本專案不保存也不代管 BNC 憑證。

掛載完成後可先做唯讀檢查：

```bash
test -d BRDM
find BRDM -maxdepth 2 -type f -name '*.rnx' -print -quit
test -r BRDM
```

第二個命令沒有輸出時，表示目前在兩層目錄範圍內沒有找到未壓縮的 `.rnx`
檔案；應先檢查 BNC 帳號權限、caster/mountpoint 連線狀態、RINEX 4 每小時輸出與
本地目錄配置，再啟動
模擬。若掛載程式採用其他副檔名或更深的日期目錄，亦須確認程式的 RINEX catalog
搜尋規則與實際版面一致。

`BRDM/` 內的 RINEX、壓縮檔及掛載產物是外部執行資料，不是專案原始碼。不得
提交 BNC 帳號、密碼、token、cookie 或客戶端私有設定；測試報告只應記錄可公開
的資料來源識別、檔名、時間、RINEX hash 與 age。

## Ubuntu 安裝

```bash
sudo apt update
sudo apt install -y \
  build-essential ccache pkg-config \
  qt6-base-dev qt6-base-dev-tools \
  libuhd-dev uhd-host \
  libbluetooth-dev bluez \
  usbutils iw tshark
```

CUDA Toolkit 應依 [NVIDIA CUDA 安裝文件](https://docs.nvidia.com/cuda/)選擇與
driver 相容的版本。WSL2 使用者應安裝 Windows 端 NVIDIA driver，不要在 WSL
內安裝 Linux display driver。

## GPU architecture

build rules 會查詢：

```bash
nvcc --list-gpu-code
```

目前對應：

| GPU 世代 | Compute capability target | Binary |
|---|---:|---|
| Pascal / GTX 10 | `sm_61` | `gnss-sim-pascal` |
| Turing / RTX 20 | `sm_75` | `gnss-sim-turing` |
| Ampere / RTX 30 | `sm_86` | `gnss-sim-ampere` |
| Ada / RTX 40 | `sm_89` | `gnss-sim-ada` |
| Blackwell / RTX 50 | `sm_120` / `sm_121` | `gnss-sim-blackwell` |

只有目前 Toolkit 支援的 target 會被加入。檢查方式：

```bash
make check-gpu-series-support
make cuda-doctor
```

`CUDA_DISABLE_JIT=1` 或 `CUDA_DISABLE_PTX_JIT=1` 會停用 PTX JIT fallback。
`BDS_ENFORCE_CUDA_SMOKE=1` 可讓 CUDA probe 失敗時阻止主程式啟動。

## 建置變數

可透過 make command line 覆寫：

| 變數 | 預設值 | 說明 |
|---|---|---|
| `CC`, `CXX` | `gcc`, `g++` | host compiler |
| `NVCC` | PATH 中的 `nvcc` | CUDA compiler |
| `CUDA_PATH` | 從 `NVCC` 推導 | CUDA root |
| `CUDA_LIB_DIR` | 自動偵測 | `libcudart` 所在目錄 |
| `BIN_DIR` | `bin` | executable output |
| `OBJ_DIR` | `build` | object/dependency output |
| `JOBS` | `nproc` | parallel jobs |
| `GNSS_LAUNCHER` | `gnss-sim` | launcher output |

例如隔離建置：

```bash
tmp="$(mktemp -d)"
make OBJ_DIR="$tmp/obj" BIN_DIR="$tmp/bin" \
  GNSS_LAUNCHER="$tmp/gnss-sim" -j"$(nproc)"
```

## Runtime 環境變數

常用變數如下；完整可調參數以 launcher 和 runtime source 為準。

### 主程式與 CUDA

| 變數 | 作用 |
|---|---|
| `GNSS_DEFAULT_SIGNAL_MODE` | `mixed` 或 `bds` |
| `BDS_DEFAULT_SIGNAL_MODE` | 舊名稱，保留相容 |
| `BDS_ENFORCE_CUDA_SMOKE` | CUDA probe 失敗時阻止啟動 |
| `CUDA_DISABLE_JIT` | 停用 CUDA JIT |
| `CUDA_DISABLE_PTX_JIT` | 停用 PTX JIT |
| `BDS_GUI_MAP_PERF` | 輸出 map performance diagnostics |
| `BDS_RINEX_MAX_AGE_HOURS` | RINEX 最大允許年齡 |
| `GNSS_IQ_RECORD` | 設為 `1`/`true`/`yes`/`on` 啟用 START-to-STOP IQ 備份 |
| `GNSS_IQ_RECORD_DIR` | IQ `.bin` 與 JSON metadata 輸出目錄；預設 `iq_recordings` |

### GNSS receiver

| 變數 | 作用 |
|---|---|
| `GNSS_RX_NMEA_DEVICE` | NMEA serial device |
| `GNSS_RX_NMEA_BAUD` | serial baud rate |

### Remote ID 共用

| 變數 | 作用 |
|---|---|
| `BDS_OBS_LAT`, `BDS_OBS_LON` | observer 座標 |
| `BDS_RID_REALTIME` | realtime scheduling 選項 |
| `BDS_RID_BLOCK_IDS` | 共用 block list |

### Wi-Fi Remote ID

| 變數 | 作用 |
|---|---|
| `BDS_WIFI_RID_SKIP_AUTODETECT` | 跳過 launcher 自動偵測 |
| `BDS_WIFI_RID_IFACE`, `BDS_WIFI_RID_IFACE_1..4` | monitor interfaces |
| `BDS_WIFI_RID_IFACE_N_CHANNELS` | 指定介面的 channel CSV |
| `BDS_WIFI_RID_CHANNELS` | channel CSV |
| `BDS_WIFI_RID_SOURCE` | `legacy` 或 `wireshark` |
| `BDS_WIFI_RID_WIFI_MODE` | `rid` 或 `mixed` |
| `BDS_WIFI_RID_UDP_PORT` | localhost event UDP port |
| `BDS_WIFI_RID_USE_SUDO` | bridge 是否要求 sudo |
| `BDS_WIFI_RID_SUDO_NONINTERACTIVE` | 使用 `sudo -n` 類型流程 |
| `BDS_WIFI_RID_HOP_MS` | channel hop interval |
| `BDS_WIFI_RID_ALLOW_IDS`, `BDS_WIFI_RID_BLOCK_IDS` | ID filters |
| `BDS_WIFI_RID_DIAG_LOG` | diagnostics |

### BLE Remote ID

| 變數 | 作用 |
|---|---|
| `BDS_BLE_RID_HCI` | HCI device，例如 `hci0` |
| `BDS_BLE_RID_UDP_PORT` | localhost event UDP port |
| `BDS_BLE_RID_USE_SUDO` | bridge 是否要求 sudo |
| `BDS_BLE_RID_SUDO_NONINTERACTIVE` | non-interactive sudo |
| `BDS_BLE_RID_AUTO_UNBLOCK` | 嘗試解除 rfkill block |
| `BDS_BLE_RID_STOP_BLUETOOTHD` | bridge 前停止 bluetoothd |
| `BDS_BLE_RID_TRY_WIDE` | extended scanning option |
| `BDS_BLE_RID_BLOCK_IDS` | ID block list |

介面與 port 在進入 shell command／bridge 前會驗證。設定檔仍不可包含密碼、
GitHub token 或 SSH private key。

## 硬體與權限檢查

```bash
nvidia-smi
make cuda-smoke
uhd_find_devices
uhd_usrp_probe --args 'type=b200'
bash scripts/tests/checks/check_usrp_ready.sh
ip link
iw dev
bluetoothctl list
```

USRP B210 建議使用 USB 3.x。Wi-Fi monitor mode、Bluetooth raw HCI 和 realtime
scheduling 的權限應依部署環境最小化配置；不要為了方便長期以 root 執行 GUI。

## 外部服務與網路

地圖、搜尋及道路規劃可能使用 OpenStreetMap tiles、Nominatim 和 OSRM endpoint。
部署者必須遵守各服務的使用政策、rate limit、attribution 與隱私要求。離線或
大量使用時應部署自有服務，而不是依賴公共 endpoint。
