/* MFCC front end, a C port of ARM ML-KWS-for-MCU Deployment/Source/MFCC/mfcc.cpp.
 * Output must match the reference within +-1 LSB (tests/test_mfcc.cpp), because
 * the KWS model is trained on features from that implementation. */
#ifndef MFCC_H
#define MFCC_H

#include <stdint.h>

#include "app_config.h"

#ifdef __cplusplus
extern "C" {
#endif

void mfcc_init(void);

/* frame: KWS_WIN (640) 16 kHz samples; out: MFCC_NUM_COEFFS q7 values
 * (Q(7-MFCC_DEC_BITS).MFCC_DEC_BITS, saturated to int8). */
void mfcc_compute(const int16_t *frame, int8_t out[MFCC_NUM_COEFFS]);

/* Same front end, unquantised (natural-log mel, DCT): what the ARM ML
 * evaluation kit's MFCC::MfccCompute produces for MicroNet models. */
void mfcc_compute_f32(const int16_t *frame, float out[MFCC_NUM_COEFFS]);

/* round(x / scale + zero_point), saturated to int8. With scale =
 * 1/2^MFCC_DEC_BITS and zero_point 0 this is exactly mfcc_compute()'s step. */
int8_t mfcc_quantize(float x, float scale, int32_t zero_point);

#ifdef __cplusplus
}
#endif

#endif /* MFCC_H */
