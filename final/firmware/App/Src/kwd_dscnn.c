/* Keyword detector: ARM ML-KWS-for-MCU DS-CNN (pretrained, 12 classes),
 * ported from Deployment/Source/NN/DS_CNN/ds_cnn.cpp to C. Layer shapes and
 * quantisation shifts are copied from ds_cnn.h; weights are the vendored
 * App/Model/ds_cnn/ds_cnn_weights.h (Apache-2.0). Scratch lives in the arena.
 *
 * The stub's test hooks (kwd_stub.h) are kept: kwd_stub_trigger() forces the
 * next KWD_STUB_HIT_RUNS results to the target class (button / timer fake
 * events), and kwd_stub_set_cpu_us() is accepted but ignored. */
#include "kwd.h"
#include "kwd_dscnn.h"
#include "kwd_stub.h"

#include <string.h>

#include "app_config.h"
#include "arm_nnfunctions.h"
#include "ds_cnn_weights.h"
#include "local_NN.h"
#include "perf.h"

/* ---- network shape (ds_cnn.h) ------------------------------------------ */
#define IN_X        10          /* MFCC coefficients */
#define IN_Y        49          /* frames            */
#define OUT_DIM     12
#define CH          64
#define C1_KX 4
#define C1_KY 10
#define C1_SX 2
#define C1_SY 2
#define C1_PX 1
#define C1_PY 4
#define OX 5                    /* every layer after conv1 is 5 x 25 x 64 */
#define OY 25
#define C1_BIAS_LSHIFT 2
#define C1_OUT_RSHIFT  6
#define FC_BIAS_LSHIFT 2
#define FC_OUT_RSHIFT  7

#define ACT_BYTES   (CH * OX * OY)                  /* 8000 */
#define COL_BYTES   (2 * 2 * CH * 3 * 3)            /* 2304 */
#define SCRATCH_BYTES (2 * ACT_BYTES + COL_BYTES)   /* 18304, = SCRATCH_BUFFER_SIZE */

/* depthwise (ds) + pointwise (pw) block shifts, conv2..conv5 (ds_cnn.h) */
static const uint16_t ds_bias_ls[4] = { 2, 2, 3, 3 };
static const uint16_t ds_out_rs[4]  = { 5, 4, 5, 5 };
static const uint16_t pw_bias_ls[4] = { 4, 5, 5, 5 };
static const uint16_t pw_out_rs[4]  = { 8, 8, 7, 8 };

static const q7_t conv1_wt[CH * C1_KX * C1_KY] = CONV1_WT;
static const q7_t conv1_bias[CH] = CONV1_BIAS;
static const q7_t conv2_ds_wt[CH * 9] = CONV2_DS_WT;
static const q7_t conv2_ds_bias[CH] = CONV2_DS_BIAS;
static const q7_t conv2_pw_wt[CH * CH] = CONV2_PW_WT;
static const q7_t conv2_pw_bias[CH] = CONV2_PW_BIAS;
static const q7_t conv3_ds_wt[CH * 9] = CONV3_DS_WT;
static const q7_t conv3_ds_bias[CH] = CONV3_DS_BIAS;
static const q7_t conv3_pw_wt[CH * CH] = CONV3_PW_WT;
static const q7_t conv3_pw_bias[CH] = CONV3_PW_BIAS;
static const q7_t conv4_ds_wt[CH * 9] = CONV4_DS_WT;
static const q7_t conv4_ds_bias[CH] = CONV4_DS_BIAS;
static const q7_t conv4_pw_wt[CH * CH] = CONV4_PW_WT;
static const q7_t conv4_pw_bias[CH] = CONV4_PW_BIAS;
static const q7_t conv5_ds_wt[CH * 9] = CONV5_DS_WT;
static const q7_t conv5_ds_bias[CH] = CONV5_DS_BIAS;
static const q7_t conv5_pw_wt[CH * CH] = CONV5_PW_WT;
static const q7_t conv5_pw_bias[CH] = CONV5_PW_BIAS;
static const q7_t final_fc_wt[CH * OUT_DIM] = FINAL_FC_WT;
static const q7_t final_fc_bias[OUT_DIM] = FINAL_FC_BIAS;

static const q7_t *const flash_ds_wt[4]   = { conv2_ds_wt, conv3_ds_wt, conv4_ds_wt, conv5_ds_wt };
static const q7_t *const flash_ds_bias[4] = { conv2_ds_bias, conv3_ds_bias, conv4_ds_bias, conv5_ds_bias };
static const q7_t *const flash_pw_wt[4]   = { conv2_pw_wt, conv3_pw_wt, conv4_pw_wt, conv5_pw_wt };
static const q7_t *const flash_pw_bias[4] = { conv2_pw_bias, conv3_pw_bias, conv4_pw_bias, conv5_pw_bias };

/* Weights the kernels read: flash, or a copy in the arena when it is large
 * enough (flash at 5 wait states starves the weight-streaming kernels). */
#define WEIGHT_BYTES (sizeof conv1_wt + sizeof conv1_bias + 4 * (CH * 9 + CH + CH * CH + CH)                       + sizeof final_fc_wt + 4 /* fc bias, rounded */ + 16 * 4 /* alignment */)
static const q7_t *w_conv1, *b_conv1, *w_fc, *b_fc;
static const q7_t *ds_wt[4], *ds_bias[4], *pw_wt[4], *pw_bias[4];
static int weights_in_ram;

static const q7_t *place(uint8_t **dst, const q7_t *src, size_t n)
{
  if (dst == NULL) return src;
  q7_t *d = (q7_t *)*dst;
  memcpy(d, src, n);
  *dst += (n + 3u) & ~3u;          /* keep every array 4-byte aligned for SIMD loads */
  return d;
}

static q7_t *buffer1, *buffer2, *col_buffer;
static uint32_t prof[KWD_PROF_N];   /* cycles of the last run, per stage */
static volatile uint8_t trigger_pending;
static int hit_remaining;

int kwd_init(uint8_t *arena, size_t arena_bytes)
{
  buffer1 = buffer2 = col_buffer = NULL;
  if (arena == NULL || arena_bytes < SCRATCH_BYTES) return -1;
  buffer1 = (q7_t *)arena;
  buffer2 = buffer1 + ACT_BYTES;
  col_buffer = buffer2 + ACT_BYTES;

  uint8_t *cursor = arena + SCRATCH_BYTES, **dst = NULL;
  weights_in_ram = arena_bytes >= SCRATCH_BYTES + WEIGHT_BYTES;
  if (weights_in_ram) dst = &cursor;
  w_conv1 = place(dst, conv1_wt, sizeof conv1_wt);
  b_conv1 = place(dst, conv1_bias, sizeof conv1_bias);
  for (int l = 0; l < 4; l++) {
    ds_wt[l] = place(dst, flash_ds_wt[l], CH * 9);
    ds_bias[l] = place(dst, flash_ds_bias[l], CH);
    pw_wt[l] = place(dst, flash_pw_wt[l], CH * CH);
    pw_bias[l] = place(dst, flash_pw_bias[l], CH);
  }
  w_fc = place(dst, final_fc_wt, sizeof final_fc_wt);
  b_fc = place(dst, final_fc_bias, sizeof final_fc_bias);
  trigger_pending = 0;
  hit_remaining = 0;
  return 0;
}

size_t kwd_arena_required(void)
{
  return SCRATCH_BYTES;
}

size_t kwd_arena_fast(void)
{
  return SCRATCH_BYTES + WEIGHT_BYTES;
}

int kwd_weights_in_ram(void)
{
  return weights_in_ram;
}

void kwd_dscnn_profile(uint32_t out[KWD_PROF_N])
{
  memcpy(out, prof, sizeof prof);
}

void kwd_dscnn_run_raw(const int8_t *in, int8_t out[OUT_DIM])
{
  uint32_t t = perf_cycles(), t1;
  memset(prof, 0, sizeof prof);
#define PROF(i) do { t1 = perf_cycles(); prof[i] += t1 - t; t = t1; } while (0)
  /* conv1: regular convolution */
  arm_convolve_HWC_q7_basic_nonsquare((const q7_t *)in, IN_X, IN_Y, 1, w_conv1, CH, C1_KX, C1_KY,
                                      C1_PX, C1_PY, C1_SX, C1_SY, b_conv1, C1_BIAS_LSHIFT,
                                      C1_OUT_RSHIFT, buffer1, OX, OY, (q15_t *)col_buffer, NULL);
  arm_relu_q7(buffer1, ACT_BYTES);
  PROF(0);

  /* conv2..conv5: depthwise 3x3 + pointwise 1x1 (batch norm folded) */
  for (int l = 0; l < 4; l++) {
    arm_depthwise_separable_conv_HWC_q7_nonsquare(buffer1, OX, OY, CH, ds_wt[l], CH, 3, 3, 1, 1, 1, 1,
                                                  ds_bias[l], ds_bias_ls[l], ds_out_rs[l], buffer2,
                                                  OX, OY, (q15_t *)col_buffer, NULL);
    arm_relu_q7(buffer2, ACT_BYTES);
    PROF(1);
    arm_convolve_1x1_HWC_q7_fast_nonsquare(buffer2, OX, OY, CH, pw_wt[l], CH, 1, 1, 0, 0, 1, 1,
                                           pw_bias[l], pw_bias_ls[l], pw_out_rs[l], buffer1, OX, OY,
                                           (q15_t *)col_buffer, NULL);
    arm_relu_q7(buffer1, ACT_BYTES);
    PROF(2);
  }

  arm_avepool_q7_HWC_nonsquare(buffer1, OX, OY, CH, OX, OY, 0, 0, 1, 1, 1, 1, NULL, buffer2, 2);
  arm_fully_connected_q7(buffer2, w_fc, CH, OUT_DIM, FC_BIAS_LSHIFT, FC_OUT_RSHIFT,
                         b_fc, (q7_t *)out, (q15_t *)col_buffer);
  PROF(3);
#undef PROF
}

int kwd_run(const int8_t *features, int n_frames, int n_coeffs, int8_t *scores, int n_classes)
{
  if (buffer1 == NULL || features == NULL || scores == NULL) return -1;
  if (n_frames != IN_Y || n_coeffs != IN_X || n_classes != OUT_DIM) return -1;

  /* the CMSIS-NN kernels take a non-const input pointer but do not write it */
  q7_t logits[OUT_DIM];
  kwd_dscnn_run_raw(features, (int8_t *)logits);
  arm_softmax_q7(logits, OUT_DIM, (q7_t *)scores);

  if (trigger_pending) {
    trigger_pending = 0;
    hit_remaining = KWD_STUB_HIT_RUNS;
  }
  if (hit_remaining > 0) {              /* fake event (button / timer) */
    hit_remaining--;
    for (int c = 0; c < n_classes; c++) scores[c] = c == KWD_TARGET_CLASS ? 127 : 0;
  }
  return 0;
}

void kwd_stub_trigger(void)
{
  trigger_pending = 1;
}

void kwd_stub_set_cpu_us(uint32_t cpu_us)
{
  (void)cpu_us;
}

int kwd_input_quant(float *scale, int32_t *zero_point)
{
  *scale = 1.0f / (float)(1 << MFCC_DEC_BITS);   /* ML-KWS: q7 with MFCC_DEC_BITS fraction bits */
  *zero_point = 0;
  return 0;
}
