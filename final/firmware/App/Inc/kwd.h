/* Keyword detector interface shared by the stub and the real model.
 * Swapping in the teammate's model means replacing kwd_stub.c only. */
#ifndef KWD_H
#define KWD_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* arena: model working memory (lives in .kwd_arena / SRAM3 on target).
 * Returns 0 on success, -1 if arena is NULL or arena_bytes is 0. */
int kwd_init(uint8_t *arena, size_t arena_bytes);

/* features: n_frames x n_coeffs q7 (MFCC_NUM_FRAMES x MFCC_NUM_COEFFS),
 * scores: n_classes q7 softmax outputs. Returns 0 on success. */
int kwd_run(const int8_t *features, int n_frames, int n_coeffs, int8_t *scores, int n_classes);

#ifdef __cplusplus
}
#endif

#endif /* KWD_H */
