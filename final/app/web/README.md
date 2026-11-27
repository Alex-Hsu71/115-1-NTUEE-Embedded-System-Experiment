# NameAlert 手機測試頁

Android Chrome 用的 Web Bluetooth 頁面：連上板子 `NameAlert`，收到事件時震動並顯示方向。設計見 `docs/superpowers/specs/2026-11-19-phone-web-app-design.md`。

## 在手機上開啟

Web Bluetooth 只能在 HTTPS 或 localhost 使用，所以透過 USB 把手機的 localhost 轉到電腦：

1. 電腦：`cd app/web && python -m http.server 8000`
2. 手機開啟 USB 偵錯並接上電腦：`adb reverse tcp:8000 tcp:8000`
3. 手機 Chrome 開 `http://localhost:8000`，按「連線」選 `NameAlert`

桌機 Chrome 開 `http://localhost:8000` 也能用模擬按鈕測畫面（桌機沒有震動）。

## 測試

`cd app/web && node --test`（Node 18+）

## 雙板 360°

韌體用兩塊板子時（設計見 `docs/superpowers/specs/2026-11-27-dual-board-360-doa-design.md`），Event 是 11 bytes，mode = 1 時畫成單一 360° 扇形（0° 正前、順時針），狀態列顯示「雙板」；B 板沒接時 mode = 0，照舊畫前後鏡像扇形並顯示「單板」。舊韌體的 4 / 7 bytes Event 也還能解析。「模擬 360」按鈕可以不接板子測畫面。
