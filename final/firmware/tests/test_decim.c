#include <math.h>

#include "app_config.h"
#include "decim.h"
#include "test_util.h"

static float in[AUDIO_BLOCK_SAMPLES], out[KWS_HOP];

/* Runs 4 blocks of a sine at freq and returns rms(out)/rms(in) of the last. */
static float gain_at(float freq)
{
  decim_init();
  unsigned n = 0;
  float ratio = 0.0f;
  for (int b = 0; b < 4; b++) {
    float si = 0.0f, so = 0.0f;
    for (unsigned i = 0; i < AUDIO_BLOCK_SAMPLES; i++, n++) {
      in[i] = 0.5f * sinf(6.28318530718f * freq * (float)n / 48000.0f);
      si += in[i] * in[i];
    }
    decim_process(in, out);
    for (unsigned i = 0; i < KWS_HOP; i++) so += out[i] * out[i];
    ratio = sqrtf((so / KWS_HOP) / (si / AUDIO_BLOCK_SAMPLES));
  }
  return ratio;
}

static void test_decim_passband(void)
{
  TEST_BEGIN("passband");
  float g = gain_at(1000.0f);
  CHECK(g >= 0.95f && g <= 1.05f);
}

static void test_decim_stopband(void)
{
  TEST_BEGIN("stopband");
  CHECK(gain_at(12000.0f) < 0.01f);
}

int main(void)
{
  test_decim_passband();
  test_decim_stopband();
  TEST_MAIN_END();
}
