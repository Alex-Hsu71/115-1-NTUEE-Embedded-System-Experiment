# 手機端 Web Bluetooth 測試頁 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Android Chrome 單頁網頁，連上板子 `NameAlert`，收到 Event 時震動並顯示方向，依 Status 心跳顯示連線狀態。

**Architecture:** 純邏輯（封包解析、重複事件過濾、連線狀態判定）放在 `payload.js`，以 ES module 同時給瀏覽器與 Node 測試使用；`index.html` 只做 Web Bluetooth、DOM 與震動。無框架、無建置步驟、無外部相依。

**Tech Stack:** HTML + 原生 JS（ES module）、Web Bluetooth API、`navigator.vibrate`、Node 18 內建 `node:test`、Python `http.server` + `adb reverse`。

**Spec:** `docs/superpowers/specs/2026-11-19-phone-web-app-design.md`（BLE 契約來源：`firmware/App/Inc/ble_app.h`、`firmware/App/Inc/ble_payload.h`）

## Global Constraints

- 所有路徑相對於 `final/`；新檔只放在 `app/web/` 與 `docs/measurements/`。
- 廣播名 `NameAlert`；Service `f2269328-c07c-4116-9918-222d1069d3ba`；Event `dba22a1d-d8db-48b8-afc5-974ffe7f5dc5`（notify + read）；Status `de38e7d1-3c2c-41b1-b1a7-10cb9877633f`（notify + read，每 2 s）。UUID 只在 `payload.js` 定義一次。
- Event 4 B：`seq u8, direction u8 (0=L,1=R,2=U), confidence u8 0–100, keyword_id u8`。Status 4 B：`uptime_s u16 LE, state u8 (0=idle,1=listening,2=cooldown), fw_flags u8`。
- 心跳逾時 5000 ms → 顯示「斷線」。事件紀錄保留最近 20 筆。
- 方向以 `direction` 為準；`direction=2` 一律顯示「方向不確定」，不看 confidence。
- 名字：`keyword_id` 對照表放在 `payload.js`，預設任何 id 顯示「小明」。
- 顯示文字：左 →「← 左側聽到『小明』」；右 →「右側聽到『小明』 →」；不確定 →「聽到『小明』，方向不確定」。
- 不公開部署；以 `adb reverse` 讓手機用 `http://localhost:8000` 開啟。

## Review Focus

1. **板子重開機後 seq 從頭算**：重連後第一筆 seq 剛好等於斷線前最後一筆時仍要震動 → 重連時重設過濾器（Task 1 測 `reset()`、Task 2 在連線成功時呼叫）。
2. **seq 255 → 0 回繞**：回繞後的 0 是新事件，要震動（Task 1 測試）。
3. **連線時 Event 特徵值是舊值或空值**：連線後不可主動 read Event（否則會把舊事件當新事件震動），只訂閱 notify；Status 可 read 一次立即更新狀態（Task 2 Step 2 的規則）。
4. **GATT 仍連著但心跳停了**（板子當掉、韌體卡住）→ 5 s 後顯示「斷線」，心跳恢復後自動回到「等待叫名」（Task 1 `linkState` 測試）。
5. **未知 state / direction 值或長度不是 4 的封包**（韌體改版）→ 不崩潰、不震動，紀錄一行錯誤（Task 1 解析測試，Task 2 在 handler 捕捉）。

---

## File Structure

```
app/web/
  package.json        {"type":"module"}，讓 Node 把 payload.js 當 ES module
  payload.js          UUID、解析、事件過濾、連線狀態（純函式，無 DOM）
  payload.test.mjs    node --test
  index.html          UI + Web Bluetooth + 震動 + 模擬按鈕（inline <script type="module">）
  README.md           開啟方式（http.server + adb reverse）
docs/measurements/phone-web.md   實機端到端紀錄
```

### Task 1: `payload.js` 純邏輯與測試

**Files:**
- Create: `app/web/package.json`、`app/web/payload.js`
- Test: `app/web/payload.test.mjs`

**Interfaces:**
- Produces（皆為 named export）：
  ```js
  export const SERVICE_UUID, EVENT_UUID, STATUS_UUID, DEVICE_NAME;   // 值見 Global Constraints
  export const HEARTBEAT_TIMEOUT_MS = 5000;
  export function parseEvent(dataView)  // -> {seq, direction:'L'|'R'|'U', confidence, keywordId, name}；長度≠4 或 direction>2 → throw Error
  export function parseStatus(dataView) // -> {uptimeS, state:'idle'|'listening'|'cooldown', flags}；長度≠4 或 state>2 → throw Error
  export function eventText(ev)         // -> Global Constraints 的三種顯示文字之一
  export function createEventFilter()   // -> {isNew(seq): boolean, reset(): void}；只與上一筆 seq 比較
  export function linkState({gattConnected, lastStatusMs, nowMs, lastState})
      // -> 'disconnected' | 'stale' | 'listening' | 'cooldown' | 'idle'
      // !gattConnected → 'disconnected'；lastStatusMs 為 null 或 nowMs-lastStatusMs > 5000 → 'stale'；否則 lastState
  ```
  輸入為 `DataView`（Web Bluetooth notify 的 `event.target.value` 型別）；測試以 `new DataView(Uint8Array.of(...).buffer)` 建立。

- [ ] **Step 1: 寫失敗的測試** `payload.test.mjs`（`import { test } from 'node:test'; import assert from 'node:assert/strict'`）：
  - `parseEvent right`：`[7,1,83,2]` → `{seq:7, direction:'R', confidence:83, keywordId:2, name:'小明'}`
  - `parseEvent uncertain keeps direction U even at confidence 100`：`[255,2,100,2]` → `direction:'U'`，`eventText` = `聽到『小明』，方向不確定`
  - `parseEvent rejects bad length and direction`：`[1,0,50]`、`[1,3,50,0]` 皆 `assert.throws`
  - `parseStatus little endian`：`[0x34,0x12,1,0]` → `{uptimeS:0x1234, state:'listening', flags:0}`；`[0,0,3,0]` throws
  - `eventText`：L → `← 左側聽到『小明』`，R → `右側聽到『小明』 →`
  - `filter dedups same seq`：`isNew(5)` true、`isNew(5)` false、`isNew(6)` true
  - `filter wrap`：`isNew(255)` true → `isNew(0)` true
  - `filter reset`：`isNew(9)` → `reset()` → `isNew(9)` true
  - `linkState`：`gattConnected:false` → `'disconnected'`；`lastStatusMs:null` → `'stale'`；`nowMs-lastStatusMs = 5001` → `'stale'`；`= 2000, lastState:'cooldown'` → `'cooldown'`

- [ ] **Step 2: 確認失敗**：`cd app/web && node --test` → FAIL（`Cannot find module ... payload.js`）

- [ ] **Step 3: 實作** `package.json`（僅 `{"type":"module"}`）與 `payload.js`，簽名照 Interfaces。

- [ ] **Step 4: 確認通過**：`cd app/web && node --test` → 全部 pass，`fail 0`。

- [ ] **Step 5: Commit** `git add app/web && git commit -m "app: BLE payload parsing, event filter and link state for phone web page"`

### Task 2: `index.html` 介面、Web Bluetooth、震動、模擬按鈕

**Files:**
- Create: `app/web/index.html`、`app/web/README.md`

**Interfaces:**
- Consumes: Task 1 全部 export（`import { ... } from './payload.js'`）

- [ ] **Step 1: 畫面與模擬**：依 spec「畫面」段排版（直式手機可讀、方向箭頭大字）。「模擬 左/右/不確定」按鈕以 `Uint8Array.of(seq++,d,80,0)` 組成 DataView，走與 notify 完全相同的 `onEventValue(dataView)` 路徑（解析 → 過濾 → 震動 → 更新畫面 → 紀錄前插一筆，超過 20 筆刪尾）。震動用 `navigator.vibrate(300)`，不支援時略過。

- [ ] **Step 2: BLE 連線**（「連線」按鈕觸發，Web Bluetooth 必須由使用者手勢呼叫）：
  - `navigator.bluetooth.requestDevice({ filters:[{name: DEVICE_NAME}], optionalServices:[SERVICE_UUID] })` → `gatt.connect()` → 取兩個 characteristic → 各自 `startNotifications()` 並掛 `characteristicvaluechanged`。
  - 連線成功時呼叫 filter `reset()`；**Status 先 `readValue()` 一次**以立即顯示狀態；**Event 不可 read**（Review Focus 3）。
  - `gattserverdisconnected` → 狀態變 `disconnected`，「連線」按鈕改為「重新連線」，重連沿用同一個 device（`device.gatt.connect()`，不再跳選擇視窗）。
  - 每 1 s 以 `linkState(...)` 重算頂部狀態：`disconnected`→「未連線」/「斷線」（曾連線過即顯示斷線）、`stale`→「斷線（無心跳）」、`listening`/`idle`→「已連線 · 等待叫名」、`cooldown`→「冷卻中」。
  - 解析丟出的錯誤在 handler 內 `try/catch`，寫入紀錄一行「封包錯誤：…」，不震動（Review Focus 5）。
  - `navigator.bluetooth` 不存在時，在頁面上顯示「此瀏覽器不支援 Web Bluetooth，請用 Android Chrome 並以 localhost 或 HTTPS 開啟」，模擬按鈕仍可用。

- [ ] **Step 3: `README.md`**：開啟步驟三行：`cd app/web && python -m http.server 8000`；手機 USB 偵錯連線後 `adb reverse tcp:8000 tcp:8000`；手機 Chrome 開 `http://localhost:8000`。另註明桌機 Chrome 開 `http://localhost:8000` 也可測模擬按鈕。

- [ ] **Step 4: 手測（不接板子）**：依 README 在手機開啟 → 按三個模擬按鈕：各震動一次、文字與 Global Constraints 一致、紀錄遞增；頂部顯示「未連線」；Node 測試仍 `fail 0`。

- [ ] **Step 5: Commit** `git add app/web && git commit -m "app: phone web page with Web Bluetooth, vibration and simulate buttons"`

### Task 3: 與板子端到端測試並記錄

**Files:**
- Create: `docs/measurements/phone-web.md`（格式仿 `docs/measurements/ble.md`：日期、手機型號 / Android / Chrome 版本、韌體版本，加一張「項目 | 結果」表）

- [ ] **Step 1: 連線**：板子上電，手機頁面按「連線」→ 選 `NameAlert` → 3 s 內頂部變「已連線 · 等待叫名」。
- [ ] **Step 2: 事件**：按板子 user button 觸發假事件 ≥ 10 次（分別從左、右、正前方出聲）→ 每次手機震動一次、方向文字與 UART `#EVENT dir=` 一致、seq 連續無重複震動。
- [ ] **Step 3: 心跳中斷**：按板子 reset → 5 s 內顯示「斷線」或「斷線（無心跳）」；按「重新連線」恢復後，下一筆事件照常震動（驗證 Review Focus 1）。
- [ ] **Step 4: 冷卻**：事件後頂部短暫顯示「冷卻中」再回「等待叫名」（若冷卻短於 2 s 心跳間隔而看不到，如實記錄）。
- [ ] **Step 5: 寫入 `phone-web.md` 並 Commit** `git add docs/measurements/phone-web.md && git commit -m "docs: phone web page end-to-end test with board"`
