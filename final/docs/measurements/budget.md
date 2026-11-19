# KWD 資源預算（實測）

日期：2026-11-19。板子：B-L4S5I-IOT01A，120 MHz。韌體：Release，KWD 為 stub（`kwd_stub.c`：讀 40 KB 假權重、寫 arena、忙等到指定時間）。

## 給隊友的總結

> **模型 RAM ≤ 384 KB（RAM3 整塊保留給 arena）+ SRAM1/2 剩餘約 100 KB；Flash ≤ 約 1.8 MB；每次推論 ≤ 12 ms @ 20 ms、≤ 28 ms @ 40 ms、≤ 72 ms @ 100 ms 週期。**

- RAM：arena（`.kwd_arena`，SRAM3 0x20040000 起 384 KB）目前 stub 只用 20 KB，可用 `arena <bytes>` 調整。SRAM1/2 靜態用量 146–147 KB / 256 KB，剩 109 KB；FreeRTOS heap 最低剩 43 KB。建議模型的權重以外的 buffer 都放 arena。
- Flash：已用 178.7 KB / 2048 KB，其中 40 KB 是 stub 的假權重（換真模型時會拿掉）→ 真模型權重可用約 1.8 MB（保留餘裕）。
- 推論時間：以「CPU ≤ 90%，且 30 s 內無漏框 / 漏 hop / 跳過推論」為準（留 10% 給 BLE 與監控 task）。數字是**牆鐘時間**（包含被 Audio task 搶占的時間），與在板上量真模型 `kwd_us` 的方式相同。

## 接上 DS-CNN 後（2026-11-19，`KWD_MODEL=dscnn`，目前預設）

| 項目 | 用量 | 剩餘 | 備註 |
|---|---:|---:|---|
| Flash | 168.8 KB / 2048 KB | 1879 KB | DS-CNN 權重 22.7 KB + 程式 1.3 KB、CMSIS-NN kernel 5.8 KB；比 stub 少 10 KB（假權重 40 KB 拿掉） |
| SRAM1/2 靜態 | 147.6 KB / 256 KB | 108.4 KB | 比 stub 多 0.6 KB（fusion 扇形排序暫存） |
| FreeRTOS heap（64 KB） | 最低剩 33.7 KB | — | hop 佇列 4 → 12 格多用約 10 KB |
| SRAM3 arena | 48 KB 配置 / 384 KB | 336 KB | 實用 18.3 KB 暫存 + 22.7 KB 權重複本（約 41 KB） |
| Task stack 用量（配置） | Monitor 0.9 / 2 KB、Audio 1.0 / 4 KB、Kwd 0.7 / 4 KB、Ble 0.6 / 2 KB | — | 板上 high-water mark |

推論：112 ms / 次（conv1 13.7、depthwise 25.6、pointwise 70.7、pool+fc 1.7 ms，牆鐘時間含被 Audio 搶占），週期 200 ms，CPU 74%，`drop`/`dropped_hops`/`skip` 皆 0。

## TFLite Micro + MicroNet Small（2026-11-19，`-DKWD_MODEL=tflm`，非預設）

模型：ARM ML-Zoo MicroNet Small int8（114.5 KB，Speech Commands 95.3%）。執行環境：TFLM（Arduino 版原始碼樹 2023-12）+ 新版 CMSIS-NN s8 kernel。

| 項目 | DS-CNN（預設） | MicroNet-S（TFLM） |
|---|---:|---:|
| 乘加次數 / 次 | 2.66 M | 8.33 M |
| 推論時間 | 112 ms | 359 ms（模型複製到 RAM；在 Flash 時 373 ms） |
| 週期 / 平滑 | 200 ms / 3 次平均 | 600 ms / 不平均 |
| CPU | 74% | 約 76% |
| Flash | 168.8 KB | 316 KB（TFLM 約 135 KB + 模型 112 KB） |
| Arena | 48 KB（實用約 41 KB） | 192 KB（模型複本 112 KB + 張量 63 KB） |
| FreeRTOS heap 最低剩 | 33.7 KB | 24.2 KB（hop 佇列 20 格） |

逐層（`report` 的 `#KWDOP`）：第一層 4×10 卷積 1.65 M 乘加 89 ms（約 6.5 cycle/乘加）、1×1 卷積約 3.5 cycle/乘加、depthwise 3×3 約 25 cycle/乘加（每個輸出只有 9 次乘加，逐通道重新量化的開銷為主）。新版 s8 kernel 在 Cortex-M4（無 MVE）上沒有比舊版 q7 快；模型複製到 RAM 只快 4%，瓶頸不在 Flash。

驗證（主機測試 `test_kwd_tflm`）：ML-Zoo 參考輸入 → 輸出與 ML-Zoo 參考輸出逐位元相同；本流程 MFCC 與 ARM ML evaluation kit 的 MFCC 參考值誤差 < 1e-4；ML-KWS 範例錄音 → `right`（60%），與 DS-CNN 一致。注意 MicroNet 的輸出類別是字母順序（eval kit `micronet_kws_labels.txt`），ML-Zoo README 指向 ML-KWS labels 是錯的；`kwd_tflm.cc` 已重排成 ML-KWS 順序。

結論：預設維持 DS-CNN。TFLM 整合保留，供日後組員自訓的 `.tflite`（Keras → int8）直接替換；模型需控制在約 3 M 乘加以內才能維持 200 ms 週期。

## 各階段耗時（板上 `#STAT`，平均/最大）

| 階段 | 每次 | 週期 | 佔用 |
|---|---:|---:|---:|
| Audio（DFSDM 區塊 → DOA GCC-PHAT） | 3.50 / 3.51 ms | 20 ms | 17.5% |
| 降採樣 + MFCC（每 hop） | 1.21 / 1.21 ms | 20 ms | 6.0% |
| KWD stub 固定開銷（`cpu 0`：讀權重 + 寫 arena） | 1.33 ms | 推論週期 | — |

無推論負載時 CPU：33%（20 ms 週期）、30%（40 ms）、28%（100 ms），即固定負載約 26%。

## CPU sweep

方法：UART `period P` + `cpu X`，每檔 3 s 穩定 + 30 s 觀察，往上掃到第一次失敗即停並以 SWD 重置。判準：`#OK` 回應、`kwd_us` 與設定相符（±10%）、`drop`/`dropped_hops`/`skip` 增量為 0、CPU 最大值 ≤ 90%、`#STAT` 正常更新。

| 週期 | 通過的最大推論時間 | CPU | 第一個失敗 | 失敗時 CPU |
|---:|---:|---:|---:|---:|
| 20 ms | **12 ms** | 87% | 13 ms | 92%（監控 task 開始掉 `#STAT`） |
| 40 ms | **28 ms** | 88% | 30 ms | 93% |
| 100 ms | **72 ms** | 88–89% | 74 ms | 90–91% |

詳細（每檔）：

| 週期 | cpu_us | CPU 平均 | 結果 |
|---:|---:|---:|---|
| 20 | 0 | 33.1% | pass |
| 20 | 10 000 | 77% | pass |
| 20 | 11 000 | 82% | pass |
| 20 | 12 000 | 87% | pass |
| 20 | 13 000 | 92% | fail（CPU） |
| 40 | 0 | 30% | pass |
| 40 | 22 000 | 73.1% | pass |
| 40 | 24 000 | 78% | pass |
| 40 | 26 000 | 83% | pass |
| 40 | 28 000 | 88% | pass |
| 40 | 30 000 | 93% | fail（CPU） |
| 100 | 60 000 | 76.1% | pass |
| 100 | 64 000 | 80% | pass |
| 100 | 66 000 | 82% | pass |
| 100 | 68 000 | 84% | pass |
| 100 | 70 000 | 86% | pass |
| 100 | 72 000 | 88% | pass |
| 100 | 74 000 | 90%（最大 91%） | fail（CPU） |

觀察：
- 所有檔位都沒有漏框或跳過推論，失敗都是 CPU > 90%。CPU 接近 100% 時，Kwd（AboveNormal）會餓死 Monitor（Low）：`#STAT` 仍會印但 UART 指令不再被處理。20 ms 週期 15 ms 推論時 CPU 100% 仍無 `skip`，但系統已無餘裕，不採用。
- BLE：20、100 ms 兩組在 advertising 狀態量測，40 ms 一組 BLE 已連線；兩者 CPU 無可見差異。
- **未解問題**：量測期間板子兩次自行重開機（約 25 分鐘內，一次在 100% 負載約 8 分鐘後，一次在沒有任何指令送達時）。韌體沒有 watchdog，HardFault / assert / Error_Handler 都是無窮迴圈，沒有軟體重置路徑；原因待查（電源 / ST-LINK / BLE 模組）。

## 靜態用量（`python tools/map_report.py build/Release/firmware.map`）

與 `arm-none-eabi-size`（text 182 824 + data 128 = 178.7 KB）及板上 `#BUDGET`（flash_used=178K、ram12_static=146K）一致，差異 < 1 KB。`RAM` = SRAM1 + SRAM2（0x20000000，256 KB）；`RAM2`（0x10000000）是 SRAM2 的別名，未另外使用。

## Regions

| Region | Size (KB) | Used (KB) | Free (KB) |
|---|---:|---:|---:|
| RAM | 256.0 | 147.6 | 108.4 |
| RAM2 | 64.0 | 0.0 | 64.0 |
| RAM3 | 384.0 | 384.0 | 0.0 |
| FLASH | 2048.0 | 179.9 | 1868.1 |

## RAM by group (bytes)

| Group | text | rodata | data | bss | arena | other | total |
|---|---:|---:|---:|---:|---:|---:|---:|
| FreeRTOS | 0 | 0 | 4 | 69529 | 0 | 0 | 69533 |
| App/doa | 0 | 0 | 0 | 20260 | 0 | 0 | 20260 |
| App/app | 0 | 0 | 21 | 17642 | 0 | 0 | 17663 |
| App/mfcc | 0 | 0 | 0 | 17116 | 0 | 0 | 17116 |
| App/audio_capture | 0 | 0 | 0 | 15844 | 0 | 0 | 15844 |
| App/decim | 0 | 0 | 0 | 4040 | 0 | 0 | 4040 |
| App/fusion | 0 | 0 | 0 | 2149 | 0 | 0 | 2149 |
| App/features | 0 | 0 | 0 | 1770 | 0 | 0 | 1770 |
| libc/libm/libgcc | 0 | 0 | 80 | 385 | 0 | 0 | 465 |
| BLE stack | 0 | 0 | 0 | 364 | 0 | 0 | 364 |
| Core (CubeMX) | 0 | 0 | 4 | 232 | 0 | 0 | 236 |
| HAL | 0 | 0 | 5 | 40 | 0 | 0 | 45 |
| App/kwd_stub | 0 | 0 | 4 | 17 | 0 | 0 | 21 |
| App/ble_app | 0 | 0 | 0 | 14 | 0 | 0 | 14 |

## RAM3 by group (bytes)

| Group | text | rodata | data | bss | arena | other | total |
|---|---:|---:|---:|---:|---:|---:|---:|
| KWD arena | 0 | 0 | 0 | 0 | 393216 | 0 | 393216 |

## FLASH by group (bytes)

| Group | text | rodata | data | bss | arena | other | total |
|---|---:|---:|---:|---:|---:|---:|---:|
| CMSIS-DSP | 5192 | 77800 | 0 | 0 | 0 | 0 | 82992 |
| App/kwd_stub | 392 | 40960 | 0 | 0 | 0 | 0 | 41352 |
| libc/libm/libgcc | 20180 | 1521 | 0 | 0 | 0 | 24 | 21725 |
| HAL | 12788 | 40 | 0 | 0 | 0 | 0 | 12828 |
| FreeRTOS | 10264 | 898 | 0 | 0 | 0 | 0 | 11162 |
| App/app | 3456 | 168 | 0 | 0 | 0 | 0 | 3624 |
| BLE stack | 1964 | 10 | 0 | 0 | 0 | 0 | 1974 |
| Core (CubeMX) | 1500 | 108 | 0 | 0 | 0 | 0 | 1608 |
| App/doa | 1220 | 0 | 0 | 0 | 0 | 0 | 1220 |
| App/fusion | 1084 | 12 | 0 | 0 | 0 | 0 | 1096 |
| App/mfcc | 1076 | 0 | 0 | 0 | 0 | 0 | 1076 |
| App/audio_capture | 792 | 0 | 0 | 0 | 0 | 0 | 792 |
| App/ble_app | 592 | 58 | 0 | 0 | 0 | 0 | 650 |
| startup | 526 | 0 | 0 | 0 | 0 | 0 | 526 |
| App/uart_cmd | 476 | 0 | 0 | 0 | 0 | 0 | 476 |
| App/decim | 60 | 192 | 0 | 0 | 0 | 0 | 252 |
| App/doa_synth | 240 | 0 | 0 | 0 | 0 | 0 | 240 |
| App/features | 224 | 0 | 0 | 0 | 0 | 0 | 224 |
| App/stats | 82 | 0 | 0 | 0 | 0 | 0 | 82 |
| App/perf | 52 | 0 | 0 | 0 | 0 | 0 | 52 |
| App/ble_payload | 42 | 0 | 0 | 0 | 0 | 0 | 42 |

## Notable items

| Item | Bytes | KB |
|---|---:|---:|
| kwd_fake_weights | 40960 | 40.0 |
| CMSIS FFT tables | 77800 | 76.0 |
| KWD arena | 393216 | 384.0 |
