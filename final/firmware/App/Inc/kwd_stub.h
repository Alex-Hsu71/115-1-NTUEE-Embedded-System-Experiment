/* Controls that exist only on the stub detector (resource-budget experiments). */
#ifndef KWD_STUB_H
#define KWD_STUB_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* CPU time each kwd_run() burns (at least one full pass over arena + weights). */
void kwd_stub_set_cpu_us(uint32_t cpu_us);

/* Makes the next KWD_STUB_HIT_RUNS runs report KWD_TARGET_CLASS.
 * ISR-safe: only sets a flag. */
void kwd_stub_trigger(void);

#ifdef __cplusplus
}
#endif

#endif /* KWD_STUB_H */
