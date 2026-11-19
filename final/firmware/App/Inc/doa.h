/* GCC-PHAT time-difference-of-arrival for the two on-board microphones.
 * Sign convention: tdoa_us = t_arrival_right - t_arrival_left,
 * so tdoa_us > 0 means the source is on the LEFT. */
#ifndef DOA_H
#define DOA_H

#include <stdint.h>

typedef struct {
  uint32_t t_ms;       /* audio time of the block (block_idx * 20 ms)       */
  float    tdoa_us;
  float    confidence; /* GCC peak / rms of the whole GCC output            */
  float    energy_db;
  uint8_t  valid;      /* energy gate and confidence both passed            */
} doa_frame_t;

/* Resets the adaptive noise floor and FFT state. */
void doa_init(void);

/* left/right: AUDIO_BLOCK_SAMPLES floats each (full scale +-1.0). */
void doa_process(const float *left, const float *right, uint32_t t_ms, doa_frame_t *out);

#endif /* DOA_H */
