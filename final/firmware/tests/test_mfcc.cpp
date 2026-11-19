// Our C MFCC must match the ML-KWS reference (tests/ref) within +-1 LSB.
#include <stdint.h>
#include <stdlib.h>

#include "mfcc.h"
#include "mlkws_mfcc.h"
#include "test_util.h"

static int16_t frame[KWS_WIN];
static int n_coeffs, n_exact;   // exact-match bookkeeping across frames

// Speech-like: harmonic voiced tone with a syllable envelope plus noise.
static void make_frame(uint32_t seed, float level)
{
  uint32_t s = seed;
  float f0 = 110.0f + (float)(seed % 7) * 25.0f;
  for (int i = 0; i < (int)KWS_WIN; i++) {
    float t = (float)i / 16000.0f;
    float env = 0.5f - 0.5f * cosf(6.28318530718f * (float)i / KWS_WIN);
    float v = 0.0f;
    for (int h = 1; h <= 12; h++) v += sinf(6.28318530718f * f0 * h * t + h) / (float)h;
    s = s * 1664525u + 1013904223u;
    float noise = ((float)(s >> 8) / 16777216.0f - 0.5f) * 0.1f;
    float x = level * (env * v * 0.3f + noise);
    long q = lroundf(x * 32767.0f);
    if (q > 32767) q = 32767;
    if (q < -32768) q = -32768;
    frame[i] = (int16_t)q;
  }
}

static void compare_frame(MFCC &ref, const char *name)
{
  int8_t ours[MFCC_NUM_COEFFS];
  q7_t theirs[MFCC_NUM_COEFFS];
  mfcc_compute(frame, ours);
  ref.mfcc_compute(frame, theirs);
  TEST_BEGIN(name);
  for (int k = 0; k < MFCC_NUM_COEFFS; k++) {
    CHECK_NEAR(ours[k], theirs[k], 1);
    n_coeffs++;
    if (ours[k] == theirs[k]) n_exact++;
  }
}

static void test_mfcc_matches_mlkws(MFCC &ref)
{
  static const float levels[5] = { 0.05f, 0.2f, 0.5f, 0.9f, 0.01f };
  for (uint32_t w = 0; w < 5; w++) {
    make_frame(100u + w, levels[w]);
    compare_frame(ref, "matches_mlkws");
  }
}

static void test_mfcc_silence(MFCC &ref)
{
  for (int i = 0; i < (int)KWS_WIN; i++) frame[i] = 0;
  compare_frame(ref, "silence");
}

int main(void)
{
  mfcc_init();
  MFCC ref(MFCC_NUM_COEFFS, KWS_WIN, MFCC_DEC_BITS);
  test_mfcc_matches_mlkws(ref);
  test_mfcc_silence(ref);
  // The port is arithmetically the same algorithm: off-by-one LSBs may only
  // come from float rounding, so nearly every coefficient must match exactly.
  TEST_BEGIN("exact_match_rate");
  CHECK(n_exact * 10 >= n_coeffs * 9);
  printf("exact %d/%d\n", n_exact, n_coeffs);
  TEST_MAIN_END();
}
