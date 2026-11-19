/* Cycle counter helpers (DWT CYCCNT on target, fake on host tests). */
#ifndef PERF_H
#define PERF_H

#include <stdint.h>

#define CPU_HZ 120000000u

void     perf_init(void);
uint32_t perf_cycles(void);

static inline uint32_t perf_us_to_cycles(uint32_t us)
{
  return us * (CPU_HZ / 1000000u);
}

static inline uint32_t perf_cycles_to_us(uint32_t c)
{
  return c / (CPU_HZ / 1000000u);
}

#endif /* PERF_H */
