# IQ recordings

啟用 IQ 備份後，每次 START 到 STOP 會在此目錄建立一組 headerless `.bin` 與
同名 `.json` metadata。錄製資料可能非常大，且不納入版本控制。

- `sc8`：signed 8-bit interleaved `I,Q`
- `sc16_le`：signed 16-bit little-endian interleaved `I,Q`

可用 `GNSS_IQ_RECORD_DIR` 將輸出改到容量較大的本機磁碟。
