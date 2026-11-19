# 喚名聲源方向提醒：DOA 流程骨架與資源量測 — 設計文件

日期：2026-11-19
板子：B-L4S5I-IOT01A（STM32L4S5VIT6，Cortex-M4F 120 MHz，640 KB SRAM = SRAM1 192 K + SRAM2 64 K + SRAM3 384 K，2 MB Flash）

## 1. 目的與動機

Final project（見 `final/Final-proposal.pptx`）要做「聽到名字 → 判斷聲音從左/右來 → BLE 通知手機震動」。
名字辨識（KWD）模型由隊友負責，本人負責模型以外的整條流程。

要回答兩個問題：

1. **DOA 怎麼做、各作法吃多少資源**（survey）。
2. **在模型還沒好之前，量出整條流程實際吃掉多少 RAM / Flash / CPU，算出能留給 KWD 模型多少**，並把這個數字交給隊友當模型預算。

做法（已選定，方案 A）：完整實作流程骨架（真收音、真 DOA、真特徵、真 BLE），只有 KWD 是參數可調的 stub，韌體自己量測並回報資源。之後隊友的模型直接替換 stub，這份骨架就是最終韌體。

## 2. 目標 / 非目標 / 反目標

**目標**
- 在 L4S5 上跑起：DFSDM 雙麥 48 kHz 收音 → GCC-PHAT 方向估計 → 降採樣 16 kHz → MFCC → KWD stub → 事件融合（名字命中時彙整方向）→ BLE notify。
- 韌體輸出可信的資源報告：靜態 RAM/Flash、各 task stack 高水位、heap 最低剩餘、各階段 CPU cycle、CPU 負載、漏框數。
- 給出一個明確數字：「留給 KWD 模型的 RAM 上限 X KB（最大連續區塊 Y KB）、每次推論可用時間 W ms（在推論週期 P ms 下）」。
- 不用模型也能端到端測方向：按板上 user button（或定時）當作「聽到名字」，觸發真實的方向彙整與 BLE 通知。
- 一份 DOA survey 文件，數字由實測佐證。

**非目標**
- 訓練或選擇 KWD 模型。
- 手機 app 本身（同樣由本人負責，但另開一份設計；本文件只**定死 BLE 介面規格**（5.3 ble），韌體端先用 nRF Connect 驗證）。
- 前/後方向判別（兩麥克風本質上前後對稱；只輸出 左 / 右 / 不確定）。
- 相容 B-L475E-IOT01A。
- 低功耗最佳化。

**反目標（技術上能跑但算失敗）**
- stub 的記憶體或 CPU 消耗被編譯器最佳化掉、或沒被 linker 計入 → 報告的數字是假的。
- 量測時 BLE、UART 輸出等實際負載沒有在跑 → 低估資源。
- 只在「量測模式」能跑、換上真模型就得重構的架構。

## 3. 限制與既有事實

- 麥克風：兩顆 MP34DT01（PDM），間距約 21 mm，共用 clock 與 data 線，以 DFSDM 的上升/下降緣分成兩個 channel（L475 上是 DFSDM1 DATIN2 / PE7、CKOUT / PE9；**L4S5 的腳位需對照 UM2708 / 板子原理圖確認**）。
- 聲速 343 m/s → 最大 TDOA ≈ 61 µs ≈ 2.9 個樣本 @ 48 kHz；需 sub-sample 內插。
- BLE 模組：板載 SPBTLE-RF（BlueNRG-MS，SPI 介面）；**L4S5 上的型號與腳位需對照 UM2708 確認**。
- 既有開發環境（HW7）：STM32CubeMX 產生 CMake 專案、FreeRTOS（CMSIS-RTOS2）、CMSIS-DSP、UART1（ST-LINK VCP）printf。新專案沿用同一套**工具鏈與程式寫法**。
- **板子已確定改用 B-L4S5I-IOT01A（實體已在手上）**；proposal 投影片寫的 L475 已過時。HW7 的 `.ioc`、linker script、startup、clock tree、BSP 都是 L475 的，**不能直接沿用**，要用 CubeMX 以 STM32L4S5VITx（或 B-L4S5I-IOT01A board selector）重新產生專案，只搬 App 層的程式風格與 uart_printf 等工具函式。

## 4. 方案比較（已在討論中決定）

| 方案 | 作法 | 取捨 | 結果 |
|---|---|---|---|
| **A** | 完整流程骨架 + 可調 KWD stub，韌體自我量測 | 數字最真實、可演進為最終韌體；工作量最大 | **採用** |
| B | 同 A，但用公開 KWS 模型（ARM DS-CNN via X-CUBE-AI/TFLM）代替 stub | 數字是真模型但不是隊友的；多一套工具鏈。A 的 stub 參數可設成 DS-CNN 公開數字達到類似效果 | 不做，列為之後可選的驗證 |
| C | 只看 linker map + 試算表 | 最快，但量不到 stack/heap 峰值與 CPU 時間 | 不符合「量測」目的 |

## 5. 設計

### 5.1 資料流與時序

```
MP34DT01 x2 ──PDM──> DFSDM1 (2 ch, 48 kHz) ──DMA circular, ping-pong──> audio block (20 ms = 960 samples/ch)
                                                                          │
                                AudioTask (每 20 ms)                       ▼
                         ┌── VAD/能量閘 ── GCC-PHAT (1024-pt) ── TDOA + 信心 ──> DOA ring (≈1.5 s)
                         └── 單聲道 (L+R)/2 ── FIR decimate ÷3 ──> 320 samples @16 kHz ──> PCM ring
                                                                          │
                                KwdTask                                    ▼
                         MFCC (40 ms 窗 / 20 ms hop) ──> feature ring (49 x 10)
                         每 P ms 跑一次 kwd_run() (stub) ──> 分數平滑 ──> 命中?
                                                                          │ 命中 (或 user button)
                                                                          ▼
                         事件融合：取命中前 ~1 s 的 DOA ring，能量加權投票 → 左/右/不確定
                         冷卻時間 (預設 1.5 s) 防止一次呼叫多次震動
                                                                          │
                                BleTask                                   ▼
                         GATT notify 一筆事件
                                MonitorTask (每 1 s) ──UART──> 資源報告
```

### 5.2 參數（預設值，皆為集中在 `app_config.h` 的巨集，標 * 者可在執行期由 UART 指令修改）

| 參數 | 預設 | 來源 / 理由 |
|---|---|---|
| 擷取取樣率 | 48 kHz | proposal 已定；PDM clock 3.072 MHz（MP34DT01 範圍 1–3.25 MHz）、總降採樣 64 |
| audio block | 20 ms（960 樣本/ch） | 剛好等於 MFCC hop（320 @16 kHz），排程簡單 |
| GCC-PHAT FFT | 1024 點 real FFT | 960 樣本 zero-pad；只需 ±4 lag，循環相關的 wrap 不影響 |
| sub-sample 內插 | 拋物線內插 | 最便宜；survey 中比較其他作法 |
| 降採樣 | arm_fir_decimate_f32，÷3，約 48 taps | 截止約 7 kHz |
| MFCC | 40 ms 窗（640，FFT 補到 1024）、20 ms hop、10 係數、49 frames（1 s）、輸出 q7（MFCC_DEC_BITS = 1） | 與 ARM ML-KWS-for-MCU 的 DS-CNN 部署設定逐項一致（見 5.8） |
| KWD 推論週期 P* | 40 ms | |
| KWD stub arena 大小* | 20 KB | ≈ DS-CNN scratch 18 304 B + 輸入 490 B + 輸出；執行期可調，上限為預留區大小 |
| KWD stub 假權重（Flash） | 40 KB | ≈ DS-CNN-S 權重量級；編譯期巨集，推論時實際讀取以免被 linker 丟掉 |
| KWD stub CPU 時間* | 10 ms | 執行期可調 |
| 假事件模式* | button / 每 T 秒 / 關 | |
| DOA 彙整窗 | 命中前 1.0 s | 對應兩字名字長度 |
| 冷卻時間 | 1.5 s | |

### 5.3 模組

- **audio_capture**：DFSDM + DMA circular 雙緩衝，半滿/全滿回呼用 task notification 喚醒 AudioTask。偵測 overrun（上一塊還沒處理完下一塊就到）並累計 `dropped_blocks`。DFSDM 輸出 24-bit 於 32-bit 字，轉 float 並移除 DC。
- **doa**：
  - 能量閘：短時能量高於自適應噪聲底 +X dB 才算有效框，否則記錄為無效。
  - GCC-PHAT：`arm_rfft_fast_f32` 1024 點，兩聲道互功率譜除以模長，IFFT，只搜 ±4 lag，拋物線內插得 TDOA（µs）。
  - 信心：峰值 / 次峰（或 / 平均）比。
  - 每框寫入 DOA ring：{timestamp, tdoa_us, confidence, energy, valid}。
  - 開機自測：注入已知延遲（例如 +1.5、−2.0 樣本）的合成訊號，檢查估計誤差（仿 HW7 的 known-signal self test）。
- **features**：FIR 降採樣 + MFCC。**MFCC 必須與模型訓練時的前處理逐位對齊**，因此移植 ML-KWS-for-MCU `Deployment/Source/MFCC/mfcc.cpp` 的演算法成 C（float 運算：sample/32768、0.5−0.5cos 窗、1024 點 FFT、功率譜、mel 濾波器組、log、DCT（sqrt(2/N) 正規化），最後 ×2^MFCC_DEC_BITS、四捨五入、截到 int8），**不用** `arm_mfcc_f32`（細節不同，特徵會對不上）。feature ring 存 int8 49×10，新 hop 進來時 memmove 一格（同原 repo 的 `extract_features`）。
- **kwd（stub，與真模型同一介面）**
  ```c
  int  kwd_init(uint8_t *arena, size_t arena_bytes);
  int  kwd_run(const int8_t *features /* 49x10 q7 */, int n_frames, int n_coeffs,
               int8_t *scores /* softmax q7 */, int n_classes);
  ```
  類別數 `n_classes` 由模型決定（原 repo 12 類；隊友改訓練「小明」後可能是 silence / unknown / 小明 等少數幾類），流程不寫死。
  stub 行為：
  - arena 放在 linker script 新增的 `.kwd_arena` 區（SRAM3），大小 = `KWD_ARENA_MAX`；每次 `kwd_run` 對前 `arena_bytes` 做讀寫（例如以 features 為種子做 checksum 寫入），確保不會被最佳化、且真的觸碰到記憶體。
  - 以 DWT cycle counter busy-loop 到設定的 CPU 時間（busy-loop 中做實際的 MAC 運算並把結果寫回 arena，避免被最佳化）。
  - 依假事件模式輸出分數：button 按下後或每 T 秒，連續幾次輸出高分，其餘低分。
  - 換真模型時只換 `kwd.c`，介面不變。
- **event_fusion**：分數平滑（沿用原 repo `average_predictions` 的作法：最近 `sliding_window_len` 次推論結果取平均，top class 為目標名字且平均分數超過門檻）→ 命中 → 彙整 DOA ring → 結果 {LEFT, RIGHT, UNCERTAIN}。判定：有效框數不足或左右票數接近 → UNCERTAIN。正負號與左右的對應用實測校正。
- **ble**（介面規格，手機 app 依此實作，之後變更要同步改 app）：BlueNRG-MS（X-CUBE-BLE1 或板子範例中的 middleware），廣播名稱 `NameAlert`，一個自訂 128-bit service，兩個 characteristic（UUID 已定，與 `App/Inc/ble_app.h` 一致）：
  - Service `f2269328-c07c-4116-9918-222d1069d3ba`
  - Event `dba22a1d-d8db-48b8-afc5-974ffe7f5dc5`
  - Status `de38e7d1-3c2c-41b1-b1a7-10cb9877633f`

  - **Event**（notify）：7 bytes `seq(u8), direction(u8: 0=L,1=R,2=U), confidence(u8 0–100), keyword_id(u8), angle(i8), angle_left(i8), angle_right(i8)`。
    - 角度：度，以麥克風軸的垂直方向（broadside）為 0，負 = 左、正 = 右，範圍 −90…+90。兩顆麥克風分不出前後，每個角度同時代表它的前後鏡像，UI 以鏡像扇形顯示。`0x80`（−128）= 角度不明。
    - 角度扇形（2026-11-19 新增）：融合窗內有效框的 tdoa 換成角度 `θ = −asin(τ / 47 µs)`（47 µs 為本板實測側向值），以能量加權取中位數為 `angle`、第 10 / 90 百分位為兩側邊界（扇形內含 80% 證據）。有效框 < `FUSION_MIN_FRAMES` 或扇形寬於 120° → 三個角度皆為 `0x80`。
    - `direction`（2026-11-19 起）：由扇形中心決定，≤ −10° 為 L、≥ +10° 為 R，介於其間（正前 / 正後）或角度不明為 U，與 `angle` 永不矛盾；`confidence` 仍是左右投票的一致度。
  - **Status**（notify + read，**必做**）：每 2 s 一次心跳，4 bytes `uptime_s(u16 LE), state(u8: 0=idle 1=listening 2=cooldown), fw_flags(u8)`。手機用心跳是否中斷判斷「斷線」與「等待叫名」，對應 proposal 展示條件。
- **monitor**：見 5.5。
- **uart_cmd**：簡單文字指令，例如 `arena 98304`、`cpu 15000`、`period 40`、`fake button|timer 5|off`、`report`。

### 5.4 Task 與優先權

| Task | 優先權 | 觸發 | 內容 |
|---|---|---|---|
| AudioTask | Realtime/High | DMA 回呼 notify（每 20 ms） | 轉換、DOA、降採樣，寫 ring |
| KwdTask | AboveNormal | 每個新 hop；每 P ms 推論 | MFCC、`kwd_run`、平滑、事件融合 |
| BleTask | Normal | queue | BLE 事件處理、notify |
| MonitorTask | Low | 每 1 s | 收集並印出報告 |

即時性規則：AudioTask 必須在 20 ms 內完成（否則 `dropped_blocks++`）；KwdTask 若在下一個推論時間點還沒跑完，`skipped_inferences++`。

### 5.5 量測方法

- **靜態**：build 後由 `arm-none-eabi-size` 與 `.map` 統計各 section、各模組（.o）的 `.text/.rodata/.data/.bss`，用一支 PC 端小腳本整理成表（FFT twiddle 表、mel 濾波器組、BLE stack 分開列）。
- **動態 RAM**：各 task `uxTaskGetStackHighWaterMark`、`xPortGetMinimumEverFreeHeapSize`；必要時用 stack painting 看 MSP（ISR stack）用量。
- **CPU**：DWT CYCCNT 量各階段（DOA、decimate、MFCC、kwd_run、BLE）的 min/avg/max cycle；用 idle hook 計數或 FreeRTOS run-time stats 算 CPU 負載。
- **報告格式**（每秒一行 + 指令 `report` 輸出完整版），例如：
  ```
  #STAT t=12s cpu=38% drop=0 skip=0 doa_us=210/260 mfcc_us=900/1100 kwd_us=10010/10030 heap_min=18432 ...
  #BUDGET ram_used=XXXK ram_free_total=YYYK sram3_free_contig=ZZZK kwd_max_ms@P40=WW
  ```
- **求 KWD 上限的程序**：
  1. RAM：free = 各 SRAM 區大小 − 靜態使用 − heap/stack 峰值；SRAM3 剩餘最大連續區即模型 arena 上限（同時列 Flash 剩餘給模型權重）。
  2. CPU：在 BLE 連線、UART 報告開啟的狀態下，逐步加大 stub CPU 時間，直到 `drop>0` 或 `skip>0`，前一檔即每次推論可用時間上限；對幾個 P（20/40/100 ms）各做一次。
  3. 記錄於 survey 文件，作為交給隊友的模型預算。

### 5.6 驗證

- DOA 自測（合成延遲）通過。
- 實測：人或喇叭在左、右、正前方約 1 m 發聲，各 20 次，記錄 TDOA 分佈與左/右/不確定判定結果。
- 端到端：button 模式下對著左/右喊，手機（nRF Connect）收到正確方向的 notify；冷卻時間有效。
- 資源報告數字與 `.map` 靜態統計一致；改變 stub arena/CPU 參數時報告隨之變化（證明 stub 沒被最佳化掉）。

### 5.7 Survey 文件內容

位置：`final/docs/doa-survey.md`
- 兩麥 21 mm 下的 DOA 作法比較：ILD（音量差，21 mm 幾乎無效）、時域互相關、GCC-PHAT、提高取樣率 / 內插、SRP-PHAT / MUSIC（需更多麥克風，不適用）、學習式 DOA。
- 前後混淆與左右判定的物理限制、混響的影響。
- 各作法的 RAM / Flash / CPU 估算，以及本專案實測數字。
- 給隊友的 KWD 模型預算（5.5 的結果）。

### 5.8 KWS 模型整合方式（隊友的模型如何塞進這個流程）

前提（**我的推定，待隊友確認**）：proposal 所說「GitHub 上適用 STM32 的開源關鍵詞模型」是 **ARM-software/ML-KWS-for-MCU** 的 DS-CNN。

該 repo 的部署事實（讀自原始碼）：
- 前處理：16 kHz、40 ms 窗 / 20 ms hop、10 MFCC、49 frames → 490 個 int8 輸入（MFCC_DEC_BITS = 1）。→ 本流程的 16 kHz 分支與 features 模組完全照此設計。
- 推論：C++ `DS_CNN::run_nn(q7_t *in, q7_t *out)`，用舊版 CMSIS-NN q7 kernel，scratch buffer 18 304 B，輸出接 `arm_softmax_q7`；權重以 C 陣列編進 Flash。
- 原示範板 DISCO_F746NG / NUCLEO_F411RE，用 mbed-cli；`kws.h` 依賴 `mbed.h`。
- 依 ARM 論文 "Hello Edge"（2017）DS-CNN-S 權重約 38.6 KB、約 5.4 M ops；M/L 版本約 190 KB / 500 KB（**數字待 survey 時對照原文**）。L4S5 的 Flash/RAM 對 S、M 都放得下，L 版 RAM/CPU 需實測。

整合步驟（交給隊友的 checklist，也是 survey 的一節）：
1. 只取 `Source/NN/DS_CNN/`（`ds_cnn.cpp/.h`、權重標頭）與 `Source/NN/nn.h`；**不取** `kws.cpp`（mbed 依賴），其邏輯已由本流程的 features + event_fusion 取代。
2. CMake 開啟 C++（`enable_language(CXX)`），用一層 `extern "C"` 包出上面的 `kwd_init / kwd_run`，取代 stub 的 `kwd.c`。scratch buffer 指到 `.kwd_arena`。
3. 舊版 CMSIS-NN q7 函式（如 `arm_convolve_HWC_q7_*`、`arm_depthwise_separable_conv_HWC_q7_nonsquare`）在新版 CMSIS-NN 已移除；**需鎖定該 repo 使用的 CMSIS_5 版本**的 NN 原始碼一起編譯（風險項，實作時先驗證能編過）。
4. 用自訂關鍵字重新訓練後，輸出類別數與量化參數（各層 bias/out shift）會變，`ds_cnn.h` 一起更新即可，流程不變。
5. 驗證特徵一致：在 PC 上用同一段 wav 跑原 repo 的 MFCC 與板上 MFCC，比對 49×10 int8 是否一致（允許 ±1）。

**實作狀態（2026-11-19）**：已接入原 repo 預訓練 DS-CNN（12 類，暫以 `yes` 代替名字，`KWD_TARGET_CLASS 2`）。未用 C++ 包裝，改把 `run_nn` 移植成 C（`App/Src/kwd_dscnn.c`），權重與 avepool 放 `App/Model/ds_cnn/`；板上附的 CMSIS-NN 即舊版 q7 kernel，免另鎖版本。主機測試 `test_kwd_dscnn`：C 版與原 C++ 版輸出逐位元組相同；原 repo 範例錄音經本流程 MFCC（與參考實作差 0）+ C 版 → `right` 99%，與參考流程一致。CMake `-DKWD_MODEL=stub` 可切回 stub。板上推論時間待量測。

備案：若隊友改走 TFLM / X-CUBE-AI（如 MLPerf Tiny 的 DS-CNN），介面同樣是 int8 49×10 輸入，只是 runtime 另有數十 KB Flash 與固定 RAM 開銷；預算報告另列「runtime 開銷預留」一行。

## 6. 專案位置與結構

`final/firmware/`（CubeMX + CMake，比照 HW7）：
```
App/Inc, App/Src: app_config.h, audio_capture, doa, features, kwd (stub), event_fusion, ble_app, monitor, uart_cmd
tools/: map_report.py（靜態統計）、log_parse.py（可選，整理 UART 報告）
```

## 7. 時程（進度報告在 3 週後，約 2026-12-10）

優先順序依「隊友最需要的東西先給」：
- **第 1 週**：L4S5 CubeMX 專案、DFSDM 雙麥收音、UART 監控、GCC-PHAT + 自測、左右實測。→ 能展示方向估計。
- **第 2 週**：降採樣 + MFCC（對齊 ML-KWS）、KWD stub、事件融合、BLE（Event + Status）；跑 CPU sweep。→ **交給隊友第一版模型預算**。
- **第 3 週**：survey 文件（DOA 比較 + 實測數字 + 5.8 整合 checklist）、手機 app 最小版（另一份設計）、進度報告整理。

## 8. 留給實作者決定的部分

- L4S5 的麥克風、BLE 腳位與 BSP / middleware 來源（以 UM2708 與 ST 官方範例為準）。
- DFSDM 濾波器階數（sinc3/sinc4）、積分器設定、增益。
- CMSIS-DSP 版本與 MFCC 實作方式。
- 能量閘門檻與 DOA 投票門檻的具體數值（以實測調整）。
- FreeRTOS heap 大小與各 task stack 初值（之後依量測結果收斂）。
