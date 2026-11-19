/* Deterministic speech-band test signal with an exact fractional delay.
 * Used by host unit tests and by the on-board DOA self-test. */
#ifndef DOA_SYNTH_H
#define DOA_SYNTH_H

#include <stdint.h>

/* Sum of 40 sinusoids (200..6000 Hz, random phases from seed), evaluated
 * analytically at t = (i - delay_samples) / fs, so the delay is exact.
 * RMS of the output is approximately amp. */
void doa_synth(float *out, int n, float delay_samples, float amp, uint32_t seed);

#endif /* DOA_SYNTH_H */
