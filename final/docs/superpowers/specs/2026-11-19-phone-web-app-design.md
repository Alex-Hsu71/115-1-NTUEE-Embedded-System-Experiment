# 手機端 Web Bluetooth 測試頁 — 簡短設計

日期：2026-11-19　狀態：已核可

## 目的
DOA 設計（`2026-11-19-doa-pipeline-resource-design.md`）只做到板子送出 BLE，手機 app 另開設計。這份是手機端的第一步：在板子 BLE（plan Task 7）完成前，先把手機端「連線 → 解析 → 顯示方向 → 震動 → 連線狀態」流程做通，之後直接拿來對接韌體。對應 proposal 展示條件：震動一次、顯示「← 左側聽到『小明』」或「聽到『小明』，方向不確定」、顯示連線狀態以區分斷線與等待叫名。

## 目標 / 非目標
- 目標：Android Chrome 上可用的單頁網頁；可不靠板子測試；BLE 封包解析有單元測試。
- 非目標：iPhone、背景接收（螢幕關閉或切換 app 時收不到）、上架。這些留到之後的 Flutter / 原生 app。

## 做法（方案比較）
- **Web Bluetooth 網頁（選定）**：一個 HTML 檔，最快；僅 Android Chrome。使用者選擇先用此做初步功能測試。
- Android 原生（Kotlin）：震動與背景最可靠，但工作量大，留待之後。
- Flutter：可跨 iOS，但多一套框架與環境，留待之後。

## 設計
- 位置：`app/web/index.html`（UI + BLE）、`app/web/payload.js`（純解析函式，瀏覽器與 Node 共用）、`app/web/payload.test.mjs`（`node --test`）。
- BLE 介面（與 DOA 設計 5.3 一致，UUID 於本設計時產生並回填 5.3）：
  - Service `e96ed95e-2afc-4703-ab8d-e746fe24d2e4`，廣播名 `NameAlert`
  - Event（notify）`597e8419-0711-454c-8a3d-e0f8abfc2357`：`seq u8, direction u8 (0=L,1=R,2=U), confidence u8 0–100, keyword_id u8`
  - Status（notify + read）`66861e25-7dbf-4382-b38c-93a167272876`：`uptime_s u16 LE, state u8 (0=idle,1=listening,2=cooldown), fw_flags u8`，每 2 s
- 畫面：頂部連線狀態（未連線 / 已連線·等待叫名 / 冷卻中 / 斷線），中間大字方向箭頭 + 「左側聽到『小明』」+ 信心與序號，按鈕「連線」與「模擬 左/右/不確定」，下方最近 20 筆事件紀錄。
- 行為：收到 Event → `navigator.vibrate` 一次並更新畫面；相同 `seq` 重複收到不重複震動。超過 5 s 沒收到 Status → 顯示「斷線」（不論 GATT 是否仍連著）。GATT 斷線時顯示斷線並可按鈕重連。
- 測試：`payload.js` 用與韌體 Task 7 相同的測資（`{7,1,83,2}` → 右、83%、#7；`{0x34,0x12,1,0}` → uptime 0x1234、listening）；非法長度 / 方向值回傳錯誤。UI 以模擬按鈕手測；真 BLE 以另一支手機 nRF Connect GATT server（相同 UUID）手動送封包測，板子 Task 7 完成後再端到端測。
- 開啟方式：Web Bluetooth 需 secure context。PC 執行 `python -m http.server 8000`（於 `app/web/`），手機 USB 連線後 `adb reverse tcp:8000 tcp:8000`，手機 Chrome 開 `http://localhost:8000`。不公開部署。

## 留給實作者
- 名字文字由 `keyword_id` 對照表決定（預設任何 id 都顯示「小明」，表放在 `payload.js` 一處）。
- 視覺樣式、紀錄格式自行決定，需在手機直式畫面可讀。
