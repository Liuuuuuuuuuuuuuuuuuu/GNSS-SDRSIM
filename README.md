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
make test-sanitize
make source-check
bash scripts/tests/run_verification_tests.sh auto
make cuda-smoke
bash scripts/tests/checks/check_usrp_ready.sh
```

自動測試不會取代 USRP、Remote ID adapter、GPU 世代、RF containment 與法規
驗收。手動檢查清單會在 verification script 結束時列出。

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
