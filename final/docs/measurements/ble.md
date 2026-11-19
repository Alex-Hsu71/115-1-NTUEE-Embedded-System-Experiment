# BLE NameAlert 實機測試

日期：2026-11-19。手機：nRF Connect。韌體：校正後 Release（`DOA_TDOA_OFFSET_US 11`）。

| 項目 | 結果 |
|---|---|
| 掃描 / 連線 | 找到 `NameAlert`，可連線 |
| Status（`de38e7d1-…-10cb9877633f`） | 每 2 s 通知，uptime 遞增（手機端確認） |
| Event（`dba22a1d-…-974ffe7f5dc5`） | 按鈕假事件 20 次（seq 10–29）全部 `ble=sent`，手機端逐次收到 |
| 斷線 / 重連 | 斷線後約 2 s 回到 advertising 並重連；斷線前 7 筆、重連後 13 筆皆送達 |
| 對音訊路徑影響（7 分鐘） | `drop=0`、`skip=0`，CPU 52–53% |

備註：
- Event 特徵在第一次事件前沒有值（未連線時的事件不寫入特徵值），屬預期。
- `ble_drop=10` 來自連線前的方向驗證事件。
- 本次多數事件 dir=U：手機在旁持續播放，按下前 1.5 s 內有效框只有 0–8 框/秒（方向驗證時為 50 框/秒）。原因同 `doa-lr.md`：自適應雜訊底在連續穩定播放約 12 s 後追上訊號。`conf` 為左右能量占比，有效框 < `FUSION_MIN_FRAMES` 時仍可能是 100 但方向判 U。
