/* Sliding 1 s MFCC feature matrix (MFCC_NUM_FRAMES x MFCC_NUM_COEFFS int8),
 * updated every 20 ms hop like ML-KWS extract_features(). */
#ifndef FEATURES_H
#define FEATURES_H

#include <stdint.h>

void features_init(void);

/* Input quantisation of the keyword model: row = round(mfcc / scale + zero_point).
 * Default (after features_init): scale 1/2^MFCC_DEC_BITS, zero_point 0 (ML-KWS). */
void features_set_quant(float scale, int32_t zero_point);

/* hop16: KWS_HOP (320) floats at 16 kHz, full scale +-1.0.
 * Converts to int16 (x32767, saturated), forms a 640-sample window with the
 * previous hop, computes one MFCC row, shifts the matrix up by one row and
 * writes the new row last. */
void features_push_hop(const float *hop16);

/* Row-major MFCC_NUM_FRAMES x MFCC_NUM_COEFFS, oldest row first. */
const int8_t *features_matrix(void);

#endif /* FEATURES_H */
