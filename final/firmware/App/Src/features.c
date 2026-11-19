/* Sliding MFCC feature matrix (spec 5.3 "features"). */
#include "features.h"

#include <string.h>

#include "app_config.h"
#include "mfcc.h"

static int16_t window[KWS_WIN];   /* [previous hop | current hop] */
static int8_t  matrix[MFCC_NUM_FRAMES * MFCC_NUM_COEFFS];

void features_init(void)
{
  mfcc_init();
  memset(window, 0, sizeof window);
  memset(matrix, 0, sizeof matrix);
}

static int16_t to_q15(float x)
{
  float v = x * 32767.0f;
  if (v >= 32767.0f) return 32767;
  if (v <= -32768.0f) return -32768;
  return (int16_t)(v >= 0.0f ? v + 0.5f : v - 0.5f);
}

void features_push_hop(const float *hop16)
{
  memmove(window, window + KWS_HOP, KWS_HOP * sizeof(int16_t));
  for (unsigned i = 0; i < KWS_HOP; i++) window[KWS_HOP + i] = to_q15(hop16[i]);

  memmove(matrix, matrix + MFCC_NUM_COEFFS,
          (MFCC_NUM_FRAMES - 1) * MFCC_NUM_COEFFS * sizeof(int8_t));
  mfcc_compute(window, &matrix[(MFCC_NUM_FRAMES - 1) * MFCC_NUM_COEFFS]);
}

const int8_t *features_matrix(void)
{
  return matrix;
}
