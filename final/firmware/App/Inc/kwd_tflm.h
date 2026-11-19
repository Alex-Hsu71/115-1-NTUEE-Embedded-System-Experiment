/* TFLite Micro keyword detector internals exposed for host tests and budgeting. */
#ifndef KWD_TFLM_H
#define KWD_TFLM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* One Invoke() on 490 int8 inputs; out: 12 int8 logits (no softmax, no fake
 * override). Requires a successful kwd_init(). Returns 0 on success. */
int kwd_tflm_run_raw(const int8_t *in, int8_t *out);

/* Per-op cycle counts of the last inference, in execution order; returns the
 * number of ops written (at most max). tags are the TFLM op names. */
int kwd_tflm_profile(const char **tags, uint32_t *cycles, int max);

/* Arena bytes the interpreter actually allocated (after kwd_init()). */
size_t kwd_tflm_arena_used(void);

/* 1 if kwd_init() copied the model into the arena (enough room). */
int kwd_tflm_model_in_ram(void);

#ifdef __cplusplus
}
#endif

#endif /* KWD_TFLM_H */
