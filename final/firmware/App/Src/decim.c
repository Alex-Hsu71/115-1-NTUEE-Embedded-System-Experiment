/* 48 kHz -> 16 kHz decimator (spec 5.3 "features"). */
#include "decim.h"

#include "app_config.h"
#include "arm_math.h"
#include "decim_coeffs.h"

static arm_fir_decimate_instance_f32 fir;
static float state[DECIM_TAPS + AUDIO_BLOCK_SAMPLES - 1];

void decim_init(void)
{
  arm_fir_decimate_init_f32(&fir, DECIM_TAPS, DECIM_FACTOR, (float *)decim_coeffs, state,
                            AUDIO_BLOCK_SAMPLES);
}

void decim_process(const float *in48, float *out16)
{
  arm_fir_decimate_f32(&fir, (float *)in48, out16, AUDIO_BLOCK_SAMPLES);
}
