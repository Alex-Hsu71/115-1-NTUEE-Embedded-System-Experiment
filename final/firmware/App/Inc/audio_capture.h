/* DFSDM1 stereo capture of the two MP34DT01 microphones (PE7 DATIN2, PE9 CKOUT).
 * CH2 samples DATIN2 on the rising edge, CH1 the same pin on the falling edge.
 * FLT0 <- CH2, FLT1 <- CH1 (started synchronously with FLT0), DMA circular. */
#ifndef AUDIO_CAPTURE_H
#define AUDIO_CAPTURE_H

#include <stdint.h>

/* Called from the DMA ISR every AUDIO_BLOCK_SAMPLES per channel.
 * Raw DFSDM words: 24-bit signed data in bits [31:8]. Buffers stay valid
 * until the DMA comes back to the same half (one block period). */
typedef void (*audio_block_cb_t)(const int32_t *ch_left, const int32_t *ch_right,
                                 uint32_t block_idx);

int      audio_capture_start(audio_block_cb_t on_block);
uint32_t audio_capture_overruns(void);
void     audio_capture_note_overrun(void);   /* called by the consumer */

/* Converts a raw DFSDM word to float, full scale +-1.0 (sinc3, FOSR 64). */
static inline float audio_raw_to_float(int32_t raw)
{
  return (float)(raw >> 8) * (1.0f / 262144.0f);
}

#endif /* AUDIO_CAPTURE_H */
