/* C port of ARM ML-KWS-for-MCU Deployment/Source/MFCC/mfcc.cpp (Apache-2.0).
 * Kept arithmetically identical (same window, mel filterbank, sqrt of power,
 * natural log, DCT built in double) so features match the training front end.
 * Differences: static tables instead of new[], C instead of C++. */
#include "mfcc.h"

#include <float.h>
#include <math.h>
#include <string.h>

#include "arm_math.h"

#define FRAME_LEN      ((int32_t)KWS_WIN)
#define FRAME_PADDED   ((int32_t)MFCC_FFT_LEN)
#define HALF_DIM       (FRAME_PADDED / 2)
#define FBANK_W_MAX    1024          /* sum of all filter widths (checked in init) */
#define M_2PI_D        6.283185307179586476925286766559005
#define M_PI_D         3.14159265358979323846

static arm_rfft_fast_instance_f32 rfft;
static float frame[FRAME_PADDED];
static float buffer[FRAME_PADDED];
static float mel_energies[MFCC_NUM_MEL];
static float window_func[FRAME_LEN];
static int32_t fbank_first[MFCC_NUM_MEL];
static int32_t fbank_last[MFCC_NUM_MEL];
static int32_t fbank_offset[MFCC_NUM_MEL];   /* start of each filter in fbank_w */
static float fbank_w[FBANK_W_MAX];
static float dct_matrix[MFCC_NUM_COEFFS * MFCC_NUM_MEL];
static int initialised;

static inline float mel_scale(float freq) { return 1127.0f * logf(1.0f + freq / 700.0f); }

static void create_mel_fbank(void)
{
  const float fft_bin_width = (float)KWS_FS_HZ / FRAME_PADDED;
  const float mel_low = mel_scale(MFCC_MEL_LOW_HZ);
  const float mel_high = mel_scale(MFCC_MEL_HIGH_HZ);
  const float mel_delta = (mel_high - mel_low) / (MFCC_NUM_MEL + 1);
  int32_t used = 0;

  for (int32_t bin = 0; bin < MFCC_NUM_MEL; bin++) {
    float left_mel = mel_low + bin * mel_delta;
    float center_mel = mel_low + (bin + 1) * mel_delta;
    float right_mel = mel_low + (bin + 2) * mel_delta;
    int32_t first = -1, last = -1;

    fbank_offset[bin] = used;
    for (int32_t i = 0; i < HALF_DIM; i++) {
      float mel = mel_scale(fft_bin_width * i);
      if (mel > left_mel && mel < right_mel) {
        float weight = (mel <= center_mel) ? (mel - left_mel) / (center_mel - left_mel)
                                           : (right_mel - mel) / (right_mel - center_mel);
        if (first == -1) first = i;
        last = i;
        if (used < FBANK_W_MAX) fbank_w[used] = weight;
        used++;
      }
    }
    fbank_first[bin] = first;
    fbank_last[bin] = last;
  }
  /* A filterbank larger than the table would be a configuration error. */
  if (used > FBANK_W_MAX) {
    for (;;) { }
  }
}

static void create_dct_matrix(void)
{
  float normalizer;
  arm_sqrt_f32(2.0f / (float)MFCC_NUM_MEL, &normalizer);
  for (int32_t k = 0; k < MFCC_NUM_COEFFS; k++)
    for (int32_t n = 0; n < MFCC_NUM_MEL; n++)
      dct_matrix[k * MFCC_NUM_MEL + n] =
          normalizer * (float)cos(M_PI_D / MFCC_NUM_MEL * (n + 0.5) * k);
}

void mfcc_init(void)
{
  if (initialised) return;
  for (int32_t i = 0; i < FRAME_LEN; i++)
    window_func[i] = (float)(0.5 - 0.5 * cos(M_2PI_D * ((float)i) / (FRAME_LEN)));
  create_mel_fbank();
  create_dct_matrix();
  arm_rfft_fast_init_f32(&rfft, FRAME_PADDED);
  initialised = 1;
}

int8_t mfcc_quantize(float x, float scale, int32_t zero_point)
{
  float q = roundf(x / scale + (float)zero_point);
  return (q >= 127.0f) ? 127 : (q <= -128.0f) ? -128 : (int8_t)q;
}

void mfcc_compute(const int16_t *audio, int8_t out[MFCC_NUM_COEFFS])
{
  float f[MFCC_NUM_COEFFS];
  mfcc_compute_f32(audio, f);
  for (int i = 0; i < MFCC_NUM_COEFFS; i++)
    out[i] = mfcc_quantize(f[i], 1.0f / (float)(1 << MFCC_DEC_BITS), 0);
}

void mfcc_compute_f32(const int16_t *audio, float out[MFCC_NUM_COEFFS])
{
  int32_t i, j, bin;

  for (i = 0; i < FRAME_LEN; i++) frame[i] = (float)audio[i] / (1 << 15);
  memset(&frame[FRAME_LEN], 0, sizeof(float) * (FRAME_PADDED - FRAME_LEN));
  for (i = 0; i < FRAME_LEN; i++) frame[i] *= window_func[i];

  arm_rfft_fast_f32(&rfft, frame, buffer, 0);

  /* power spectrum, layout [re0, re(N/2), re1, im1, ...] */
  float first_energy = buffer[0] * buffer[0];
  float last_energy = buffer[1] * buffer[1];
  for (i = 1; i < HALF_DIM; i++) {
    float re = buffer[i * 2], im = buffer[i * 2 + 1];
    buffer[i] = re * re + im * im;
  }
  buffer[0] = first_energy;
  buffer[HALF_DIM] = last_energy;

  for (bin = 0; bin < MFCC_NUM_MEL; bin++) {
    float mel_energy = 0.0f, s;
    const float *w = &fbank_w[fbank_offset[bin]];
    j = 0;
    for (i = fbank_first[bin]; i <= fbank_last[bin]; i++) {
      arm_sqrt_f32(buffer[i], &s);
      mel_energy += s * w[j++];
    }
    mel_energies[bin] = (mel_energy == 0.0f) ? FLT_MIN : mel_energy;
  }
  for (bin = 0; bin < MFCC_NUM_MEL; bin++) mel_energies[bin] = logf(mel_energies[bin]);

  for (i = 0; i < MFCC_NUM_COEFFS; i++) {
    float sum = 0.0f;
    for (j = 0; j < MFCC_NUM_MEL; j++) sum += dct_matrix[i * MFCC_NUM_MEL + j] * mel_energies[j];
    out[i] = sum;
  }
}
