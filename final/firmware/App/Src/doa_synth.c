#include "doa_synth.h"

#include <math.h>

#include "app_config.h"

#define SYNTH_TONES 40
#define SYNTH_F_LO  200.0f
#define SYNTH_F_HI  6000.0f

static uint32_t lcg_next(uint32_t *s)
{
  *s = *s * 1664525u + 1013904223u;
  return *s;
}

static float lcg_unit(uint32_t *s)
{
  return (float)(lcg_next(s) >> 8) / 16777216.0f; /* [0,1) */
}

void doa_synth(float *out, int n, float delay_samples, float amp, uint32_t seed)
{
  const float two_pi = 6.28318530718f;
  float freq[SYNTH_TONES], phase[SYNTH_TONES];
  uint32_t s = seed;

  for (int k = 0; k < SYNTH_TONES; k++) {
    freq[k] = SYNTH_F_LO + (SYNTH_F_HI - SYNTH_F_LO) * lcg_unit(&s);
    phase[k] = two_pi * lcg_unit(&s);
  }

  /* each tone has rms a/sqrt(2); 40 tones -> rms a*sqrt(20) */
  const float a = amp / sqrtf((float)SYNTH_TONES / 2.0f);
  for (int i = 0; i < n; i++) {
    float t = ((float)i - delay_samples) / AUDIO_FS_HZ_ACTUAL;
    float acc = 0.0f;
    for (int k = 0; k < SYNTH_TONES; k++) acc += sinf(two_pi * freq[k] * t + phase[k]);
    out[i] = a * acc;
  }
}
