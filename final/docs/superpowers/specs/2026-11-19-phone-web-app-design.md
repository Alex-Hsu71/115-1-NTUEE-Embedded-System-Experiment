# 手機端 Web Bluetooth 測試頁 — 簡短設計

日期：2026-11-19　狀態：已核可

## 目的
DOA 設計（`2026-11-19-doa-pipeline-resource-design.md`）只做到板子送出 BLE，手機 app 另開設計。這份是手機端的第一步：板子 BLE（plan Task 7）已完成並以 nRF Connect 驗證（`docs/measurements/ble.md`），現在把手機端「連線 → 解析 → 顯示方向 → 震動 → 連線狀態」流程做通，之後直接拿來對接韌體。對應 proposal 展示條件：震動一次、顯示「← 左側聽到『小明』」或「聽到『小明』，方向不確定」、顯示連線狀態以區分斷線與等待叫名。

## 目標 / 非目標
- 目標：Android Chrome 上可用的單頁網頁；可不靠板子測試；BLE 封包解析有單元測試。
- 非目標：iPhone、背景接收（螢幕關閉或切換 app 時收不到）、上架。這些留到之後的 Flutter / 原生 app。

## 做法（方案比較）
- **Web Bluetooth 網頁（選定）**：一個 HTML 檔，最快；僅 Android Chrome。使用者選擇先用此做初步功能測試。
- Android 原生（Kotlin）：震動與背景最可靠，但工作量大，留待之後。
- Flutter：可跨 iOS，但多一套框架與環境，留待之後。

## 設計
- 位置：`app/web/index.html`（UI + BLE）、`app/web/payload.js`（純解析函式，瀏覽器與 Node 共用）、`app/web/payload.test.mjs`（`node --test`）。
- BLE 介面（以韌體 `firmware/App/Inc/ble_app.h` 與 DOA 設計 5.3 為準，本頁不自行定義）：
  - Service `f2269328-c07c-4116-9918-222d1069d3ba`，廣播名 `NameAlert`
  - Event（notify + read）`dba22a1d-d8db-48b8-afc5-974ffe7f5dc5`：7 bytes `seq u8, direction u8 (0=L,1=R,2=U), confidence u8 0–100, keyword_id u8, angle i8, angle_left i8, angle_right i8`
    - 角度單位為度，0 = 正前（或正後），負 = 左、正 = 右，−90…+90；`0x80`（−128）= 角度不明。前後無法區分 → 畫面以「前後鏡像的扇形」呈現（像 Google Maps 的方向光錐，上下各一片）。也接受舊版 4 bytes（無角度，只顯示左右）。
  - **Event 擴充（方向扇形，2026-11-19 使用者同意）**：在原 4 bytes 後接 3 bytes → 共 7 bytes：`center_deg i8, left_edge_deg i8, right_edge_deg i8`。角度範圍 −90…+90，**負值 = 左、0 = 正前、正值 = 右**，且 `left_edge ≤ center ≤ right_edge`。`direction` 保留（不確定時仍為 2）。三個角度皆為 −128（韌體 `FUSION_ANGLE_UNKNOWN`）表示無法估計扇形，頁面視為無扇形。頁面同時接受 4 bytes（無扇形，只顯示箭頭）與 7 bytes；5/6 bytes、角度超出 ±90 或邊界順序錯誤視為封包錯誤。
  - Status（notify + read）`de38e7d1-3c2c-41b1-b1a7-10cb9877633f`：`uptime_s u16 LE, state u8 (0=idle,1=listening,2=cooldown), fw_flags u8`，每 2 s
- 畫面：頂部連線狀態（未連線 / 已連線·等待叫名 / 冷卻中 / 斷線），中間大字方向箭頭 + 「左側聽到『小明』」+ 信心與序號，按鈕「連線」與「模擬 左/右/不確定」，下方最近 20 筆事件紀錄。
- 方向扇形：兩麥無法分辨前後，扇形畫兩次——前方實心、以左右軸鏡射到後方（θ → 180° − θ）畫虛線淡色；文字顯示「右前或右後 40°（範圍 20°～60°）」。不確定時扇形改警示色。
- 行為：收到 Event → `navigator.vibrate` 一次並更新畫面；相同 `seq` 重複收到不重複震動。超過 5 s 沒收到 Status → 顯示「斷線」（不論 GATT 是否仍連著）。GATT 斷線時顯示斷線並可按鈕重連。
- 測試：`payload.js` 用與韌體 `tests/test_ble_payload.c` 相同的測資（`{7,1,83,2}` → 右、83%、#7、無角度；`{3,0,90,2,0xE2,0xD3,0xF4}` → 左、角度 −30°、扇形 −45°…−12°；角度位元組 `0x80` → 角度不明；`{0x34,0x12,1,0}` → uptime 0x1234、listening）；非法長度 / 方向值回傳錯誤。UI 以模擬按鈕手測；真 BLE 直接連板子，用 user button 假事件端到端測（左/右/不確定、斷線重連、心跳中斷）。
- 開啟方式：Web Bluetooth 需 secure context。PC 執行 `python -m http.server 8000`（於 `app/web/`），手機 USB 連線後 `adb reverse tcp:8000 tcp:8000`，手機 Chrome 開 `http://localhost:8000`。不公開部署。

## 留給實作者
- 扇形：以 `angle_left`…`angle_right` 畫扇形、`angle` 畫中心線，並畫出前後鏡像；角度不明時退回只顯示 `direction` 的左右箭頭。
- 方向以 `direction` 為準：韌體在有效框不足時 `confidence` 仍可能是 100 但 `direction=U`（見 `ble.md`），此時顯示「方向不確定」，信心值僅作次要資訊。
- 名字文字由 `keyword_id` 對照表決定（預設任何 id 都顯示「小明」，表放在 `payload.js` 一處）。
- 視覺樣式、紀錄格式自行決定，需在手機直式畫面可讀。
