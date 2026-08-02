# BRDM

此目錄是 GNSS-SDRSIM 約定的 BNC RINEX 4 廣播星曆輸出目錄。

使用前必須先從 [BNC 官方頁面](https://igs.bkg.bund.de/ntrip/bnc)安裝客戶端，
並使用 `products.igs-ip.net:443/BCEP00BKG0` 作為資料源，以每小時的 RINEX 4
星曆為主，將輸出路徑設為本目錄。星曆檔、BNC 憑證及本機設定不屬於 repository
內容，不得提交至版本控制。

完整說明請見 [`docs/ENVIRONMENT.md`](../docs/ENVIRONMENT.md#bnc-星曆資料與-brdm-掛載)。
