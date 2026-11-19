#include "perf.h"
#include "stm32l4xx.h"

void perf_init(void)
{
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

uint32_t perf_cycles(void)
{
  return DWT->CYCCNT;
}
