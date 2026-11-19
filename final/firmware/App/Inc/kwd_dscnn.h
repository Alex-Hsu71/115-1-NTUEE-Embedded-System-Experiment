/* DS-CNN keyword detector internals exposed for host tests and budgeting. */
#ifndef KWD_DSCNN_H
#define KWD_DSCNN_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Arena bytes kwd_init() needs (activations + im2col scratch). */
size_t kwd_arena_required(void);

/* One forward pass without softmax or fake-event override; requires a
 * successful kwd_init(). in: 49 x 10 q7 features, out: 12 q7 logits. */
void kwd_dscnn_run_raw(const int8_t *in, int8_t out[12]);

#ifdef __cplusplus
}
#endif

#endif /* KWD_DSCNN_H */
