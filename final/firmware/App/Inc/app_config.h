/* Central configuration for the DOA + KWD pipeline.
 * Values follow spec 2026-11-19-doa-pipeline-resource-design.md section 5.2.
 * This header must stay free of HAL includes (host unit tests include it). */
#ifndef APP_CONFIG_H
#define APP_CONFIG_H

/* ---- Audio capture ---------------------------------------------------- */
#define AUDIO_FS_HZ            48000u      /* nominal capture rate              */
#define AUDIO_FS_HZ_ACTUAL     48076.92f   /* 120 MHz / 39 / 64 (DFSDM sinc3)   */
#define AUDIO_BLOCK_MS         20u
#define AUDIO_BLOCK_SAMPLES    960u        /* per channel, 20 ms @ 48 kHz       */

/* ---- DOA (GCC-PHAT) -------------------------------------------------- */
#define DOA_FFT_LEN            1024u
#define DOA_MAX_LAG            4
#define DOA_BAND_LO_HZ         200.0f      /* GCC uses only speech-band bins     */
#define DOA_BAND_HI_HZ         7000.0f
#define DOA_PHAT_BETA          0.7f        /* partial PHAT weighting             */
#define DOA_GATE_DB            6.0f        /* energy above noise floor (initial value) */
#define DOA_MIN_CONF           8.0f        /* GCC peak / rms (initial value)    */
#ifndef BOARD_ROLE_B
#define BOARD_ROLE_B           0           /* 1 = board B (DOA streamer), set by CMake BOARD_ROLE */
#endif
#if BOARD_ROLE_B
#define AUDIO_LEFT_CHANNEL     2           /* DFSDM channel wired as "left" (calibrated) */
#define DOA_TDOA_OFFSET_US     2.6f        /* board B voice calibration 2026-11-27, docs/measurements/doa-360.md */
#else
/* Board A's front is the side the user marked on 2026-11-27, the opposite of the
 * 2026-11-19 single-board front: channels swapped, so the 2.5 us offset flips sign. */
#define AUDIO_LEFT_CHANNEL     1           /* DFSDM channel wired as "left" (was 2 before 2026-11-27) */
#define DOA_TDOA_OFFSET_US     (-2.5f)     /* voice calibration 2026-11-19 (docs/measurements/doa-lr.md), sign flipped with the channels */
#endif
#define DOA_RING_LEN           75u         /* 1.5 s of 20 ms frames             */
#define MIC_SPACING_M          0.021f
#define SOUND_SPEED_MPS        343.0f

/* ---- 16 kHz KWS front end (matches ARM ML-KWS-for-MCU DS-CNN) -------- */
#define DECIM_FACTOR           3u
#define DECIM_TAPS             48u
#define KWS_FS_HZ              16000u
#define KWS_HOP                320u        /* 20 ms                             */
#define KWS_WIN                640u        /* 40 ms                             */
#if KWD_MODEL_TFLM
#define KWS_HOP_QUEUE_LEN      20u         /* MicroNet-S ~360 ms per inference = 18 hops */
#elif KWD_MODEL_DSCNN
#define KWS_HOP_QUEUE_LEN      12u         /* holds the hops that arrive during one ~112 ms inference */
#else
#define KWS_HOP_QUEUE_LEN      4u
#endif
#define MFCC_FFT_LEN           1024u
#define MFCC_NUM_COEFFS        10
#define MFCC_NUM_FRAMES        49
#define MFCC_DEC_BITS          1
#define MFCC_NUM_MEL           40          /* ML-KWS mfcc.h NUM_FBANK_BINS       */
#define MFCC_MEL_LOW_HZ        20          /* ML-KWS mfcc.h MEL_LOW_FREQ         */
#define MFCC_MEL_HIGH_HZ       4000        /* ML-KWS mfcc.h MEL_HIGH_FREQ        */

/* ---- KWD (stub until the real model lands) ---------------------------- */
#if KWD_MODEL_TFLM
#define KWD_PERIOD_MS_DEFAULT  600u        /* MicroNet-S ~360 ms per inference on this board */
#elif KWD_MODEL_DSCNN
#define KWD_PERIOD_MS_DEFAULT  200u        /* DS-CNN ~112 ms per inference on this board */
#else
#define KWD_PERIOD_MS_DEFAULT  40u
#endif
#define KWD_ARENA_MAX          (384u * 1024u)   /* whole SRAM3              */
#if KWD_MODEL_DSCNN
#define KWD_ARENA_DEFAULT      (48u * 1024u)    /* DS-CNN scratch 18 304 B + weight copy in RAM */
#elif KWD_MODEL_TFLM
#define KWD_ARENA_DEFAULT      (192u * 1024u)   /* MicroNet-S: model copy 112 KB + tensors ~63 KB */
#else
#define KWD_ARENA_DEFAULT      (20u * 1024u)
#endif
#define KWD_TFLM_MIN_TENSOR_ARENA (72u * 1024u)  /* TFLM: keep the model in flash below this */
#define KWD_FAKE_WEIGHTS_BYTES 40960u
#define KWD_CPU_US_DEFAULT     10000u
#define KWD_N_CLASSES          12
#define KWD_TARGET_CLASS       2
#define KWD_STUB_HIT_RUNS      3

/* ---- Event fusion ----------------------------------------------------- */
#if KWD_MODEL_TFLM
#define AVG_WINDOW_LEN         1           /* 600 ms period: a word is seen in ~1 inference */
#else
#define AVG_WINDOW_LEN         3
#endif
#define HIT_THRESHOLD_Q7       90
#define DOA_SIDE_THRESH_US     10.0f
#define FUSION_MIN_FRAMES      5
#define FUSION_AGREE_RATIO     0.67f
#define FUSION_WINDOW_MS       1000u
/* Direction cone (angle + range). tdoa of a talker at full side, measured on
 * this board with voice (docs/measurements/doa-lr.md); 21 mm theory: 61 us. */
#define DOA_TDOA_ENDFIRE_US    39.0f
#define FUSION_CONE_LO_PCT     0.10f       /* cone edges: weighted 10th..90th percentile */
#define FUSION_CONE_HI_PCT     0.90f
#define FUSION_CONE_MAX_DEG    120         /* wider than this -> angle unknown  */
#define FUSION_DIR_MIN_DEG     10          /* |cone centre| below this -> dir U (front/back) */
#define COOLDOWN_MS            1500u

/* ---- Dual-board link (spec 2026-11-27-dual-board-360-doa-design.md) ---- */
#define LINK_BAUD              115200u
#define LINK_PAIR_TOL_MS       20u         /* A/B frames pair if stamps differ by <= this */
#define LINK_TIMEOUT_MS        500u        /* no good B frame for this long -> link down */
/* Largest tdoa doa_process can output: GCC lag search +-DOA_MAX_LAG (+1 for the
 * sub-sample peak) plus offset margin. Anything larger on the link is corrupt. */
#define LINK_MAX_TDOA_US       ((float)(DOA_MAX_LAG + 1) * 1e6f / AUDIO_FS_HZ_ACTUAL + 10.0f)
#define FUSION_MIN_HORIZ       0.15f       /* |(r,f)| below this: source overhead, pair dropped */
#define B_FRONT_SIGN           (+1)        /* front gives B tdoa > 0; calibrated 2026-11-27 (doa-360.md) */

/* ---- BLE / monitor ---------------------------------------------------- */
#define BLE_STATUS_PERIOD_MS   2000u
#define MONITOR_PERIOD_MS      1000u
#ifndef DOA_TRACE_VALID
#define DOA_TRACE_VALID        0           /* 1: print every valid DOA frame (calibration); -DDOA_TRACE_VALID=1 */
#endif
#define KWD_TRACE              1           /* 1: print "#KWS" when a keyword scores above 50% */

#endif /* APP_CONFIG_H */
