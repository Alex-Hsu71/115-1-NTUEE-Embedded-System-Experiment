#include "stats.h"

void stage_stat_reset(stage_stat_t *s)
{
  s->n = 0;
  s->min = UINT32_MAX;
  s->max = 0;
  s->sum = 0;
}

void stage_stat_add(stage_stat_t *s, uint32_t cycles)
{
  s->n++;
  s->sum += cycles;
  if (cycles < s->min) s->min = cycles;
  if (cycles > s->max) s->max = cycles;
}

uint32_t stage_stat_avg(const stage_stat_t *s)
{
  return s->n ? (uint32_t)(s->sum / s->n) : 0u;
}
