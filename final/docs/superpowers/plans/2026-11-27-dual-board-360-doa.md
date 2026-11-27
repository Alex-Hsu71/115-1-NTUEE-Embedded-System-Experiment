# Dual-board 360° DOA Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Board B streams its DOA frames to board A over UART4; board A fuses both into a 360° bearing cone on a keyword hit and the phone draws it as one sector.

**Architecture:** Pure modules (link codec, frame pairing, 360 cone, BLE payload) are host-tested; `app.c` gains a build-time role (`BOARD_ROLE` A/B), UART4 TX on B and an RX ISR + second DOA ring on A. Fusion falls back to today's mirrored single-board cone when the link is down or too few frames pair. The web app parses an 11-byte event and draws a 360° sector.

**Tech Stack:** C11, STM32 HAL (UART4, IRQ), FreeRTOS/CMSIS-OS2, CMake + Ninja, host tests with MinGW gcc, web app ES modules + `node --test`.

**Spec:** `final/docs/superpowers/specs/2026-11-27-dual-board-360-doa-design.md`

## Global Constraints

- Paths below are relative to `final/` unless they start with `final/`.
- Bearing θ in degrees, clockwise from front: 0 front, +90 right, ±180 back, −90 left. `r = -s_A`, `f = B_FRONT_SIGN * s_B`, `θ = atan2(r, f)`, `s = clamp(tdoa_us / DOA_TDOA_ENDFIRE_US, ±1)`.
- New config in `firmware/App/Inc/app_config.h`: `LINK_BAUD 115200u`, `LINK_PAIR_TOL_MS 20u`, `LINK_TIMEOUT_MS 500u`, `FUSION_MIN_HORIZ 0.15f`, `B_FRONT_SIGN (+1)`; `DOA_TDOA_OFFSET_US` is `2.5f` for role A and `0.0f` (placeholder until Task 7) for role B.
- UART4 frame is exactly 16 bytes, layout and CRC as in the spec table (CRC-8 poly 0x07, init 0x00, over bytes 2–14).
- BLE event is always 11 bytes from the new firmware: seq, dir, conf, kw, mode (0 mirrored, 1 = 360), centre/left/right as int16 LE. Unknown angles = 0x8000 (all three). Status `fw_flags` bit0 = B linked.
- Board B never starts BLE or KWD. Board A's audio task must never block on UART4.
- Host tests: `export PATH=/c/msys64/mingw64/bin:$PATH; cmake -S tests -B build-host -G Ninja && cmake --build build-host && ctest --test-dir build-host --output-on-failure` (run in `firmware/`). Firmware: `export PATH=/c/msys64/ucrt64/bin:$PATH; cmake --preset Release && cmake --build --preset Release`. Web: `node --test` in `app/web/`.

## Review Focus

1. B unplugged or powered off mid-session → within 500 ms A reports `link=down` and events go back to mirrored mode (Task 2 `link_is_up` tests, Task 5 hardware step).
2. A starts listening in the middle of a B frame, or noise on the wire → parser resyncs on the next good frame, nothing bogus is accepted (Task 1 resync/CRC tests).
3. Talker directly behind (cone straddles ±180°) → centre reported near 180°, edges on both sides, not a 360°-wide cone around 0 (Task 3 wrap test).
4. B's seq wraps 255 → 0 → not counted as a gap (Task 1 seq-wrap test).
5. Phone connects to an old-firmware board sending 7-byte events → still shows the mirrored cone (Task 6 regression test).

---

### Task 1: UART4 link codec

**Files:**
- Create: `firmware/App/Inc/link.h`, `firmware/App/Src/link.c`
- Create: `firmware/tests/test_link.c`
- Modify: `firmware/tests/CMakeLists.txt` (add `link.c` to `app_host`, `add_host_test(test_link)`), `firmware/CMakeLists.txt` (add `App/Src/link.c`)

**Interfaces:**
- Produces:
  - `#define LINK_FRAME_LEN 16u`
  - `typedef struct { uint8_t seq; uint8_t valid; float tdoa_us; float confidence; float energy_db; uint32_t b_t_ms; } link_rx_t;` (`b_t_ms` = low 24 bits of B's t_ms)
  - `typedef struct { uint8_t state, pos, buf[LINK_FRAME_LEN]; int have_seq; uint8_t last_seq; uint32_t ok, crc_err, seq_gap; } link_parser_t;`
  - `uint8_t link_crc8(const uint8_t *p, int n);`
  - `void link_encode(const doa_frame_t *f, uint8_t seq, uint8_t out[LINK_FRAME_LEN]);`
  - `void link_parser_init(link_parser_t *p);`
  - `int link_parser_feed(link_parser_t *p, uint8_t byte, link_rx_t *out);` — returns 1 when `out` holds a good frame.
  - `int link_is_up(uint32_t now_ms, uint32_t last_rx_ms, int ever_rx);` — 1 if `ever_rx && now_ms - last_rx_ms < LINK_TIMEOUT_MS` (unsigned wrap-safe).

- [ ] **Step 1: Write the failing tests** in `test_link.c` (style of `test_ble_payload.c`, `TEST_BEGIN`/`CHECK`/`CHECK_NEAR`):
  - `roundtrip`: frame `{t_ms=123460, tdoa_us=-17.25f, confidence=11.37f, energy_db=-42.5f, valid=1}`, seq 9 → feed all 16 bytes → returns 1 only on the 16th byte; `seq==9`, `valid==1`, `tdoa_us` exact, `confidence` within 0.01, `energy_db` within 0.01, `b_t_ms == (123460 & 0xFFFFFF)`; `out[0]==0xA5 && out[1]==0x5A`.
  - `crc_error`: flip a bit in byte 6 → feed returns 0 for all 16 bytes, `crc_err==1`, `ok==0`; then a good frame → returns 1.
  - `resync_after_garbage`: feed `0x00 0xA5 0x11 0xA5` then a good frame → exactly one frame returned, and it is the good one.
  - `start_mid_frame`: feed bytes 7..15 of a frame then a full good frame → exactly one frame returned.
  - `seq_gap_and_wrap`: seqs 254, 255, 0, 1 → `seq_gap==0`; then 5 → `seq_gap==1` (counts gap events, not missing frames).
  - `link_is_up`: `(1000, 600, 1)` → 1; `(1100, 600, 1)` → 0; `(1000, 0, 0)` → 0; wrap `(100, 0xFFFFFF00u, 1)` → 1.
  - `clamp_ranges`: energy_db −400 and confidence 900 encode without overflow (saturate to int16/u16 limits).

- [ ] **Step 2: Run host tests, verify `test_link` fails to build** (missing `link.h`).

- [ ] **Step 3: Implement `link.c`.** Little-endian packing done byte by byte (no struct casts). Confidence ×100 → u16, energy ×100 → int16, both saturating. Parser: states WAIT_A5, WAIT_5A (another 0xA5 stays in WAIT_5A), BODY (collect 14 bytes) → check CRC; on CRC failure count and return to WAIT_A5 without rescanning the buffer.

- [ ] **Step 4: Run host tests, all pass.**

- [ ] **Step 5: Commit** `fw: UART4 link frame codec (16 B, CRC-8) with resyncing parser`.

---

### Task 2: Frame pairing

**Files:**
- Modify: `firmware/App/Inc/fusion.h`, `firmware/App/Src/fusion.c`, `firmware/tests/test_fusion.c`

**Interfaces:**
- Consumes: `doa_frame_t` (B frames have `t_ms` = A's audio time when received).
- Produces:
  - `typedef struct { float s_a, s_b, w; } doa_pair_t;`
  - `int fusion_pair(const doa_frame_t *a, int na, const doa_frame_t *b, int nb, uint32_t tol_ms, doa_pair_t *out, int max);` — for each valid A frame, the valid B frame with the nearest `t_ms`; paired if `|Δt| <= tol_ms`; each B frame used at most once. `s` = clamped sine as in Global Constraints; `w = sqrtf(10^(eA/10) * 10^(eB/10))`. Returns the pair count.

- [ ] **Step 1: Write the failing tests** in `test_fusion.c`:
  - `pair_nearest`: A at t=0,20,40; B at t=3,25,58 (all valid), tol 20 → 3 pairs in A order; with B at t=61 instead of 58 → 2 pairs.
  - `pair_skips_invalid`: B frame nearest to A t=20 invalid → A t=20 unpaired (does not grab a farther valid B frame beyond tol).
  - `pair_b_used_once`: A at t=0 and t=10, single B at t=5 → 1 pair.
  - `pair_values`: A tdoa = +39 µs (s_a = 1), B tdoa = −19.5 µs (s_b = −0.5), both energy −20 dB → `s_a==1`, `s_b≈-0.5`, `w≈0.01`.

- [ ] **Step 2: Run, verify failure** (undefined `fusion_pair`).
- [ ] **Step 3: Implement `fusion_pair`** in `fusion.c` (O(na·nb), n ≤ 75 each; fine).
- [ ] **Step 4: Run host tests, all pass.**
- [ ] **Step 5: Commit** `fw: pair board A and B DOA frames by time`.

---

### Task 3: 360° cone and event mode

**Files:**
- Modify: `firmware/App/Inc/fusion.h`, `firmware/App/Src/fusion.c`, `firmware/App/Inc/app_config.h` (new constants from Global Constraints), `firmware/tests/test_fusion.c`

**Interfaces:**
- Consumes: `doa_pair_t`, `fusion_pair` (Task 2).
- Produces:
  - `kw_event_t` angles become `int16_t angle_deg, angle_left_deg, angle_right_deg;` and a new last field `uint8_t mode;` (`EVENT_MODE_MIRRORED 0`, `EVENT_MODE_360 1`). Field order: seq, dir, confidence, keyword_id, angle_deg, angle_left_deg, angle_right_deg, mode — existing positional initialisers keep working.
  - `#define FUSION_ANGLE_UNKNOWN INT16_MIN` (was `INT8_MIN`); `doa_cone_t` fields become `int16_t`.
  - `int fusion_cone360(const doa_pair_t *pairs, int n, int b_front_sign, doa_cone_t *cone);` — returns 0 (all UNKNOWN) when fewer than `FUSION_MIN_FRAMES` usable pairs or width > `FUSION_CONE_MAX_DEG`. `left_deg` is the counter-clockwise edge, `right_deg` the clockwise edge; all in [−180, 180]; `left_deg > right_deg` when the cone straddles ±180.
  - `fusion_on_scores(const int8_t *scores, int n_classes, uint32_t t_ms, const doa_frame_t *frames, int n_frames, const doa_frame_t *b_frames, int n_b, int link_up, kw_event_t *ev);` — B frames are windowed like A's; if `link_up` and `fusion_cone360` succeeds → mode 360, `dir` L if centre ∈ [−170, −10], R if ∈ [10, 170], else U; otherwise today's mirrored path with mode 0. `confidence` stays the A-board side vote in both modes.

- [ ] **Step 1: Write the failing tests** (update existing `fusion_on_scores` calls to pass `NULL, 0, 0`; existing expectations unchanged):
  - `cone360_cardinal`: 10 equal-weight pairs, sign +1: (s_a=0, s_b=1) → centre 0; (s_a=−1, s_b=0) → +90; (0, −1) → ±180 (accept 180 or −180); (1, 0) → −90. Each within 1°.
  - `cone360_sign`: (0, 1) with sign −1 → centre ±180.
  - `cone360_wrap_behind`: 4 pairs at θ = 170°, 2 at 180°, 4 at −170° → centre within 1° of ±180, `left_deg` ≈ 170, `right_deg` ≈ −170 (within 1°).
  - `cone360_spread`: pairs at θ = 20..60 step 5 (9 pairs) equal weights → centre 40, left 20, right 60 (each ±1; same percentile loop as `fusion_cone`).
  - `cone360_overhead_dropped`: 10 pairs with |(r,f)| = 0.1 plus 4 good ones → returns 0 (only 4 usable < 5).
  - `cone360_too_wide`: pairs spread uniformly over 0..300° → returns 0.
  - `event_360_mode`: link_up=1, 10 A frames (tdoa −39 µs → right) and 10 matching B frames (tdoa 0) in window, hit scores → `mode==1`, centre ≈ +90, `dir==DIR_RIGHT`.
  - `event_fallback_link_down`: same frames, link_up=0 → `mode==0`, cone as the mirrored path (+90 → angle +90 broadside convention).
  - `event_fallback_few_pairs`: link_up=1, only 3 B frames → `mode==0`.

- [ ] **Step 2: Run, verify failures.**

- [ ] **Step 3: Implement.** In `fusion_cone360`, per pair: `r = -s_a`, `f = sign*s_b`; drop if `hypotf(r,f) < FUSION_MIN_HORIZ`; `θ = atan2f(r,f)` in degrees. Algorithm for the circular percentiles:

  ```
  mean = atan2(Σ w·sinθ, Σ w·cosθ)
  d_i  = wrap180(θ_i − mean)              // each in (−180, 180]
  sort d by value with weights; take weighted 10/50/90 percentiles (same loop as fusion_cone)
  if d90 − d10 > FUSION_CONE_MAX_DEG → 0
  left = wrap180(mean + d10), centre = wrap180(mean + d50), right = wrap180(mean + d90)
  ```
  In `fusion_on_scores`, copy B frames inside the same `(t_ms − FUSION_WINDOW_MS, t_ms]` window, call `fusion_pair(..., LINK_PAIR_TOL_MS, ...)` then `fusion_cone360(..., B_FRONT_SIGN, ...)`. Fix `app.c` call site to pass `NULL, 0, 0` for now and the `#EVENT` printf for int16 so the firmware still builds.

- [ ] **Step 4: Run host tests and the Release firmware build, both pass.**
- [ ] **Step 5: Commit** `fw: 360° bearing cone from paired A/B frames, mirrored fallback`.

---

### Task 4: 11-byte BLE event and status flag

**Files:**
- Modify: `firmware/App/Inc/ble_payload.h`, `firmware/App/Src/ble_payload.c`, `firmware/App/Src/ble_app.c` (characteristic length follows `BLE_EVENT_LEN`; `ble_app_send_status` gains a `uint8_t flags` parameter), `firmware/App/Inc/ble_app.h`, `firmware/tests/test_ble_payload.c`

**Interfaces:**
- Consumes: `kw_event_t` (Task 3).
- Produces: `#define BLE_EVENT_LEN 11u`, `#define BLE_FLAG_B_LINKED 0x01u`, `int ble_app_send_status(uint16_t uptime_s, uint8_t state, uint8_t flags);`. Header comment updated to the new layout.

- [ ] **Step 1: Update tests:** `encode_event_cone` now checks `BLE_EVENT_LEN == 11`, byte4 = mode, bytes 5–10 int16 LE: event `{3, DIR_LEFT, 90, 2, -30, -45, -12, 0}` → `b[5..6] == 0xE2 0xFF`, `b[7..8] == 0xD3 0xFF`, `b[9..10] == 0xF4 0xFF`; 360 event `{4, DIR_UNCERTAIN, 70, 2, 178, 165, -170, 1}` → `b[4]==1`, centre bytes `0xB2 0x00`, right edge `0x56 0xFF`; unknown → bytes 5–10 = `00 80` ×3.
- [ ] **Step 2: Run, verify failure.**
- [ ] **Step 3: Implement encoding;** in `ble_app.c` the event characteristic is created with `BLE_EVENT_LEN`; `app.c` passes `0` for flags until Task 5.
- [ ] **Step 4: Host tests + Release build pass.**
- [ ] **Step 5: Commit** `fw: 11-byte BLE event with mode and int16 angles; status flag for board B`.

---

### Task 5: Board roles, UART4 driver, A/B wiring in app.c

**Files:**
- Modify: `firmware/CMakeLists.txt` (`set(BOARD_ROLE "A" CACHE STRING "A = BLE + fusion, B = DOA streamer")`, `target_compile_definitions(... BOARD_ROLE_B=$<STREQUAL:${BOARD_ROLE},B>)`), `firmware/CMakePresets.json` (add configure+build preset `Release-B` inheriting Release with `BOARD_ROLE=B`, binaryDir `build/Release-B`), `firmware/App/Inc/app_config.h` (role-dependent `DOA_TDOA_OFFSET_US`), `firmware/Core/Src/main.c` (UART4 handle + `MX_UART4_Init` at `LINK_BAUD` inside a `USER CODE` block; NVIC UART4 priority equal to USART1's), `firmware/App/Src/app.c`

**Interfaces:**
- Consumes: Task 1 codec, Task 3 `fusion_on_scores`, Task 4 `ble_app_send_status(…, flags)`.
- Produces: `UART4_IRQHandler`; on A: a B DOA ring (`DOA_RING_LEN`, same push/copy helpers generalised to take the ring), `link_last_rx_ms`, `link_ever_rx`.

- [ ] **Step 1: Role B in `app.c`** (`#if BOARD_ROLE_B`): `app_start` does not create `KwdTask`/`BleTask`; `AudioTask` skips decimation/hop queue and after `doa_process` encodes the frame (seq++) and calls `HAL_UART_Transmit_IT(&huart4, …)` from a static buffer; if `huart4.gState != HAL_UART_STATE_READY`, count `tx_drop` instead. `#BOOT` line prints `role=B`. `#STAT` appends `tx_ok= tx_drop=`.
- [ ] **Step 2: Role A in `app.c`:** UART4 RX by `HAL_UART_Receive_IT` one byte (re-armed in `HAL_UART_RxCpltCallback`/`ErrorCallback` beside the USART1 branch); each byte goes to `link_parser_feed`; a good frame becomes a `doa_frame_t` with `t_ms = pending_block * AUDIO_BLOCK_MS` and is pushed into the B ring; set `link_last_rx_ms` (A audio ms) and `link_ever_rx`. `KwdTask` copies the B ring and passes `link_is_up(now_audio_ms, link_last_rx_ms, link_ever_rx)` to `fusion_on_scores`. `BleTask` passes `BLE_FLAG_B_LINKED` when up. `#STAT` appends `link=up|down rx_ok= crc= gap=`; `#EVENT` prints `mode=360|mir`.
- [ ] **Step 3: Build both roles:** `cmake --preset Release && cmake --build --preset Release` and `cmake --preset Release-B && cmake --build --preset Release-B` — both succeed, no new warnings. Host tests still pass.
- [ ] **Step 4: Hardware smoke test** (ask the user to wire GND–GND, A PA0(D1)↔B PA1(D0), A PA1(D0)↔B PA0(D1)). Flash A (COM5, ST-LINK 066AFF555277524867181731) with `build/Release`, B (COM10, ST-LINK 0669FF485157808667042013) with `build/Release-B` via the openocd command in the memory note. Read both serials (DtrEnable/RtsEnable on). Expected: B `#STAT` `tx_ok` rising ~50/s, `tx_drop=0`, no `#BLE` line; A `link=up`, `rx_ok` rising ~50/s, `crc=0`. Unplug B's USB → A shows `link=down` within ~1 s; plug back → `up`.
- [ ] **Step 5: Commit** `fw: BOARD_ROLE A/B; B streams DOA over UART4, A fuses 360°`.

---

### Task 6: Web app 360° sector

**Files:**
- Modify: `app/web/payload.js`, `app/web/payload.test.mjs`, `app/web/index.html`, `app/web/README.md` (payload table)

**Interfaces:**
- Consumes: 11-byte layout (Task 4).
- Produces: `parseEvent` returns `cone: { mode: 'mirrored'|'360', center, left, right } | null` for 7 and 11 B (7 B → mode `'mirrored'`); `parseStatus` adds `bLinked: boolean`; `sector360({center,left,right})` → `{ from: left, to: right (≥ from, +360 if wrapped), center }`; `bearingText({center,left,right})` → e.g. `右前方 40°（範圍 25°～55°）`.

- [ ] **Step 1: Write failing tests:**
  - 7-byte regression: existing cone tests unchanged and `cone.mode === 'mirrored'`.
  - 11-byte mirrored `dv(3,0,90,2, 0, 0xE2,0xFF, 0xD3,0xFF, 0xF4,0xFF)` → `{mode:'mirrored', center:-30, left:-45, right:-12}`.
  - 11-byte 360 `dv(4,2,70,2, 1, 0xB2,0x00, 0xA5,0x00, 0x56,0xFF)` → `{mode:'360', center:178, left:165, right:-170}`; `sector360` → `{from:165, to:190, center:178}`.
  - unknown 11-byte (all `00 80`) → `cone === null`; 360 angle 200 → throws; length 9 → throws.
  - `bearingText`: centre 0 → starts `正前方`; 40 → `右前方 40°`; 90 → `右方 90°`; 135 → `右後方 135°`; 180/−180 → `正後方`; −40 → `左前方 40°` (sector names: |c| ≤ 15 正前, 15–75 右前/左前, 75–105 右/左, 105–165 右後/左後, ≥ 165 正後); range shows `left`～`right` as bearings.
  - `parseStatus(dv(0,0,1,1)).bLinked === true`.
- [ ] **Step 2: Run `node --test`, verify failures.**
- [ ] **Step 3: Implement** `payload.js`; in `index.html`: 360 mode draws `frontFan` from `sector360`, hides `backFan`/`backRay`, text from `bearingText`; status line appends ` · 雙板` / ` · 單板`; `SIM_CONES` gains two 360 samples (built as 11-byte events).
- [ ] **Step 4: `node --test` passes;** open `index.html` locally and click each simulate button: mirrored samples look as before, 360 samples show one sector.
- [ ] **Step 5: Commit** `app: draw 360° sector for dual-board events`.

---

### Task 7: Calibration on hardware

**Files:**
- Create: `docs/measurements/doa-360.md`
- Modify: `firmware/App/Inc/app_config.h` (B's `DOA_TDOA_OFFSET_US`, `B_FRONT_SIGN`)

- [ ] **Step 1:** Both boards flat; `tilt` on each reads `off_vertical` < 5°. User aligns B at 90° to A with a set square and marks A's front side.
- [ ] **Step 2:** Measure B's offset with the doa-lr.md procedure (talk from B's broadside, `DOA_TRACE_VALID=1` build of role B, mean tdoa). Set it, rebuild Release-B, reflash B.
- [ ] **Step 3:** User says the name from A's front; if `#EVENT` centre is near ±180, flip `B_FRONT_SIGN`, rebuild A, reflash.
- [ ] **Step 4:** Name from front / right / back / left (≥ 3 times each, ~1 m); record centre and width in `doa-360.md` with the setup.
- [ ] **Step 5: Commit** `fw+docs: calibrate board B offset and front sign; 360° measurements`.
