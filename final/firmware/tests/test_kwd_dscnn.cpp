// DS-CNN C port vs the original ML-KWS C++ implementation (tests/ref/mlkws),
// and the full feature pipeline on the ML-KWS sample recording.
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "ds_cnn.h"          // reference network (tests/ref/mlkws)
#include "mlkws_mfcc.h"      // reference MFCC (tests/ref)
#include "wav_data.h"

#include "app_config.h"
#include "kwd.h"
#include "kwd_dscnn.h"
#include "kwd_stub.h"
#include "mfcc.h"
#include "test_util.h"

static const int16_t wav[16000] = WAVE_DATA;
static const char *const names[12] = { "silence", "unknown", "yes", "no", "up", "down",
                                       "left", "right", "on", "off", "stop", "go" };
static uint8_t arena[48 * 1024];

static int top_class(const q7_t *s, int n)
{
  int t = 0;
  for (int i = 1; i < n; i++) if (s[i] > s[t]) t = i;
  return t;
}

static void test_arena_and_args(void)
{
  TEST_BEGIN("arena_and_args");
  CHECK(kwd_arena_required() == 18304u);
  CHECK(kwd_init(arena, 18303) == -1);
  CHECK(kwd_init(NULL, sizeof arena) == -1);
  CHECK(kwd_init(arena, sizeof arena) == 0);
  int8_t in[490] = { 0 }, out[12];
  CHECK(kwd_run(in, 48, 10, out, 12) == -1);
  CHECK(kwd_run(in, 49, 10, out, 11) == -1);
  CHECK(kwd_run(in, 49, 10, out, 12) == 0);
}

static void test_port_matches_reference_random(void)
{
  TEST_BEGIN("port_matches_reference_random");
  DS_CNN ref;
  CHECK(kwd_init(arena, sizeof arena) == 0);
  srand(1234);
  int mismatches = 0;
  for (int k = 0; k < 20; k++) {
    q7_t in[490], a[12], b[12];
    for (int i = 0; i < 490; i++) in[i] = (q7_t)(rand() % 256 - 128);
    ref.run_nn(in, a);
    kwd_dscnn_run_raw(in, b);
    if (memcmp(a, b, sizeof a) != 0) mismatches++;
  }
  CHECK(mismatches == 0);
}

static void test_weights_in_ram_same_output(void)
{
  TEST_BEGIN("weights_in_ram_same_output");
  CHECK(kwd_arena_fast() <= sizeof arena);
  q7_t in[490], a[12], b[12];
  srand(99);
  for (int i = 0; i < 490; i++) in[i] = (q7_t)(rand() % 256 - 128);
  CHECK(kwd_init(arena, kwd_arena_required()) == 0);     // weights stay in "flash"
  CHECK(kwd_weights_in_ram() == 0);
  kwd_dscnn_run_raw(in, a);
  CHECK(kwd_init(arena, sizeof arena) == 0);             // weights copied into the arena
  CHECK(kwd_weights_in_ram() == 1);
  kwd_dscnn_run_raw(in, b);
  CHECK(memcmp(a, b, sizeof a) == 0);
}

static void test_wav_pipeline(void)
{
  TEST_BEGIN("wav_pipeline");
  // reference: ML-KWS MFCC + ML-KWS DS_CNN + softmax
  MFCC ref_mfcc(10, 640, 1);
  DS_CNN ref;
  q7_t ref_feat[490], ref_logits[12], ref_scores[12];
  for (int f = 0; f < 49; f++) ref_mfcc.mfcc_compute(&wav[f * 320], &ref_feat[f * 10]);
  ref.run_nn(ref_feat, ref_logits);
  arm_softmax_q7(ref_logits, 12, ref_scores);
  int ref_top = top_class(ref_scores, 12);

  // ours: App mfcc + C port (through kwd_run, which applies softmax)
  mfcc_init();
  int8_t feat[490], scores[12];
  for (int f = 0; f < 49; f++) mfcc_compute(&wav[f * 320], &feat[f * 10]);
  CHECK(kwd_init(arena, sizeof arena) == 0);
  CHECK(kwd_run(feat, 49, 10, scores, 12) == 0);
  int top = top_class(scores, 12);

  int feat_maxdiff = 0;
  for (int i = 0; i < 490; i++) {
    int d = abs(feat[i] - ref_feat[i]);
    if (d > feat_maxdiff) feat_maxdiff = d;
  }
  printf("  reference: %s (%d%%), ours: %s (%d%%), feature max |diff| = %d\n", names[ref_top],
         ref_scores[ref_top] * 100 / 128, names[top], scores[top] * 100 / 128, feat_maxdiff);
  CHECK(feat_maxdiff <= 1);
  CHECK(top == ref_top);
  CHECK(ref_scores[ref_top] >= 64);      // the sample is a clear keyword
  CHECK(top >= 2);                       // a real keyword, not silence/unknown
}

static void test_trigger_forces_target(void)
{
  TEST_BEGIN("trigger_forces_target");
  int8_t in[490] = { 0 }, s[12];
  CHECK(kwd_init(arena, sizeof arena) == 0);
  kwd_stub_trigger();
  for (int r = 0; r < KWD_STUB_HIT_RUNS; r++) {
    CHECK(kwd_run(in, 49, 10, s, 12) == 0);
    CHECK(top_class(s, 12) == KWD_TARGET_CLASS && s[KWD_TARGET_CLASS] == 127);
  }
  CHECK(kwd_run(in, 49, 10, s, 12) == 0);
  CHECK(s[KWD_TARGET_CLASS] != 127);
}

int main(void)
{
  test_arena_and_args();
  test_port_matches_reference_random();
  test_weights_in_ram_same_output();
  test_wav_pipeline();
  test_trigger_forces_target();
  TEST_MAIN_END();
}
