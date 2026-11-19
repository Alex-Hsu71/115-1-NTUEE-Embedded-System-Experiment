/* 48 kHz -> 16 kHz decimation (factor 3, 48-tap Hamming FIR, fc 6 kHz). */
#ifndef DECIM_H
#define DECIM_H

void decim_init(void);

/* in48: AUDIO_BLOCK_SAMPLES (960) samples, out16: KWS_HOP (320) samples. */
void decim_process(const float *in48, float *out16);

#endif /* DECIM_H */
