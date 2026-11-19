/* Host fake for perf.h: every perf_cycles() call advances a virtual clock. */
#include "perf.h"

uint32_t perf_fake_step = 1000u;
static uint32_t now;

void perf_init(void) { now = 0; }

uint32_t perf_cycles(void)
{
  now += perf_fake_step;
  return now;
}
