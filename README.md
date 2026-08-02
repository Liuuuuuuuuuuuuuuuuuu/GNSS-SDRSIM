# GNSS-SDRSIM

以 CUDA 產生 GNSS 基頻訊號、透過 UHD/USRP 發射，並提供 Qt 地圖操作、
軌跡規劃、GNSS 接收器輸入與 Wi-Fi/Bluetooth Remote ID 監看的研究工具。

本專案延續自 MIT 授權的
[BDS-SDRSIM](https://github.com/Liuuuuuuuuuuuuuuuuuu/BDS-SDRSIM)，
由原有的北斗 B1I 基頻模擬核心擴充 CUDA、UHD/USRP、Qt GUI、GPS+BDS、
地圖路徑、GNSS RX 與 Remote ID 功能。來源與保留聲明見 [NOTICE](NOTICE)。

> [!WARNING]
> 本專案能控制軟體無線電發射 RF 訊號。未經授權的 GNSS 模擬或干擾可能違法，
> 也可能影響真實接收器。只可在有線注入、屏蔽箱／無響室，或已取得主管機關
> 許可的環境使用。操作人員須自行負責頻率、功率、場地與設備安全。

## 目前開發分支

`refactor/next-gui-hardening` 以 `next_gui` 為基礎，包含：

- 路徑資料模型、地圖 viewport 與 route service 模組化；
- CUDA device／host memory、stream 與 event 的 RAII 資源管理；
- runtime abort、receiver snapshot 與輸入狀態的並行安全；
- Remote ID 介面、HCI device 與 UDP port 輸入驗證；
- 單元測試、ASan/UBSan、來源檢查及可重定位 launcher。

## 支援環境

- Linux：Ubuntu 或 Ubuntu-based distribution；WSL2 可用於開發與 GUI。
- GPU：NVIDIA CUDA-capable GPU。
- CUDA Toolkit：需提供 `nvcc`、headers 與 `libcudart`。
- GUI：Qt 6 優先，Qt 5 為相容 fallback。
- SDR：Ettus USRP 與 UHD（實際 RF 輸出才需要裝置）。
- 編譯器：支援 C11 與 C++17 的 GCC/G++。

已驗證的開發環境與所有環境變數請見
[docs/ENVIRONMENT.md](docs/ENVIRONMENT.md)。不同 CUDA Toolkit 所能編譯的 GPU
architecture 會不同，Makefile 會依 `nvcc --list-gpu-code` 自動選擇。

### BNC 星曆資料前置條件

本專案使用 [BKG Ntrip Client (BNC)](https://igs.bkg.bund.de/ntrip/bnc)
自動取得 RINEX 廣播星曆；星曆檔不包含在 Git repository 內。建置執行
環境前，請先：

1. 準備可連線資料源的 BNC 帳號或存取憑證；
2. 從上述官方頁面安裝並設定 BNC 本地程式；
3. 使用 caster `products.igs-ip.net`、port `443`、mountpoint `BCEP00BKG0`；
4. 以每小時產生一份的 RINEX 4 廣播星曆為主；
5. 將本專案根目錄下的 `BRDM/` 指定為 BNC 輸出目錄；
6. 確認執行 GNSS-SDRSIM 的使用者對 `BRDM/` 及其中的 RINEX 檔案具有讀取權限。

帳號、密碼、token、掛載設定及下載的星曆資料均屬本機資料，不得提交至版本
控制。詳細環境檢查及目錄規範請見
[docs/ENVIRONMENT.md](docs/ENVIRONMENT.md#bnc-星曆資料與-brdm-掛載)。

## 安裝相依套件

Ubuntu：

```bash
sudo apt update
sudo apt install -y \
  build-essential ccache pkg-config \
  qt6-base-dev qt6-base-dev-tools \
  libuhd-dev uhd-host \
  libbluetooth-dev bluez \
  usbutils iw tshark
```

`tshark`、`iw`、`bluez` 與 `usbutils` 用於 Remote ID 或硬體診斷，可在只做
核心編譯時省略。CUDA Toolkit 請依 GPU、driver 和作業系統使用 NVIDIA 官方安裝
方式；不要假設 Ubuntu 套件庫提供固定 CUDA 版本。

檢查必要的編譯依賴：

```bash
make check-deps
make cuda-doctor
```

WSL2 必須先在 Windows 主機安裝支援 WSL 的 NVIDIA driver。USB USRP 與
Bluetooth/Wi-Fi adapter 亦必須正確轉交給 WSL；WSL 能看見 GPU 不代表能直接
存取 USB SDR。

## 建置

```bash
git clone git@github.com:Liuuuuuuuuuuuuuuuuuu/GNSS-SDRSIM.git
cd GNSS-SDRSIM
git switch refactor/next-gui-hardening
make -j"$(nproc)"
```

建置結果：

- `gnss-sim`：依 GPU capability 選擇 binary 的 launcher；
- `bin/gnss-sim-fat`：主要 CUDA executable；
- `bin/wifi-rid-bridge`、`bin/wifi-rid-tshark-bridge`；
- `bin/ble-rid-bridge`。

常用目標：

```bash
make rebuild                   # 清除後完整重建
make all-gpu-binaries          # 建立目前 nvcc 支援的 GPU binaries
make check-gpu-series-support  # 顯示 GPU 世代支援情況
make package-deb               # 建立 Debian package
make package-appimage          # 建立 AppImage
```

## 執行

```bash
./gnss-sim --help
./gnss-sim
./gnss-sim --screen 2
```

基本操作：

1. 在地圖左鍵選起點。
2. 在控制面板設定 constellation、取樣率、增益與 USRP 參數。
3. 按 START。
4. 左鍵建立道路路徑，右鍵建立直線路徑，右鍵雙擊確認。
5. STOP 會中斷發射並清除路徑和起始座標。

桌面捷徑：

```bash
./Install-GNSS.sh
```

## Remote ID

Remote ID bridges 需要適合 monitor mode 的 Wi-Fi adapter 或可用的 Bluetooth
HCI device，部分操作需要 elevated capabilities／`sudo`。不要以 root 執行整個
GUI；應只授予 bridge 所需的最小權限。

可先建立本機環境設定：

```bash
cp .env.example .env.local
set -a
source .env.local
set +a
./gnss-sim
```

`.env.local` 已由 `.gitignore` 排除。介面名稱可用 `ip link`、`iw dev` 和
`bluetoothctl list` 確認。

## 測試與診斷

```bash
make test-path-model
make test-rid-runtime
make test-global-state
make test-iq-recorder
make test-rf-mode-utils
make test-sanitize
make source-check
bash scripts/tests/run_verification_tests.sh auto
make cuda-smoke
bash scripts/tests/checks/check_usrp_ready.sh
```

自動測試不會取代 USRP、Remote ID adapter、GPU 世代、RF containment 與法規
驗收。手動檢查清單會在 verification script 結束時列出。

## IQ 基頻備份

IQ 備份預設關閉。啟用後，每次 START 到 STOP（或程式結束）會把同一次工作階段
產生的全部基頻訊號寫入 `iq_recordings/`，並建立同名 JSON metadata。即使 USRP
未連線或初始化失敗，檔案錄製仍可獨立運作。

```bash
./gnss-sim --record-iq

# 或使用環境變數，並把大型檔案改存到其他磁碟
GNSS_IQ_RECORD=1 \
GNSS_IQ_RECORD_DIR=/path/to/large/disk/gnss-iq \
./gnss-sim
```

待命期間也可先輸入 `--record-iq` 或 `--no-record-iq`，再按 START。檔案是
headerless interleaved I/Q：

- GUI 選擇 `BYTE` 時寫成 signed 8-bit `sc8`，轉換規則與 UHD 串流一致；
- GUI 選擇 `SHORT` 時寫成 signed 16-bit little-endian `sc16_le`。

metadata 包含格式、取樣率、中心頻率、星系模式、樣本數、時間、座標、seed 與
RINEX 路徑。20.8 Msps 混合模式約需要 41.6 MB/s（SC8）或 83.2 MB/s（SC16）的
持續寫入頻寬，長時間錄製前應先確認磁碟容量與速度。

取樣率保留使用者設定值，不再強制調整為 2.6 MHz 的整數倍；例如設定
25 MHz 時，CUDA、UHD 與 IQ metadata 均使用 25 MHz。僅在低於模式門檻時提升至
GPS 2.6 MHz、BDS 5.2 MHz 或 GPS+BDS 20.8 MHz。

## 專案結構

```text
src/apps/        CLI、GUI 與工具入口
src/compute/     CUDA 訊號合成
src/core/        核心狀態與通道
src/nav/         星曆、導航訊息與 RINEX
src/runtime/     UHD、GNSS RX、Remote ID runtime
src/bridges/     Wi-Fi/BLE Remote ID bridges
gui/             Qt GUI、地圖、路徑與控制元件
include/         C/C++ public headers
BRDM/            BNC 自動輸出的 RINEX 4 每小時廣播星曆（不納入版本控制）
iq_recordings/   單次 START-to-STOP IQ `.bin` 與 metadata（內容不納入版本控制）
cuda/            GPU architecture build rules
scripts/         build、install、package、tests 與 launcher
```

## 授權與第三方內容

本專案依 [MIT License](LICENSE) 發布，並保留基礎專案的原始 MIT copyright
與 permission notice。

Qt、CUDA、UHD、BlueZ、OpenStreetMap 服務、Natural Earth 資料及 repository
內其他第三方項目不因本專案採 MIT 而被重新授權，仍受各自條款約束，詳見
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。在重新發布 binary、字型、
地圖資料或套件前，必須個別確認再散布權。

## 貢獻

請從目標分支建立 feature branch，提交前執行自動測試，並於 Pull Request 說明
硬體與 RF 測試條件。詳見 [CONTRIBUTING.md](CONTRIBUTING.md)。
