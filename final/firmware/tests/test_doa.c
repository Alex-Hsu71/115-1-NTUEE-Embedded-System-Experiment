#include <math.h>
#include <string.h>

#include "app_config.h"
#include "doa.h"

/* Synthetic delays are raw inter-channel lags; undo the board calibration offset. */
#define RAW_US(fr) ((fr).tdoa_us + DOA_TDOA_OFFSET_US)
#include "doa_synth.h"
#include "test_util.h"

#define N AUDIO_BLOCK_SAMPLES
static float L[N], R[N];

static const float US_PER_SAMPLE = 1e6f / AUDIO_FS_HZ_ACTUAL;

/* right = left delayed by d samples (sound reaches left first when d > 0) */
static doa_frame_t run_delay(float d, float amp)
{
  doa_frame_t f;
  doa_synth(L, N, 0.0f, amp, 1u);
  doa_synth(R, N, d, amp, 1u);
  doa_process(L, R, 0, &f);
  return f;
}

static void clip(float *x, float lim)
{
  for (unsigned i = 0; i < N; i++) {
    if (x[i] > lim) x[i] = lim;
    if (x[i] < -lim) x[i] = -lim;
  }
}

/* Like the device: a few quiet frames establish the noise floor first. */
static void prime_noise_floor(void)
{
  doa_init();
  for (int i = 0; i < 5; i++) run_delay(0.0f, 1e-4f);
}

static void test_doa_integer_delay(void)
{
  TEST_BEGIN("integer_delay");
  prime_noise_floor();
  doa_frame_t f = run_delay(2.0f, 0.1f);
  CHECK_NEAR(RAW_US(f), 2.0f * US_PER_SAMPLE, 3.0f);
  CHECK(f.valid);
}

static void test_doa_fractional_delay(void)
{
  TEST_BEGIN("fractional_delay");
  doa_init();
  CHECK_NEAR(RAW_US(run_delay(1.5f, 0.1f)), 31.25f, 5.0f);
  doa_init();
  CHECK_NEAR(RAW_US(run_delay(-2.0f, 0.1f)), -41.67f, 5.0f);
}

static void test_doa_zero_delay(void)
{
  TEST_BEGIN("zero_delay");
  doa_init();
  CHECK(fabsf(RAW_US(run_delay(0.0f, 0.1f))) < 3.0f);
}

static void test_doa_silence_no_nan(void)
{
  TEST_BEGIN("silence_no_nan");
  doa_init();
  memset(L, 0, sizeof L);
  memset(R, 0, sizeof R);
  doa_frame_t f;
  doa_process(L, R, 0, &f);
  CHECK(!isnan(f.tdoa_us));
  CHECK(!isnan(f.confidence));
  CHECK(f.valid == 0);
}

static void test_doa_energy_gate(void)
{
  TEST_BEGIN("energy_gate");
  doa_init();
  doa_frame_t f;
  for (int i = 0; i < 20; i++) f = run_delay(2.0f, 1e-4f);
  f = run_delay(2.0f, 0.1f);
  CHECK(f.valid == 1);
  f = run_delay(2.0f, 1e-4f);
  CHECK(f.valid == 0);
}

/* Strong low-frequency rumble (measured on the board: 20-30 dB above the
 * speech band) must not mask speech onsets: the gate uses in-band energy. */
static void add_hum(float *x, float amp)
{
  for (unsigned i = 0; i < N; i++)
    x[i] += amp * sinf(6.28318530718f * 80.0f * (float)i / AUDIO_FS_HZ_ACTUAL);
}

static void test_doa_energy_gate_ignores_rumble(void)
{
  TEST_BEGIN("energy_gate_ignores_rumble");
  doa_init();
  doa_frame_t f;
  for (int i = 0; i < 20; i++) {
    doa_synth(L, N, 0.0f, 1e-4f, 1u);
    doa_synth(R, N, 2.0f, 1e-4f, 1u);
    add_hum(L, 0.2f);
    add_hum(R, 0.2f);
    doa_process(L, R, 0, &f);
  }
  doa_synth(L, N, 0.0f, 0.02f, 1u);
  doa_synth(R, N, 2.0f, 0.02f, 1u);
  add_hum(L, 0.2f);
  add_hum(R, 0.2f);
  doa_process(L, R, 0, &f);
  CHECK(f.valid == 1);
  CHECK_NEAR(RAW_US(f), 41.67f, 5.0f);
}

static void test_doa_incoherent_low_conf(void)
{
  TEST_BEGIN("incoherent_low_conf");
  doa_init();
  doa_synth(L, N, 0.0f, 0.1f, 11u);
  doa_synth(R, N, 0.0f, 0.1f, 97u);
  doa_frame_t f;
  doa_process(L, R, 0, &f);
  CHECK(f.confidence < DOA_MIN_CONF);
  CHECK(f.valid == 0);
}

static void test_doa_clipped_signal_sign(void)
{
  TEST_BEGIN("clipped_signal_sign");
  doa_init();
  doa_synth(L, N, 0.0f, 1.0f, 1u);
  doa_synth(R, N, 2.0f, 1.0f, 1u);
  clip(L, 0.3f);
  clip(R, 0.3f);
  doa_frame_t f;
  doa_process(L, R, 0, &f);
  CHECK(RAW_US(f) > 0.0f);
  CHECK_NEAR(RAW_US(f), 41.67f, 10.0f);
}

int main(void)
{
  test_doa_integer_delay();
  test_doa_fractional_delay();
  test_doa_zero_delay();
  test_doa_silence_no_nan();
  test_doa_energy_gate();
  test_doa_energy_gate_ignores_rumble();
  test_doa_incoherent_low_conf();
  test_doa_clipped_signal_sign();
  TEST_MAIN_END();
}
