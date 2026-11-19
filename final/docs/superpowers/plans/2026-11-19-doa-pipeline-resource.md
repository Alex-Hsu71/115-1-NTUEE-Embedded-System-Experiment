# DOA 流程骨架與資源量測 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 在 B-L4S5I-IOT01A 上跑起「雙麥收音 → GCC-PHAT 方向 → 16 kHz MFCC → KWD stub → 事件融合 → BLE」完整流程，並由韌體自行回報資源用量，算出留給 KWD 模型的 RAM / Flash / CPU 預算。

**Architecture:** CubeMX 產生 L4S5 + FreeRTOS(CMSIS-RTOS2) + CMake 基底；DFSDM、DMA、BLE SPI 由 App 層手動初始化（同 HW7 對 I2C/SPI 的作法）。純運算模組（doa、decim、mfcc、kwd_stub、fusion、uart_cmd、ble_payload、stats）不碰 HAL，在 PC 上用 host gcc + CMSIS-DSP 原始碼做單元測試；硬體相關模組以上板量測驗證。

**Tech Stack:** STM32CubeMX 6.18.1、STM32Cube FW_L4 V1.18.2（HAL、CMSIS-DSP 1.6.0、legacy CMSIS-NN）、FreeRTOS CMSIS-RTOS2、arm-none-eabi-gcc + CMake + Ninja、host MinGW gcc（測試）、Python 3（無 numpy；工具只用標準函式庫）、BlueNRG-MS（移植自 CubeL4 `Projects/B-L475E-IOT01A/Applications/BLE/Common`）。

**Spec:** `final/docs/superpowers/specs/2026-11-19-doa-pipeline-resource-design.md`

## Global Constraints

- 板子：B-L4S5I-IOT01A / STM32L4S5VITx，SYSCLK 120 MHz；不考慮 L475 相容。
- 所有路徑以 `final/firmware/` 為專案根目錄（下稱 `fw/`）。
- 參數集中在 `fw/App/Inc/app_config.h`，數值照 spec 5.2：擷取 48 kHz、block 20 ms（960 樣本/ch）、GCC-PHAT 1024 點、±4 lag、拋物線內插、÷3 降採樣、MFCC 40 ms 窗 / 20 ms hop / 10 係數 / 49 frames / q7（MFCC_DEC_BITS = 1）、推論週期預設 40 ms、stub arena 預設 20 KB、假權重 40 KB、stub CPU 預設 10 ms、彙整窗 1000 ms、冷卻 1500 ms。
- MFCC 必須與 ARM ML-KWS-for-MCU `Deployment/Source/MFCC/mfcc.cpp` 對齊（±1 LSB），不用 `arm_mfcc_f32`。
- KWD 介面固定為 `kwd_init(uint8_t*, size_t)` / `kwd_run(const int8_t*, int, int, int8_t*, int)`；類別數不寫死。
- BLE：廣播名 `NameAlert`；Event characteristic（notify，4 B：seq, direction 0=L/1=R/2=U, confidence 0–100, keyword_id）；Status characteristic（notify+read，每 2 s，4 B：uptime_s u16 LE, state 0=idle/1=listening/2=cooldown, fw_flags）。
- 方向號誌約定：`tdoa_us = t_arrival_right − t_arrival_left`；**> 0 表示聲源在左**。
- Host 編譯前先 `export PATH=/c/msys64/mingw64/bin:$PATH`（否則 MinGW gcc 會無訊息失敗）。
- 每個 task 結束都 commit；commit message 結尾加 `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`。

## Review Focus

1. **完全安靜或只有底噪時命中**（stub button 在沒人說話時按下）→ 應回 UNCERTAIN，不能沿用舊方向或除以零。→ Task 2 `test_doa_silence_no_nan`、Task 5 `test_fusion_no_valid_frames_uncertain`。
2. **近距離大聲喊造成削波** → 方向號誌仍正確。→ Task 2 `test_doa_clipped_signal_sign`。
3. **正前方說話（TDOA ≈ 0）** → UNCERTAIN，不能亂判左右。→ Task 5 `test_fusion_front_uncertain`。
4. **手機沒連線時事件發生** → 流程不卡住、事件丟棄並計數。→ Task 8 Step「斷線送事件」。
5. **UART 指令打錯或超出範圍**（arena 大於預留區、週期不是 20 的倍數）→ 拒絕並回錯誤，不改設定。→ Task 6 `test_cmd_rejects_out_of_range`。

---

## File Structure

```
fw/
  firmware.ioc, CMakeLists.txt, CMakePresets.json, cmake/      (CubeMX 產生；CMakeLists 手改加入 App 檔)
  STM32L4S5XX_FLASH.ld                                          (手改：RAM 拆成 RAM12 + RAM3，.kwd_arena)
  Core/ Drivers/                                                 (CubeMX 產生；Drivers/CMSIS/DSP 與 NN 原始碼從 package 補齊)
  App/Inc/  app_config.h perf.h doa.h decim.h decim_coeffs.h mfcc.h features.h
            kwd.h kwd_stub.h fusion.h uart_cmd.h stats.h ble_payload.h ble_app.h audio_capture.h
  App/Src/  app.c perf.c doa.c decim.c mfcc.c features.c kwd_stub.c fusion.c uart_cmd.c stats.c
            ble_payload.c ble_app.c audio_capture.c
  App/BLE/  (自 L475 BLE Common 移植的 ble_core / tl / hw / utilities)
  tests/    CMakeLists.txt test_util.h fakes/perf_fake.c ref/mlkws_mfcc.{h,cpp} test_*.c
  tools/    gen_decim_coeffs.py map_report.py test_map_report.py
final/docs/doa-survey.md
```

責任分界：`*.c` 中只有 `app.c`、`perf.c`、`audio_capture.c`、`ble_app.c` 可以 include HAL / CMSIS-RTOS；其餘純運算模組只依賴 `app_config.h`、`arm_math.h`、`perf.h`。

---

### Task 1: L4S5 韌體基底、UART、DWT 計時、RAM3 arena 區

**Files:**
- Create: `fw/`（CubeMX 產生）、`fw/App/Inc/app_config.h`、`fw/App/Inc/perf.h`、`fw/App/Src/perf.c`、`fw/App/Src/app.c`
- Modify: `fw/CMakeLists.txt`、`fw/STM32L4S5XX_FLASH.ld`（實際檔名以 CubeMX 產生為準）、`fw/Core/Inc/FreeRTOSConfig.h`（USER CODE 區）

**Interfaces:**
- Produces:
  - `void app_start(void);`（`main.c` 的 `StartDefaultTask` 或 `osKernelStart` 前呼叫，建立所有 task）
  - `void uart_printf(const char *fmt, ...);`（宣告於 `app.c` 對外的 `app.h`，thread-safe：以 mutex 保護 `HAL_UART_Transmit`）
  - `perf.h`：`#define CPU_HZ 120000000u`、`void perf_init(void);`、`uint32_t perf_cycles(void);`、`static inline uint32_t perf_us_to_cycles(uint32_t us)`、`static inline uint32_t perf_cycles_to_us(uint32_t c)`
  - linker：`.kwd_arena (NOLOAD)` 位於 `RAM3`；符號 `_kwd_arena_start`、`_kwd_arena_end`；`app_config.h` 中 `KWD_ARENA_MAX (384u*1024u)`

- [ ] **Step 1: 用 CubeMX 產生專案**

  以 `C:\Users\academic\AppData\Local\Programs\STM32CubeMX\STM32CubeMX.exe` 開 board selector `B-L4S5I-IOT01A`（不要 "initialize all peripherals in default mode"），設定：SYSCLK 120 MHz（PLL，Range 1 boost）、USART1 115200 8N1 async（ST-LINK VCP）、FreeRTOS CMSIS_V2、`configTOTAL_HEAP_SIZE = 65536`、HAL timebase = TIM6、Toolchain = CMake、Project name `firmware`、路徑 `final/firmware`、"Copy all used libraries"。
  若無法用 CubeMX script 模式（`STM32CubeMX.exe -q script.txt`）完成上述設定，**停下來請使用者在 GUI 操作**，並把上面這段設定清單給他。
  參照 HW7：`git show HEAD:HW7/HW7/HW7.ioc`、`HW7/HW7/CMakeLists.txt`。

- [ ] **Step 2: 補 CMSIS-DSP / CMSIS-NN 原始碼**

  從 `~/STM32Cube/Repository/STM32Cube_FW_L4_V1.18.2/Drivers/CMSIS/` 複製 `DSP/Include`、`DSP/Source`、`DSP/Lib/GCC`、`NN/Include`、`NN/Source` 到 `fw/Drivers/CMSIS/`（若 CubeMX 已複製則略過）。韌體連結 `libarm_cortexM4lf_math.a`（同 HW7）。

- [ ] **Step 3: 改 linker script**

  將單一 RAM 拆成 `RAM12 (xrw) : ORIGIN = 0x20000000, LENGTH = 256K` 與 `RAM3 (xrw) : ORIGIN = 0x20040000, LENGTH = 384K`（先對照 RM0432 確認 L4S5 SRAM1/2/3 位址連續；若不連續依實際位址調整）。原本所有 RAM section 指向 `RAM12`；新增 `.kwd_arena (NOLOAD) : { _kwd_arena_start = .; *(.kwd_arena) _kwd_arena_end = .; } > RAM3`。

- [ ] **Step 4: 實作 `perf.c`、`app.c` 骨架、`app_config.h`**

  `perf_init` 開 DWT CYCCNT。`app.c` 建立 MonitorTask（Low 優先權、stack 2048 B），每 1 s 印 `#STAT t=<s>s heap_min=<xPortGetMinimumEverFreeHeapSize> mon_stack_hwm=<bytes>`。開機印 `#BOOT firmware L4S5 sysclk=<HAL_RCC_GetSysClockFreq()>`。`app_config.h` 先放 Global Constraints 中的全部常數（之後 task 會用到），外加 `AUDIO_FS_HZ_ACTUAL`（Task 3 依 DFSDM 實際時脈填入，先設 `48000.0f`）。
  FreeRTOSConfig.h：`configGENERATE_RUN_TIME_STATS 1`，run-time counter 用 `perf_cycles()`；`configUSE_IDLE_HOOK 0`。

- [ ] **Step 5: 編譯、燒錄、看輸出**

  Run: `cd fw && cmake --preset Debug && cmake --build --preset Debug`
  Expected: 無 error，產生 `build/Debug/firmware.elf`；`arm-none-eabi-size build/Debug/firmware.elf` 有輸出。
  燒錄：`"/c/ST/STM32CubeIDE_2.2.0/STM32CubeIDE/plugins/com.st.stm32cube.ide.mcu.externaltools.cubeprogrammer.win32_2.2.500.202603051304/tools/bin/STM32_Programmer_CLI.exe" -c port=SWD -w build/Debug/firmware.elf -rst`
  序列埠（115200）Expected：`#BOOT ... sysclk=120000000`，之後每秒一行 `#STAT`。
  檢查 `build/Debug/firmware.map`：`.kwd_arena` 位址落在 `0x20040000` 起。

- [ ] **Step 6: Commit**

  `git add final/firmware && git commit -m "fw: L4S5 base project with UART stats, DWT timer, RAM3 arena region"`（`.gitignore` 排除 `build/`）

---

### Task 2: Host 測試框架 + DOA 模組（GCC-PHAT）

**Files:**
- Create: `fw/tests/CMakeLists.txt`、`fw/tests/test_util.h`、`fw/tests/fakes/perf_fake.c`、`fw/tests/test_doa.c`、`fw/App/Inc/doa.h`、`fw/App/Src/doa.c`、`fw/App/Inc/doa_synth.h`、`fw/App/Src/doa_synth.c`

**Interfaces:**
- Consumes: `app_config.h`（`AUDIO_BLOCK_SAMPLES 960`、`DOA_FFT_LEN 1024`、`DOA_MAX_LAG 4`、`AUDIO_FS_HZ_ACTUAL`）
- Produces（`doa.h`）：
  ```c
  typedef struct { uint32_t t_ms; float tdoa_us; float confidence; float energy_db; uint8_t valid; } doa_frame_t;
  void doa_init(void);
  void doa_process(const float *left, const float *right, uint32_t t_ms, doa_frame_t *out); /* n = AUDIO_BLOCK_SAMPLES */
  ```
  新增常數：`DOA_GATE_DB 6.0f`、`DOA_MIN_CONF 8.0f`（我的初值，Task 3 實測調整）。
- Test harness（`test_util.h`）：`CHECK(cond)`、`CHECK_NEAR(a,b,tol)`、`TEST_MAIN_END()`（印失敗數、回傳非 0）。每個 `test_*.c` 一個執行檔，以 `add_test` 註冊到 ctest。`tests/CMakeLists.txt` 直接編 `../Drivers/CMSIS/DSP/Source` 中用到的 .c（不定義 `ARM_MATH_CM4`）與 `../App/Src` 的純運算模組；`perf_fake.c` 提供 `perf_cycles()`，每次呼叫前進 `perf_fake_step` 個 cycle（預設 1000，可由測試設定）。

演算法（signature 與測試未決定的部分）：
```
X = rfft(L·zero-pad), Y = rfft(R·zero-pad)
G[k] = conj(X[k])·Y[k] / (|X[k]||Y[k]| + 1e-12)
r = irfft(G)                      ; r[τ] 峰值 τ>0 表示 R 落後 L
在 τ ∈ [−DOA_MAX_LAG, +DOA_MAX_LAG]（負 lag 取 r[N+τ]）找峰 τ0，
用 r[τ0−1], r[τ0], r[τ0+1] 拋物線內插得 δ
tdoa_us = (τ0+δ)/AUDIO_FS_HZ_ACTUAL·1e6
confidence = r[τ0] / rms(r[0..N-1])
energy_db = 10·log10(mean(L²+R²)/2 + 1e-20)
噪聲底：首框設為 energy_db；之後 floor = min(energy_db, floor + 0.05)
valid = energy_db > floor + DOA_GATE_DB && confidence >= DOA_MIN_CONF
```

- [ ] **Step 1: 寫測試 `fw/tests/test_doa.c`**

  測試訊號產生器放在 `doa_synth.c`（Task 3 開機自測也用）：`void doa_synth(float *out, int n, float delay_samples, float amp, uint32_t seed);` = 40 個頻率在 200–6000 Hz、固定亂數相位（固定 seed LCG）的正弦和，於 `t = (i − delay)/fs` 解析求值（得到精確的分數延遲）。right = synth(d)、left = synth(0)。
  ```c
  test_doa_integer_delay:     d=+2.0 → CHECK_NEAR(f.tdoa_us, 2.0f/48000*1e6, 3.0f); CHECK(f.valid)
  test_doa_fractional_delay:  d=+1.5 → NEAR 31.25 ±5;  d=−2.0 → NEAR −41.67 ±5
  test_doa_zero_delay:        d=0    → fabsf(tdoa_us) < 3
  test_doa_silence_no_nan:    全 0 → !isnan(tdoa_us) && !isnan(confidence) && f.valid == 0
  test_doa_energy_gate:       20 框 amp=1e-4 後，amp=0.1 的框 valid==1；再一框 amp=1e-4 valid==0
  test_doa_incoherent_low_conf: L、R 為兩組不同 seed 的獨立雜訊 → confidence < DOA_MIN_CONF && valid==0
  test_doa_clipped_signal_sign: amp=1.0、d=+2，兩聲道都截到 ±0.3 → tdoa_us > 0 且 NEAR 41.67 ±10
  ```
  （每個 test 開頭呼叫 `doa_init()` 重置噪聲底。）

- [ ] **Step 2: 跑測試確認失敗**

  Run: `export PATH=/c/msys64/mingw64/bin:$PATH; cd fw && cmake -S tests -B build-host -G Ninja && cmake --build build-host`
  Expected: 連結失敗（`doa_process` undefined）。

- [ ] **Step 3: 實作 `doa.c`**（`arm_rfft_fast_f32`、靜態 buffer，不用 malloc）

- [ ] **Step 4: 測試通過**

  Run: `cmake --build build-host && ctest --test-dir build-host --output-on-failure`
  Expected: `test_doa` PASS。

- [ ] **Step 5: 韌體也能編過**（`doa.c` 加進 `fw/CMakeLists.txt`）：`cmake --build --preset Debug` 無 error。

- [ ] **Step 6: Commit** `"fw: GCC-PHAT DOA module with host tests"`

---

### Task 3: DFSDM 雙麥收音 + AudioTask + 開機自測 + 左右實測

**Files:**
- Create: `fw/App/Inc/audio_capture.h`、`fw/App/Src/audio_capture.c`、`fw/App/Inc/stats.h`、`fw/App/Src/stats.c`、`fw/tests/test_stats.c`
- Modify: `fw/App/Src/app.c`、`fw/CMakeLists.txt`（`target_compile_definitions(stm32cubemx INTERFACE HAL_DFSDM_MODULE_ENABLED)`）

**Interfaces:**
- Consumes: `doa_process`、`doa_frame_t`
- Produces:
  - `audio_capture.h`：`int audio_capture_start(void (*on_block)(const int32_t *ch_left, const int32_t *ch_right, uint32_t block_idx));`（callback 在 ISR 中呼叫；app 只在 callback 裡 notify AudioTask 並記下哪一半 buffer）、`uint32_t audio_capture_overruns(void);`
  - `stats.h`：
    ```c
    typedef struct { uint32_t n, min, max; uint64_t sum; } stage_stat_t;
    void stage_stat_reset(stage_stat_t *s);
    void stage_stat_add(stage_stat_t *s, uint32_t cycles);
    uint32_t stage_stat_avg(const stage_stat_t *s);
    ```
  - `app.c`：`doa_ring`（`DOA_RING_LEN 75`，即 1.5 s）與 `void doa_ring_copy_since(uint32_t t_from_ms, doa_frame_t *out, int max, int *n)`（在 `taskENTER_CRITICAL` 內複製）；`t_ms = block_idx * 20`。

硬體設定（我的建議，可依 UM2708 / RM0432 調整並在 commit 說明）：
- 兩顆麥克風共用 DATIN2 / CKOUT（先對照 UM2708 確認 L4S5 腳位，L475 為 PE7 / PE9）。Channel 2 上升緣、Channel 1 用「後一個 channel 的腳位」下降緣。
- CKOUT = SYSCLK/39 ≈ 3.077 MHz，Sinc3、FOSR 64 → fs ≈ 48 077 Hz，填入 `AUDIO_FS_HZ_ACTUAL`。
- FLT0 ← CH2、FLT1 ← CH1，regular continuous + fast mode，兩個 DMA circular，**FLT1 設 RSYNC 與 FLT0 同步啟動**（兩聲道樣本對齊，否則 TDOA 有固定偏差）。
- DMA buffer：每 filter `int32_t [2][960]`；24-bit 資料在高位，轉 float：`(float)(x >> 8) / 8388608.0f`，再減去慢速 DC 估計。

- [ ] **Step 1: 寫 `test_stats.c`**：加入 {5, 2, 9} → n=3、min=2、max=9、avg=5；reset 後 n=0。
- [ ] **Step 2: 確認失敗 → 實作 `stats.c` → 確認通過**（`ctest --test-dir build-host --output-on-failure`）。
- [ ] **Step 3: 實作 `audio_capture.c` 與 AudioTask**

  AudioTask（osPriorityRealtime，stack 4096 B）：等 notify → 轉 float → `doa_process` → push ring → 以 `perf_cycles` 量 `stage_doa`。若上一半 buffer 尚未處理完又來新的 notify，`dropped_blocks++`。
  開機自測：AudioTask 啟動前，用 `doa_synth()`（d=+1.5、−2.0）呼叫 `doa_process`，印 `#SELFTEST doa d=+1.50 est=+1.4x ok`；誤差 > 0.3 樣本則印 `FAIL`。
  MonitorTask 的 `#STAT` 加上 `drop=<n> doa_us=<avg>/<max> tdoa=<最近有效框 tdoa_us> conf=<conf>`。

- [ ] **Step 4: 上板驗證收音與自測**

  Expected：`#SELFTEST ... ok` ×2；安靜時 `drop=0`、有效框很少；拍手時出現有效框；`doa_us` 平均 < 2000（10% of 20 ms）。

- [ ] **Step 5: 左右校正實測**

  板子立在桌上，人在約 1 m 處分別從左、右、正前方說話各 20 次，記錄 `tdoa` 分佈到 `final/docs/measurements/doa-lr.md`。
  Expected：左右兩側的 tdoa 號誌相反、正前方接近 0。若「左」得到負值，交換 CH1/CH2 對應的 left/right（**不要**在 doa.c 加負號），並記錄。若正前方平均偏離 0 超過 5 µs，記錄偏移並在 `app_config.h` 加 `DOA_TDOA_OFFSET_US` 修正。

- [ ] **Step 6: Commit** `"fw: DFSDM stereo capture, AudioTask, DOA self-test, L/R calibration log"`

---

### Task 4: ÷3 降採樣 + MFCC（對齊 ML-KWS）+ 特徵矩陣

**Files:**
- Create: `fw/tools/gen_decim_coeffs.py`、`fw/App/Inc/decim_coeffs.h`（產生）、`fw/App/Inc/decim.h`、`fw/App/Src/decim.c`、`fw/App/Inc/mfcc.h`、`fw/App/Src/mfcc.c`、`fw/App/Inc/features.h`、`fw/App/Src/features.c`、`fw/tests/ref/mlkws_mfcc.h`、`fw/tests/ref/mlkws_mfcc.cpp`、`fw/tests/test_decim.c`、`fw/tests/test_mfcc.cpp`、`fw/tests/test_features.c`

**Interfaces:**
- Produces:
  ```c
  /* decim.h */   void decim_init(void);
                  void decim_process(const float *in48 /*960*/, float *out16 /*320*/);
  /* mfcc.h */    void mfcc_init(void);
                  void mfcc_compute(const int16_t *frame /*640*/, int8_t out[MFCC_NUM_COEFFS]);
  /* features.h */void features_init(void);
                  void features_push_hop(const float *hop16 /*320, ±1.0 滿刻度*/);
                  const int8_t *features_matrix(void);   /* 49x10 row-major，最舊一列在前 */
  ```
- 常數：`DECIM_FACTOR 3`、`DECIM_TAPS 48`（Hamming windowed-sinc，fc 6 kHz）、`KWS_HOP 320`、`KWS_WIN 640`、`MFCC_FFT_LEN 1024`、`MFCC_NUM_COEFFS 10`、`MFCC_NUM_FRAMES 49`、`MFCC_DEC_BITS 1`；`MFCC_NUM_MEL`、`MEL_LOW_FREQ`、`MEL_HIGH_FREQ` 照 ML-KWS `mfcc.h` 的值抄。
- `features_push_hop`：float → int16（×32767、飽和）放進 640 樣本滑動窗（新 hop 接在後 320），算一列 MFCC，整個矩陣上移一列後寫入最後一列（同 ML-KWS `extract_features` 的 memmove）。

- [ ] **Step 1: 取得參考實作**

  從 `https://github.com/ARM-software/ML-KWS-for-MCU` 下載 `Deployment/Source/MFCC/mfcc.h`、`mfcc.cpp` 到 `fw/tests/ref/`（改名 `mlkws_mfcc.*`，保留 Apache-2.0 header，移除 mbed 相依）。只作為 host 測試的 reference，不進韌體。

- [ ] **Step 2: `gen_decim_coeffs.py`**（純 Python）輸出 48 taps 的 `decim_coeffs.h`（`static const float decim_coeffs[DECIM_TAPS]`，DC 增益正規化為 1）。

- [ ] **Step 3: 寫測試**
  ```c
  test_decim_passband:  1 kHz 正弦 amp 0.5，連跑 4 塊後輸出 RMS / 輸入 RMS ∈ [0.95, 1.05]
  test_decim_stopband: 12 kHz 正弦，輸出/輸入 RMS < 0.01（≤ −40 dB）
  test_mfcc_matches_mlkws（C++）: 固定 seed 的語音狀訊號（多正弦 + 包絡 + 雜訊）切 5 個 640 樣本窗，
        對每窗 mfcc_compute 與 MFCC::mfcc_compute 的 10 個 int8 逐一比較 |diff| ≤ 1
  test_mfcc_silence: 全 0 → 輸出不是 NaN 轉出的垃圾值（與 reference 一致即可）
  test_features_shift: 推 50 個 hop（每個 hop 的振幅遞增），features_matrix() 第 48 列 == 最新一次 mfcc_compute 結果、第 47 列 == 前一次
  ```
- [ ] **Step 4: 確認失敗 → 實作 → 確認通過**（`ctest --test-dir build-host --output-on-failure`，tests/CMakeLists.txt 需 `enable_language(CXX)` 編 reference）
- [ ] **Step 5: 接到流程**：AudioTask 把 (L+R)/2 送 `decim_process`，產生的 320 樣本 hop 連同 `t_ms` 放進 `osMessageQueue`（`KWS_HOP_QUEUE_LEN 4`，item = `{float hop[320]; uint32_t t_ms;}`，滿了則 `dropped_hops++`、不阻塞）。KwdTask（AboveNormal，stack 4096 B）取出後 `features_push_hop`，量 `stage_mfcc`。上板 Expected：`#STAT` 中 `mfcc_us` 平均 < 2000、`drop=0`、`dropped_hops=0`。
- [ ] **Step 6: Commit** `"fw: 48k->16k decimator and ML-KWS-aligned MFCC feature pipeline"`

---

### Task 5: KWD stub + 事件融合

**Files:**
- Create: `fw/App/Inc/kwd.h`、`fw/App/Inc/kwd_stub.h`、`fw/App/Src/kwd_stub.c`、`fw/App/Inc/fusion.h`、`fw/App/Src/fusion.c`、`fw/tests/test_kwd_stub.c`、`fw/tests/test_fusion.c`

**Interfaces:**
- Consumes: `perf_cycles()`、`perf_us_to_cycles()`、`doa_frame_t`
- Produces:
  ```c
  /* kwd.h — 真模型與 stub 共用 */
  int kwd_init(uint8_t *arena, size_t arena_bytes);          /* arena_bytes==0 或 arena==NULL → -1 */
  int kwd_run(const int8_t *features, int n_frames, int n_coeffs, int8_t *scores, int n_classes);
  /* kwd_stub.h */
  void kwd_stub_set_cpu_us(uint32_t cpu_us);
  void kwd_stub_trigger(void);                                /* ISR-safe：只設旗標 */
  /* fusion.h */
  typedef enum { DIR_LEFT = 0, DIR_RIGHT = 1, DIR_UNCERTAIN = 2 } direction_t;
  typedef struct { uint8_t seq; direction_t dir; uint8_t confidence; uint8_t keyword_id; } kw_event_t;
  void fusion_init(void);
  direction_t fusion_vote(const doa_frame_t *frames, int n, uint8_t *confidence);
  int fusion_on_scores(const int8_t *scores, int n_classes, uint32_t t_ms,
                       const doa_frame_t *frames, int n_frames, kw_event_t *ev); /* 回 1 表示產生事件 */
  ```
- 常數（我的初值，可調）：`KWD_N_CLASSES 12`、`KWD_TARGET_CLASS 2`、`KWD_STUB_HIT_RUNS 3`、`KWD_FAKE_WEIGHTS_BYTES 40960`、`AVG_WINDOW_LEN 3`、`HIT_THRESHOLD_Q7 90`、`DOA_SIDE_THRESH_US 10.0f`、`FUSION_MIN_FRAMES 5`、`FUSION_AGREE_RATIO 0.67f`、`FUSION_WINDOW_MS 1000`、`COOLDOWN_MS 1500`。

stub 行為：`kwd_run` 以 `perf_cycles` busy-loop 到 `cpu_us`，迴圈內對 arena 做 MAC 並寫回（`arena[i] += features[i % in_len] * kwd_fake_weights[j]`，`j` 依序走過整個假權重陣列）；`kwd_fake_weights` 為 `const int8_t[KWD_FAKE_WEIGHTS_BYTES]`、`__attribute__((used))`。觸發後 `KWD_STUB_HIT_RUNS` 次輸出 target=120、其他=−100；平時 class 0（silence）=120、其他=−100。arena 指向 `.kwd_arena`（`__attribute__((section(".kwd_arena")))` 的 `KWD_ARENA_MAX` 陣列）。

fusion 規則：保留最近 `AVG_WINDOW_LEN` 次 scores 求平均；top class 為 `KWD_TARGET_CLASS` 且平均 ≥ `HIT_THRESHOLD_Q7`、且距上次事件 ≥ `COOLDOWN_MS` → 產生事件。投票：只用 valid 且 `t_ms > now − FUSION_WINDOW_MS` 的框；`tdoa > +DOA_SIDE_THRESH_US` 投左、`< −THRESH` 投右，權重 = `10^(energy_db/10)`；投票框數 < `FUSION_MIN_FRAMES` 或勝方權重比 < `FUSION_AGREE_RATIO` → UNCERTAIN；confidence = 勝方權重比 ×100。`seq` 每次事件 +1。

- [ ] **Step 1: 寫測試**
  ```c
  /* test_kwd_stub.c（perf_fake_step = 1000） */
  test_stub_init_rejects_empty:   kwd_init(NULL, 0) == -1
  test_stub_touches_only_arena:   arena 4096 B 全填 0xAA、宣告 arena_bytes=2048 → run 後 [0]、[1024]、[2047] 已變、[2048]、[4095] 仍為 0xAA
  test_stub_burns_cpu:            set_cpu_us(100) → run 前後 perf_cycles 差 ≥ perf_us_to_cycles(100)
  test_stub_trigger_hits:         未觸發 argmax != TARGET；trigger 後連續 3 次 argmax == TARGET 且分數 ≥ 120；第 4 次 argmax != TARGET
  /* test_fusion.c */
  test_fusion_left:                    10 個 valid 框 tdoa=+30 → DIR_LEFT, conf ≥ 90
  test_fusion_right:                   tdoa=−30 → DIR_RIGHT
  test_fusion_split_uncertain:         5 左 5 右同能量 → UNCERTAIN
  test_fusion_no_valid_frames_uncertain: 10 框全 valid=0 → UNCERTAIN，n=0 也 UNCERTAIN
  test_fusion_front_uncertain:         10 框 tdoa ∈ [−5, +5] → UNCERTAIN
  test_fusion_window_ignores_old:      t=0..400 ms 左、t=1200..2000 ms 右，now=2000 → RIGHT
  test_fusion_needs_average:           只 1 次高分接 2 次低分 → 不產生事件
  test_fusion_cooldown:                連 3 次高分 → 事件 seq=0；接著 1000 ms 內持續高分 → 無事件；t ≥ 上次 + 1500 再 3 次高分 → 事件 seq=1
  test_fusion_wrong_top_class:         高分落在非 target → 無事件
  ```
- [ ] **Step 2: 確認失敗 → 實作 → 確認通過**（ctest 全部 PASS）
- [ ] **Step 3: Commit** `"fw: KWD stub with real arena/CPU/flash consumption and event fusion"`

---

### Task 6: KwdTask 整合、UART 指令、完整監控與預算報告

**Files:**
- Create: `fw/App/Inc/uart_cmd.h`、`fw/App/Src/uart_cmd.c`、`fw/tests/test_uart_cmd.c`
- Modify: `fw/App/Src/app.c`

**Interfaces:**
- Consumes: Task 3–5 全部
- Produces:
  ```c
  typedef enum { CMD_NONE, CMD_ARENA, CMD_CPU, CMD_PERIOD, CMD_FAKE, CMD_REPORT, CMD_ERR } cmd_kind_t;
  typedef enum { FAKE_OFF, FAKE_BUTTON, FAKE_TIMER } fake_mode_t;
  typedef struct { cmd_kind_t kind; uint32_t value; fake_mode_t fake; } uart_cmd_t;
  int uart_cmd_parse(const char *line, uart_cmd_t *out);   /* 回 0 成功，-1 → kind=CMD_ERR */
  ```
  範圍：`arena` 1..`KWD_ARENA_MAX`；`cpu` 0..1000000；`period` 20..1000 且為 20 的倍數；`fake timer <s>` 1..60。

- [ ] **Step 1: 寫 `test_uart_cmd.c`**
  ```c
  test_cmd_ok:  "arena 98304"→ARENA/98304; "cpu 15000"→CPU; "period 40"→PERIOD; "fake button"; "fake timer 5"→FAKE_TIMER/5; "fake off"; "report"; "period 40\r\n" 同樣成功
  test_cmd_empty: "" → CMD_NONE
  test_cmd_rejects_out_of_range: "arena 999999999"、"arena 0"、"period 30"、"period 10"、"cpu 2000000"、"fake timer 0"、"bogus"、"arena abc" → 全部 CMD_ERR
  ```
- [ ] **Step 2: 確認失敗 → 實作 → 確認通過**
- [ ] **Step 3: 整合 KwdTask 與 MonitorTask**
  - KwdTask：每個 hop 做 MFCC；每 `period_ms/20` 個 hop 跑一次 `kwd_run`（量 `stage_kwd`）→ 複製 doa ring → `fusion_on_scores` → 有事件就丟到 BLE queue（Task 7 前先 `uart_printf("#EVENT seq=%u dir=%s conf=%u\r\n", ...)`）。若某次該推論時上一次還沒完成（hop queue 累積 ≥ 2 個待處理）→ `skipped_inferences++`。
  - fake 模式：button（PC13 EXTI → `kwd_stub_trigger`）/ timer（KwdTask 依 t_ms 每 N 秒觸發）/ off。
  - USART1 RX 中斷收行，交給 MonitorTask 解析並套用；成功印 `#OK <cmd>`、失敗印 `#ERR <原字串>`，設定不變。`arena` 指令會以新大小重新呼叫 `kwd_init`。
  - `#STAT`（每秒）：`t cpu% drop dropped_hops skip doa_us mfcc_us kwd_us heap_min` 與各 task stack HWM。CPU% 由 idle task 的 run-time counter 差值算出。
  - `report` 指令印出 `#BUDGET`：
    ```
    #BUDGET flash_used=<K> flash_free=<K> ram12_static=<K> ram12_free=<K> heap_min_free=<K>
            ram3_arena_max=384K arena_now=<K> period_ms=<P> kwd_cpu_us=<us> cpu=<%> drop=<n> skip=<n>
    ```
    flash/ram 由 linker 符號（`_etext`、`_sdata/_edata`、`_sbss/_ebss`、`_estack`、`_kwd_arena_*`）算出。
- [ ] **Step 4: 上板驗證**
  Expected：預設設定下 `drop=0 skip=0`、`kwd_us` 平均 ≈ 10000；`cpu 20000` 後 `kwd_us` ≈ 20000；`arena 98304` 後 `#BUDGET arena_now=96K`；`fake button` 後按藍色按鈕對著左側說話 → `#EVENT ... dir=L`；不說話按 → `dir=U`；1.5 s 內連按只觸發一次。錯誤指令（`period 30`）→ `#ERR`。
- [ ] **Step 5: Commit** `"fw: KwdTask integration, UART commands, stats and budget report"`

---

### Task 7: BLE（BlueNRG-MS，Event + Status）

**Files:**
- Create: `fw/App/BLE/`（移植）、`fw/App/Inc/ble_payload.h`、`fw/App/Src/ble_payload.c`、`fw/App/Inc/ble_app.h`、`fw/App/Src/ble_app.c`、`fw/tests/test_ble_payload.c`
- Modify: `fw/App/Src/app.c`、`fw/CMakeLists.txt`（`HAL_SPI_MODULE_ENABLED`）、spec 第 5.3 節（填入 UUID）

**Interfaces:**
- Consumes: `kw_event_t`
- Produces:
  ```c
  /* ble_payload.h */
  void ble_encode_event(const kw_event_t *ev, uint8_t out[4]);
  void ble_encode_status(uint16_t uptime_s, uint8_t state, uint8_t flags, uint8_t out[4]);
  /* ble_app.h */
  int  ble_app_init(void);
  void ble_app_process(void);                 /* BleTask 迴圈呼叫 */
  int  ble_app_is_connected(void);
  int  ble_app_send_event(const kw_event_t *ev);    /* 未連線回 -1，不阻塞 */
  int  ble_app_send_status(uint16_t uptime_s, uint8_t state);
  ```
  UUID：用 `python -c "import uuid;print(uuid.uuid4())"` 產生 1 個 service + 2 個 characteristic，寫進 `ble_app.h` 與 spec。

- [ ] **Step 1: 寫 `test_ble_payload.c`**：event {seq=7, RIGHT, 83, 2} → `{7,1,83,2}`；status uptime=0x1234、state=1、flags=0 → `{0x34,0x12,1,0}`。
- [ ] **Step 2: 確認失敗 → 實作 → 確認通過**
- [ ] **Step 3: 移植 BLE stack**：自 `~/STM32Cube/Repository/STM32Cube_FW_L4_V1.18.2/Projects/B-L475E-IOT01A/Applications/BLE/Common` 取 `ble_core`、`tl`、`hw`、`utilities` 與 P2P_LedButton 的 server 初始化流程；SPI3 / CS / IRQ / RESET 腳位先對照 UM2708 確認 L4S5 與 L475（PC10/11/12、CS PD13、IRQ PE6、RST PA8）一致，不一致則改 `hw` 定義並在 commit 說明。BleTask（Normal，stack 2048 B）負責 `ble_app_process`、從 event queue 取事件送出、每 2 s 送 Status（state：冷卻中=2，否則 1）。
- [ ] **Step 4: 上板驗證（手機 nRF Connect）**
  Expected：掃到 `NameAlert`；連線後 Status 每 2 s 更新、uptime 遞增；button 模式觸發 → Event notify 收到 4 bytes 且方向與 UART `#EVENT` 一致。
  **斷線送事件**：手機斷線後觸發 3 次 → UART 仍印 `#EVENT`、`#STAT` 的 `ble_drop` +3、`drop=0`（音訊不受影響）、重連後 Status 恢復。
  BLE 開啟後重跑 Task 6 Step 4 的預設設定檢查：`drop=0 skip=0`。
- [ ] **Step 5: Commit** `"fw: BLE NameAlert service with event and status characteristics"`

---

### Task 8: 靜態用量報告工具 + 資源預算 sweep

**Files:**
- Create: `fw/tools/map_report.py`、`fw/tools/test_map_report.py`、`fw/tools/fixtures/sample.map`（從實際 map 截一小段）、`final/docs/measurements/budget.md`

**Interfaces:**
- Produces: `python fw/tools/map_report.py build/Release/firmware.map` → 依 memory region（FLASH / RAM12 / RAM3）與 object 檔彙總 `.text/.rodata/.data/.bss`，分群列出：CMSIS-DSP（含 FFT twiddle 表）、BLE stack、FreeRTOS、HAL、App 各模組、`kwd_fake_weights`、`.kwd_arena`。

- [ ] **Step 1: 寫 `test_map_report.py`**（unittest，用 fixture）：fixture 中 `doa.o` 的 `.bss` 大小加總正確；`.kwd_arena` 歸在 RAM3；未知 object 歸 "other"。
- [ ] **Step 2: 確認失敗 → 實作 → 確認通過**（`python -m unittest fw/tools/test_map_report.py`）
- [ ] **Step 3: 用 Release 建置量測**：`cmake --preset Release && cmake --build --preset Release`，跑 `map_report.py`，結果與板上 `#BUDGET` 的 flash/ram 數字比對（差異 < 1 KB）。
- [ ] **Step 4: CPU sweep（BLE 連線中、`#STAT` 開啟）**
  對 `period` ∈ {20, 40, 100}：從 `cpu 0` 起以 2 ms 為步進（20 ms 週期以 1 ms）往上加，每檔跑 30 s，第一次出現 `drop>0` 或 `skip>0` 時記錄，前一檔即該週期的每次推論可用時間上限。
- [ ] **Step 5: 寫 `budget.md`**：表格列出 map_report 結果、各階段 cycle、三個週期的 CPU 上限，以及給隊友的總結一行：「模型 RAM ≤ X KB（RAM3 384 KB + RAM12 剩餘 Y KB）、Flash ≤ Z KB、推論 ≤ W ms @ P ms」。
- [ ] **Step 6: Commit** `"tools: map report; docs: measured KWD resource budget"`

---

### Task 9: DOA survey 文件

**Files:**
- Create: `final/docs/doa-survey.md`

- [ ] **Step 1: 查證引用數字**：ARM "Hello Edge: Keyword Spotting on Microcontrollers"（2017）中 DS-CNN S/M/L 的記憶體、ops 與準確率；ML-KWS `mfcc.h` 常數。查不到的標「未查證」。
- [ ] **Step 2: 撰寫**（依 spec 5.7）：兩麥 21 mm 下 ILD、時域互相關、GCC-PHAT、提高取樣率 / 內插、SRP-PHAT / MUSIC、學習式 DOA 的比較表（原理、對 21 mm 的適用性、RAM / Flash / CPU 估算）；前後混淆與混響；本專案實測（引用 `measurements/doa-lr.md`、`measurements/budget.md`）；KWS 整合 checklist（照 spec 5.8，補上「CubeL4 V1.18.2 內附 legacy CMSIS-NN，含 `arm_convolve_HWC_q7_*`、`arm_depthwise_separable_conv_HWC_q7_nonsquare`，不需另外鎖版本」）。
- [ ] **Step 3: 自我檢查**：每個數字都有來源（實測檔案或文獻）；給隊友的預算與 `budget.md` 一致。
- [ ] **Step 4: Commit** `"docs: DOA survey with measured resource numbers and KWS integration checklist"`
