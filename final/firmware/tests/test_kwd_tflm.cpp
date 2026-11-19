// TFLite Micro + MicroNet Small: ML-Zoo reference vector (bit exact) and the
// full pipeline (our MFCC, model input quantisation) on the ML-KWS sample.
#include <cstdio>
#include <cstring>

#include "wav_data.h"
#include "micronet_in0.h"
#include "micronet_out0.h"
#include "evalkit_mfcc_ref.h"

extern "C" {
#include "app_config.h"
#include "kwd.h"
#include "kwd_stub.h"
#include "kwd_tflm.h"
#include "mfcc.h"
#include "test_util.h"
}

static const int16_t wav[16000] = WAVE_DATA;
static const char *const names[12] = { "silence", "unknown", "yes", "no", "up", "down",
                                       "left", "right", "on", "off", "stop", "go" };
alignas(16) static uint8_t arena[96 * 1024];
alignas(16) static uint8_t big_arena[200 * 1024];

static int top_class(const int8_t *s, int n)
{
  int t = 0;
  for (int i = 1; i < n; i++) if (s[i] > s[t]) t = i;
  return t;
}

static void test_init(void)
{
  TEST_BEGIN("init");
  CHECK(kwd_init(NULL, sizeof arena) == -1);
  CHECK(kwd_init(arena, 1024) == -3);                  // arena too small
  CHECK(kwd_init(arena, sizeof arena) == 0);
  float s; int32_t z;
  CHECK(kwd_input_quant(&s, &z) == 0);
  printf("  arena used %u B, input scale %g zero point %d\n", (unsigned)kwd_tflm_arena_used(), s, (int)z);
  CHECK(kwd_tflm_arena_used() > 0 && kwd_tflm_arena_used() <= sizeof arena);
  CHECK(s > 0.0f);
}

static void test_mlzoo_reference_vector(void)
{
  TEST_BEGIN("mlzoo_reference_vector");
  static const int8_t in[MICRONET_IN0_LEN] = MICRONET_IN0;
  static const int8_t expect[MICRONET_OUT0_LEN] = MICRONET_OUT0;
  int8_t out[12];
  CHECK(kwd_init(arena, sizeof arena) == 0);
  CHECK(kwd_tflm_run_raw(in, out) == 0);
  int maxdiff = 0;
  for (int i = 0; i < 12; i++) {
    int d = out[i] - expect[i];
    if (d < 0) d = -d;
    if (d > maxdiff) maxdiff = d;
  }
  printf("  output max |diff| vs ML-Zoo = %d\n", maxdiff);
  CHECK(maxdiff == 0);
}

static void test_model_in_ram_same_output(void)
{
  TEST_BEGIN("model_in_ram_same_output");
  static const int8_t in[MICRONET_IN0_LEN] = MICRONET_IN0;
  int8_t a[12], b[12];
  CHECK(kwd_init(arena, sizeof arena) == 0);          // model stays in "flash"
  CHECK(kwd_tflm_model_in_ram() == 0);
  CHECK(kwd_tflm_run_raw(in, a) == 0);
  CHECK(kwd_init(big_arena, sizeof big_arena) == 0);  // model copied into the arena
  CHECK(kwd_tflm_model_in_ram() == 1);
  CHECK(kwd_tflm_run_raw(in, b) == 0);
  CHECK(memcmp(a, b, sizeof a) == 0);
}

static void test_mfcc_matches_evalkit(void)
{
  TEST_BEGIN("mfcc_matches_evalkit");
  static const int16_t frame[640] = EVALKIT_MFCC_WAV;
  static const float ref[10] = EVALKIT_MFCC_REF;
  float out[10];
  mfcc_init();
  mfcc_compute_f32(frame, out);
  float maxdiff = 0.0f;
  for (int i = 0; i < 10; i++) {
    float d = out[i] > ref[i] ? out[i] - ref[i] : ref[i] - out[i];
    if (d > maxdiff) maxdiff = d;
    printf("  c%d ours %+.5f evalkit %+.5f\n", i, out[i], ref[i]);
  }
  CHECK(maxdiff < 1e-3f);
}

static void test_wav_pipeline(void)
{
  TEST_BEGIN("wav_pipeline");
  CHECK(kwd_init(arena, sizeof arena) == 0);
  float s; int32_t z;
  CHECK(kwd_input_quant(&s, &z) == 0);
  mfcc_init();
  int8_t feat[490], scores[12];
  for (int f = 0; f < 49; f++) {
    float row[10];
    mfcc_compute_f32(&wav[f * 320], row);
    for (int i = 0; i < 10; i++) feat[f * 10 + i] = mfcc_quantize(row[i], s, z);
  }
  CHECK(kwd_run(feat, 49, 10, scores, 12) == 0);
  int top = top_class(scores, 12);
  printf("  MicroNet on the ML-KWS sample: %s (%d%%)\n", names[top], scores[top] * 100 / 128);
  CHECK(top == 7);                      // "right", as the ML-KWS DS-CNN says (99%)
  CHECK(scores[top] >= 64);
}

static void test_trigger_forces_target(void)
{
  TEST_BEGIN("trigger_forces_target");
  int8_t in[490] = { 0 }, sc[12];
  CHECK(kwd_init(arena, sizeof arena) == 0);
  kwd_stub_trigger();
  for (int r = 0; r < KWD_STUB_HIT_RUNS; r++) {
    CHECK(kwd_run(in, 49, 10, sc, 12) == 0);
    CHECK(sc[KWD_TARGET_CLASS] == 127);
  }
  CHECK(kwd_run(in, 49, 10, sc, 12) == 0);
  CHECK(sc[KWD_TARGET_CLASS] != 127);
}

int main(void)
{
  test_init();
  test_mlzoo_reference_vector();
  test_model_in_ram_same_output();
  test_mfcc_matches_evalkit();
  test_wav_pipeline();
  test_trigger_forces_target();
  TEST_MAIN_END();
}
