/* Per-stage cycle statistics (min / max / avg). */
#ifndef STATS_H
#define STATS_H

#include <stdint.h>

typedef struct {
  uint32_t n, min, max;
  uint64_t sum;
} stage_stat_t;

void     stage_stat_reset(stage_stat_t *s);
void     stage_stat_add(stage_stat_t *s, uint32_t cycles);
uint32_t stage_stat_avg(const stage_stat_t *s);

#endif /* STATS_H */
