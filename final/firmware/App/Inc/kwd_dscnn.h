/* DS-CNN keyword detector internals exposed for host tests and budgeting. */
#ifndef KWD_DSCNN_H
#define KWD_DSCNN_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Per-stage cycle counts of the last kwd_dscnn_run_raw():
 * [0] conv1, [1] depthwise x4, [2] pointwise x4, [3] avgpool + fc. */
#define KWD_PROF_N 4
void kwd_dscnn_profile(uint32_t out[KWD_PROF_N]);

/* Arena bytes kwd_init() needs (activations + im2col scratch). */
size_t kwd_arena_required(void);

/* Arena bytes for the fast path: weights copied from flash into the arena. */
size_t kwd_arena_fast(void);
int kwd_weights_in_ram(void);   /* 1 after kwd_init() chose the fast path */

/* One forward pass without softmax or fake-event override; requires a
 * successful kwd_init(). in: 49 x 10 q7 features, out: 12 q7 logits. */
void kwd_dscnn_run_raw(const int8_t *in, int8_t out[12]);

#ifdef __cplusplus
}
#endif

#endif /* KWD_DSCNN_H */
