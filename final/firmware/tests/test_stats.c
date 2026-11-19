#include "stats.h"
#include "test_util.h"

static void test_stage_stat_min_max_avg(void)
{
  TEST_BEGIN("min_max_avg");
  stage_stat_t s;
  stage_stat_reset(&s);
  stage_stat_add(&s, 5);
  stage_stat_add(&s, 2);
  stage_stat_add(&s, 9);
  CHECK(s.n == 3);
  CHECK(s.min == 2);
  CHECK(s.max == 9);
  CHECK(stage_stat_avg(&s) == 5);
}

static void test_stage_stat_reset(void)
{
  TEST_BEGIN("reset");
  stage_stat_t s;
  stage_stat_reset(&s);
  stage_stat_add(&s, 7);
  stage_stat_reset(&s);
  CHECK(s.n == 0);
  CHECK(stage_stat_avg(&s) == 0);
}

int main(void)
{
  test_stage_stat_min_max_avg();
  test_stage_stat_reset();
  TEST_MAIN_END();
}
