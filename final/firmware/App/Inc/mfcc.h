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

#ifdef __cplusplus
}
#endif

#endif /* MFCC_H */
