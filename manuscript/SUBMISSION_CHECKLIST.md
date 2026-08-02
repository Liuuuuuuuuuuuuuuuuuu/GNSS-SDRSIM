# CCISA 投稿前清單

## 作者與首頁

- [ ] 中文題目已由所有作者確認。
- [ ] 英文題目與中文題目語意一致。
- [ ] 作者中英文姓名、排序、單位、學系與電子郵件已填入。
- [ ] 通訊作者以 `*` 標示，首頁腳註資料完整。
- [ ] 致謝、計畫編號與利益衝突資訊已確認；不適用時刪除誌謝。
- [ ] 頁首卷、期、月份與年份依編輯部要求填入。

## 官方格式

- [x] A4。
- [x] 上邊界 4 cm；下、左、右 2.5 cm。
- [x] 中文標楷體、英文 Times New Roman。
- [x] 本文 12 pt、固定 18 pt；題目 16 pt；一級標題 14 pt。
- [x] 中文與英文摘要、關鍵詞均存在。
- [x] 中文摘要不超過 500 字（目前由 PDF 文字層計得 430 字元，空白不計）。
- [x] 圖、表與方程式有編號，正文先引用後出現。
- [x] 參考文獻按正文首次出現順序排列。
- [x] PDF 為 A4、10 頁，無 missing character、undefined reference 或 overfull box。

## 證據與可重現性

- [x] 固定 source commit：`abfdd9f639638514b32444b1a4a9ea9fb061307c`。
- [x] 隔離乾淨建置通過。
- [x] path、Remote ID runtime 與 shared-state unit tests 通過。
- [x] ASan/UBSan 測試通過。
- [x] launcher 與 relocatable path 測試通過。
- [x] RTX 5060 Ti／compute capability 12.0 可辨識，CUDA allocation smoke 通過。
- [ ] 安裝與 UHD 4.9.0.1 相符的 B200 firmware/FPGA images。
- [ ] 保存 `uhd_find_devices` 與 `uhd_usrp_probe` 完整原始 log 和 SHA-256。
- [ ] 確認 B210 serial、USB 3 link、firmware、FPGA 與 register loopback。
- [ ] 完成 conducted/shielded GPS-only、BDS-only、mixed 測試，每組至少 10 次。
- [ ] 保存 raw IQ、RINEX hash、trajectory、PVT、underflow、queue 與 abort latency。
- [ ] 提供 baseline、median、IQR、失敗率與 PVT error CDF。

## 安全、法規與資料

- [ ] RF 測試場地、衰減鏈、DC block、50 Ω termination 與授權文件已確認。
- [ ] 未提供可直接對真實目標進行未授權操作的參數或流程。
- [ ] Remote ID capture 已去識別，且有合法蒐集與保存依據。
- [ ] 字型、圖、地圖、資料集與第三方素材的再散布權已確認。
- [ ] 所有作者同意雙重用途揭露、限制與不宣稱事項。

## 重建命令

```bash
cd manuscript
make analysis
make check
```
