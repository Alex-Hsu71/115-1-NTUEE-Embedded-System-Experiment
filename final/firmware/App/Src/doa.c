/* GCC-PHAT time-difference-of-arrival (spec 5.3 "doa"). */
#include "doa.h"

#include <math.h>
#include <string.h>

#include "app_config.h"
#include "arm_math.h"

#define NOISE_FLOOR_RISE_DB 0.05f   /* per frame; floor falls instantly */
#define BIN_LO ((unsigned)(DOA_BAND_LO_HZ * DOA_FFT_LEN / AUDIO_FS_HZ_ACTUAL + 1.0f))
#define BIN_HI ((unsigned)(DOA_BAND_HI_HZ * DOA_FFT_LEN / AUDIO_FS_HZ_ACTUAL))

/* Fast log2/exp2 (P. Mineiro, "fastapprox"); ~1e-4 relative error is plenty
 * for PHAT weights and avoids ~145 newlib powf() calls per block. */
static inline float fast_log2(float x)
{
  union { float f; uint32_t i; } vx = { x };
  union { uint32_t i; float f; } mx = { (vx.i & 0x007FFFFFu) | 0x3f000000u };
  float y = (float)vx.i * 1.1920928955078125e-7f;
  return y - 124.22551499f - 1.498030302f * mx.f - 1.72587999f / (0.3520887068f + mx.f);
}

static inline float fast_exp2(float p)
{
  float offset = (p < 0.0f) ? 1.0f : 0.0f;
  float clipp = (p < -126.0f) ? -126.0f : p;
  int w = (int)clipp;
  float z = clipp - (float)w + offset;
  union { uint32_t i; float f; } v = {
    (uint32_t)((float)(1u << 23) *
               (clipp + 121.2740575f + 27.7280233f / (4.84252568f - z) - 1.49012907f * z)) };
  return v.f;
}

static arm_rfft_fast_instance_f32 fft;
static float buf_l[DOA_FFT_LEN];
static float buf_r[DOA_FFT_LEN];
static float spec_l[DOA_FFT_LEN];
static float spec_r[DOA_FFT_LEN];
static float hann[AUDIO_BLOCK_SAMPLES];
static float hann_energy;   /* sum of hann^2 */
static float noise_floor_db;
static int   have_floor;

void doa_init(void)
{
  arm_rfft_fast_init_f32(&fft, DOA_FFT_LEN);
  for (unsigned i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
    hann[i] = 0.5f - 0.5f * cosf(6.28318530718f * (float)i / (float)(AUDIO_BLOCK_SAMPLES - 1));
  hann_energy = 0.0f;
  for (unsigned i = 0; i < AUDIO_BLOCK_SAMPLES; i++) hann_energy += hann[i] * hann[i];
  have_floor = 0;
  noise_floor_db = 0.0f;
}

/* Band-limited PHAT-beta cross spectrum conj(L)*R / |conj(L)*R|^beta into
 * spec_l (arm_rfft_fast layout: [DC, Nyquist, re1, im1, re2, im2, ...]).
 * Bins outside DOA_BAND_* are zeroed: they carry mostly leakage and noise,
 * and plain PHAT would weight them as much as the speech bins. */
static void phat_cross_spectrum(void)
{
  const float eps = 1e-12f;
  spec_l[0] = 0.0f;
  spec_l[1] = 0.0f;
  for (unsigned k = 1; k < DOA_FFT_LEN / 2; k++) {
    unsigned i = 2 * k;
    if (k < BIN_LO || k > BIN_HI) {
      spec_l[i] = 0.0f;
      spec_l[i + 1] = 0.0f;
      continue;
    }
    float xr = spec_l[i], xi = spec_l[i + 1];
    float yr = spec_r[i], yi = spec_r[i + 1];
    float re = xr * yr + xi * yi;
    float im = xr * yi - xi * yr;
    float mag2 = re * re + im * im;
    /* |c|^beta = 2^(beta/2 * log2(|c|^2)) */
    float mag = (mag2 > 0.0f ? fast_exp2(0.5f * DOA_PHAT_BETA * fast_log2(mag2)) : 0.0f) + eps;
    spec_l[i] = re / mag;
    spec_l[i + 1] = im / mag;
  }
}

static float gcc_at(const float *r, int lag)
{
  return r[lag >= 0 ? lag : (int)DOA_FFT_LEN + lag];
}

void doa_process(const float *left, const float *right, uint32_t t_ms, doa_frame_t *out)
{
  /* energy */
  /* GCC-PHAT */
  memset(buf_l, 0, sizeof buf_l);
  memset(buf_r, 0, sizeof buf_r);
  for (unsigned i = 0; i < AUDIO_BLOCK_SAMPLES; i++) {
    buf_l[i] = left[i] * hann[i];
    buf_r[i] = right[i] * hann[i];
  }
  arm_rfft_fast_f32(&fft, buf_l, spec_l, 0);
  arm_rfft_fast_f32(&fft, buf_r, spec_r, 0);

  /* In-band (DOA_BAND_*) energy: low-frequency rumble on this board is
   * 20-30 dB above the speech band and would otherwise mask speech onsets.
   * Scaled to the mean square of the (windowed) in-band signal. */
  float acc = 0.0f;
  for (unsigned k = BIN_LO; k <= BIN_HI; k++)
    acc += spec_l[2 * k] * spec_l[2 * k] + spec_l[2 * k + 1] * spec_l[2 * k + 1]
         + spec_r[2 * k] * spec_r[2 * k] + spec_r[2 * k + 1] * spec_r[2 * k + 1];
  float energy_db = 10.0f * log10f(acc / (hann_energy * DOA_FFT_LEN) + 1e-20f);

  phat_cross_spectrum();
  arm_rfft_fast_f32(&fft, spec_l, buf_l, 1);   /* buf_l = GCC r[tau] */
  const float *r = buf_l;

  int best = 0;
  float peak = gcc_at(r, 0);
  for (int lag = -DOA_MAX_LAG; lag <= DOA_MAX_LAG; lag++) {
    float v = gcc_at(r, lag);
    if (v > peak) { peak = v; best = lag; }
  }

  float sq = 0.0f;
  for (unsigned i = 0; i < DOA_FFT_LEN; i++) sq += r[i] * r[i];
  float rms = sqrtf(sq / DOA_FFT_LEN);

  float tdoa_us = 0.0f, confidence = 0.0f;
  if (rms > 0.0f && peak > 0.0f) {
    float ym = gcc_at(r, best - 1), y0 = peak, yp = gcc_at(r, best + 1);
    float den = ym - 2.0f * y0 + yp;
    float delta = (den != 0.0f) ? 0.5f * (ym - yp) / den : 0.0f;
    if (delta > 0.5f) delta = 0.5f;
    if (delta < -0.5f) delta = -0.5f;
    tdoa_us = ((float)best + delta) * 1e6f / AUDIO_FS_HZ_ACTUAL - DOA_TDOA_OFFSET_US;
    confidence = peak / rms;
  }

  /* adaptive noise floor: falls immediately, rises slowly */
  if (!have_floor) {
    noise_floor_db = energy_db;
    have_floor = 1;
  } else {
    float rise = noise_floor_db + NOISE_FLOOR_RISE_DB;
    noise_floor_db = energy_db < rise ? energy_db : rise;
  }

  out->t_ms = t_ms;
  out->tdoa_us = tdoa_us;
  out->confidence = confidence;
  out->energy_db = energy_db;
  out->valid = (energy_db > noise_floor_db + DOA_GATE_DB) && (confidence >= DOA_MIN_CONF);
}
