# Dual-board 360° DOA — design

Date: 2026-11-27. Status: draft for approval.

## Intent

One B-L4S5I-IOT01A has two mics, so it can only say "left or right, front/back
mirrored". With a second board lying flat next to it, rotated 90°, the two mic
pairs measure two perpendicular components of the sound direction. Together they
give a full 360° bearing on the table plane, with no front/back mirror.

The phone should show this the way Google Maps shows heading: **one sector at
the bearing, its width being the uncertainty**. No elevation is shown.

## Goals

- Board B streams its per-frame DOA to board A over UART4; board A fuses both
  into a 360° bearing cone when the keyword fires and sends it over BLE.
- The phone web app draws the single 360° sector and a text like "右前方 40°（範圍 25°～55°）".
- If board B is absent or its link drops, board A behaves exactly like today
  (single-board mirrored cone). The demo never breaks because of a loose wire.

## Non-goals

- Elevation / uz (it cancels out of the bearing; the phone does not show it).
- Cross-board TDOA or sample-level sync between the boards. The PB1 sync line is
  not used.
- Tilt compensation. Both boards are assumed flat; `tilt` is used only to check that.
- Automatic yaw alignment. The 90° between boards is set by hand (set square / table edge).

## Anti-goals

- Two devices advertising "NameAlert" (the phone would connect to the wrong one).
  Board B must not start BLE.
- Board A's keyword detection getting slower or dropping audio because of the link.

## Geometry and conventions

Existing single-board convention (unchanged): `tdoa_us > 0` = source on the LEFT;
`s = clamp(tdoa / DOA_TDOA_ENDFIRE_US, ±1)` is the sine of the angle from broadside.

- Board A lies with its mic axis left–right. Its broadside defines **front**.
  Right component: `r = -s_A`.
- Board B lies rotated 90°, so its mic axis runs front–back.
  Front component: `f = B_FRONT_SIGN * s_B`, where `B_FRONT_SIGN` (±1, config)
  depends on which way B was turned and is set once by calibration.
- Bearing `θ = atan2(r, f)`, degrees, clockwise from front: 0 = front, +90 = right,
  ±180 = back, -90 = left. Elevation scales `r` and `f` equally, so it cancels.

Layout sketch (top view):

```
            front (θ = 0)
                 ^
   [ A: mic o---o ]      [ B: mic o ]
                                  |
                                mic o
```

## Approaches considered

1. **B streams every DOA frame; A pairs frames and builds the cone (chosen).**
   Per-frame pairing gives a real per-frame bearing, so the cone uses the same
   weighted-percentile method as today. Traffic ~50 frames/s × 16 B ≈ 800 B/s.
   B does no keyword detection, so it has CPU to spare.
2. **A asks B for its cone on a hit.** Least traffic, but two cones can only be
   combined as whole intervals (no per-frame pairing), which overstates the error;
   B still keeps a DOA history and a request/response protocol is added. Rejected.
3. **Stream raw audio and do cross-board TDOA.** Needs µs sync and ~1.5 Mbit/s.
   Rejected (see non-goals).

## Design

### Board role

Build-time: CMake option `BOARD_ROLE` = `A` (default) or `B`, passed as a
compile definition. Board B's role:

- runs audio capture + DOA as today;
- does **not** run KWD or BLE (no tasks created);
- sends every DOA frame (valid or not) on UART4;
- keeps the USART1 monitor (`#STAT`, `#MEM`, `tilt`, commands) for debugging.

Board A runs everything as today plus the UART4 receiver.

Per-role calibration constants in `app_config.h` (`DOA_TDOA_OFFSET_US` per role;
B's value measured with the doa-lr.md procedure). `B_FRONT_SIGN` lives on board A.

### UART4 link (`App/Src/link.c`, pure codec + thin HAL glue)

- 115200 8N1, PA0/PA1 (ARD_D1/D0), already configured as AF8. Add the UART4
  handle and IRQ. Wiring: GND–GND, TX↔RX crossed.
- B→A only. Frame (16 B):

  | bytes | field |
  |---|---|
  | 0–1 | sync 0xA5 0x5A |
  | 2 | seq u8 |
  | 3 | flags (bit0 valid) |
  | 4–7 | tdoa_us float LE |
  | 8–9 | confidence ×100 u16 LE |
  | 10–11 | energy_db ×100 int16 LE |
  | 12–14 | B's t_ms low 24 bits (diagnostics only) |
  | 15 | CRC-8 over bytes 2–14 |

- B transmits with `HAL_UART_Transmit_IT` from the audio path (non-blocking; if the
  previous frame is still sending, the new one is dropped and counted).
- A receives byte-by-byte by interrupt into a parser state machine (resync on sync
  bytes, drop on CRC error, counters for ok/crc/seq-gap).

### Time pairing on A

The boards' clocks are independent. A stamps each received B frame with A's
current audio time (the `t_ms` of A's latest DOA block). Processing + UART latency
is a few ms, well under one 20 ms block, so a B frame is paired with the A frame of
the nearest stamp, if within ±`LINK_PAIR_TOL_MS` (20 ms). B frames go into a second
ring (`DOA_RING_LEN`, same as A's).

Link is "up" if a good B frame arrived in the last `LINK_TIMEOUT_MS` (500 ms).

### Fusion (`fusion.c`)

On a keyword hit (unchanged trigger, window, cooldown):

1. If the link is up, pair A and B frames inside the window; keep pairs where both
   are valid. Each pair gives `θ` (above) and weight `sqrt(w_A · w_B)` (energy weights
   as today). Pairs with `hypot(r, f) < FUSION_MIN_HORIZ` (0.15, my call) are
   dropped: the source is nearly overhead and θ is noise.
2. If at least `FUSION_MIN_FRAMES` pairs: compute the weighted circular mean,
   unwrap each θ to within ±180° of it, then take weighted 10/50/90 percentiles as
   left edge / centre / right edge. Cone wider than `FUSION_CONE_MAX_DEG` → unknown.
   Event mode = 360.
3. Otherwise: today's single-board cone, event mode = mirrored.

`dir` (L/R/U) stays for compatibility: in 360 mode L if centre ∈ [-170, -10],
R if ∈ [10, 170], else U.

### BLE event payload

The event characteristic becomes 11 bytes (always sent at this length):

| byte | field |
|---|---|
| 0–3 | seq, dir, confidence, keyword_id (unchanged) |
| 4 | mode: 0 = mirrored (single board), 1 = 360 |
| 5–6 | centre int16 LE degrees |
| 7–8 | left edge int16 LE |
| 9–10 | right edge int16 LE |

Mirrored mode: angles -90..+90 as today. 360 mode: -180..+180, left edge may be
numerically greater than right edge when the cone straddles 180°. Unknown = all
three 0x8000.

Status characteristic: `fw_flags` bit0 = board B linked.

### Phone web app

- `payload.js` parses 4, 7 (old firmware) and 11 B events.
- Mirrored mode draws as today. 360 mode draws one sector from left edge to right
  edge clockwise, plus the centre ray; text names the bearing ("右前方 40°" etc.).
- Status shows "雙板" / "單板" from `fw_flags`.
- Simulation buttons gain a few 360 samples.

### Diagnostics

- Board A `#STAT` adds `link=up|down rx_ok= crc= gap= pairs=`.
- Board B `#STAT` adds `tx_ok= tx_drop=`.
- `#EVT` UART line on A prints mode and the three angles.

## Calibration procedure (one-off, documented in docs/measurements)

1. Both boards flat, `tilt` < 5° each; align B at 90° to A with a set square.
2. Measure B's `DOA_TDOA_OFFSET_US` (talk from B's broadside, as doa-lr.md).
3. Talk from A's front: if the bearing reads near 180°, flip `B_FRONT_SIGN`.
4. Talk from front / right / back / left, record bearing and cone width.

## Testing

Host tests (existing `tests/` CMake): link codec (round trip, CRC error, resync
after garbage, seq gap), pairing (tolerance, link timeout), 360 fusion (known
geometry, wrap at ±180, fallback to mirrored with too few pairs), payload encoding.
Web: `payload.test.mjs` for 11 B parsing and sector math. On hardware: the
calibration procedure above.

## Calls made by Claude (not discussed)

- Role chosen at build time (`-DBOARD_ROLE=B`), not at run time; two Release builds.
- Board B runs no BLE and no KWD.
- UART4 at 115200 for robustness on jumper wires (needs ~8 kbit/s).
- Pairing by A's receive time instead of the PB1 sync line.
- BLE event is always 11 B from the new firmware; the app keeps parsing 7 B.
- Overhead pairs dropped below `FUSION_MIN_HORIZ` = 0.15.

## Left to the builder

- Exact task stack sizes and where the UART4 RX parser runs (ISR vs monitor task).
- Whether B transmits from the audio task or a small link task.
- Text wording on the phone.
