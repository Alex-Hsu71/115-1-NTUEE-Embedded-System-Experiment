#include <math.h>
#include <string.h>

#include "app_config.h"
#include "features.h"
#include "mfcc.h"
#include "test_util.h"

static float hop[KWS_HOP];
static int16_t prev_q[KWS_HOP], cur_q[KWS_HOP];

static int16_t to_q15(float x)
{
  long q = lroundf(x * 32767.0f);
  if (q > 32767) q = 32767;
  if (q < -32768) q = -32768;
  return (int16_t)q;
}

static void make_hop(int idx)
{
  float amp = 0.01f * (float)(idx + 1);
  for (unsigned i = 0; i < KWS_HOP; i++) {
    unsigned n = (unsigned)idx * KWS_HOP + i;
    hop[i] = amp * sinf(6.28318530718f * 440.0f * (float)n / 16000.0f)
           + 0.3f * amp * sinf(6.28318530718f * 1700.0f * (float)n / 16000.0f);
  }
}

/* MFCC of the window [previous hop | current hop] as the test sees it. */
static void expected_row(int8_t out[MFCC_NUM_COEFFS])
{
  int16_t win[KWS_WIN];
  memcpy(win, prev_q, sizeof prev_q);
  memcpy(win + KWS_HOP, cur_q, sizeof cur_q);
  mfcc_compute(win, out);
}

static void test_features_shift(void)
{
  TEST_BEGIN("shift");
  features_init();
  memset(cur_q, 0, sizeof cur_q);
  int8_t prev_row[MFCC_NUM_COEFFS] = {0}, last_row[MFCC_NUM_COEFFS] = {0};
  for (int h = 0; h < 50; h++) {
    make_hop(h);
    memcpy(prev_q, cur_q, sizeof cur_q);
    for (unsigned i = 0; i < KWS_HOP; i++) cur_q[i] = to_q15(hop[i]);
    features_push_hop(hop);
    memcpy(prev_row, last_row, sizeof last_row);
    expected_row(last_row);
  }
  const int8_t *m = features_matrix();
  for (int k = 0; k < MFCC_NUM_COEFFS; k++) {
    CHECK(m[(MFCC_NUM_FRAMES - 1) * MFCC_NUM_COEFFS + k] == last_row[k]);
    CHECK(m[(MFCC_NUM_FRAMES - 2) * MFCC_NUM_COEFFS + k] == prev_row[k]);
  }
}

int main(void)
{
  mfcc_init();
  test_features_shift();
  TEST_MAIN_END();
}
