#include <string.h>

#include "app_config.h"
#include "kwd.h"
#include "kwd_stub.h"
#include "perf.h"
#include "test_util.h"

extern uint32_t perf_fake_step;

#define IN_LEN (MFCC_NUM_FRAMES * MFCC_NUM_COEFFS)
static int8_t features[IN_LEN];
static int8_t scores[KWD_N_CLASSES];
static uint8_t arena[4096];

static int argmax(void)
{
  int best = 0;
  for (int i = 1; i < KWD_N_CLASSES; i++)
    if (scores[i] > scores[best]) best = i;
  return best;
}

static void run_once(void)
{
  kwd_run(features, MFCC_NUM_FRAMES, MFCC_NUM_COEFFS, scores, KWD_N_CLASSES);
}

static void test_stub_init_rejects_empty(void)
{
  TEST_BEGIN("init_rejects_empty");
  CHECK(kwd_init(NULL, 0) == -1);
  CHECK(kwd_init(arena, 0) == -1);
  CHECK(kwd_init(arena, sizeof arena) == 0);
}

static void test_stub_touches_only_arena(void)
{
  TEST_BEGIN("touches_only_arena");
  memset(arena, 0xAA, sizeof arena);
  memset(features, 3, sizeof features);
  kwd_stub_set_cpu_us(0);            /* exactly one pass */
  CHECK(kwd_init(arena, 2048) == 0);
  run_once();
  CHECK(arena[0] != 0xAA);
  CHECK(arena[1024] != 0xAA);
  CHECK(arena[2047] != 0xAA);
  CHECK(arena[2048] == 0xAA);
  CHECK(arena[4095] == 0xAA);
}

static void test_stub_burns_cpu(void)
{
  TEST_BEGIN("burns_cpu");
  kwd_init(arena, sizeof arena);
  kwd_stub_set_cpu_us(100);
  uint32_t before = perf_cycles();
  run_once();
  uint32_t after = perf_cycles();
  CHECK(after - before >= perf_us_to_cycles(100));
}

static void test_stub_trigger_hits(void)
{
  TEST_BEGIN("trigger_hits");
  kwd_init(arena, sizeof arena);
  kwd_stub_set_cpu_us(0);
  run_once();
  CHECK(argmax() != KWD_TARGET_CLASS);
  kwd_stub_trigger();
  for (int i = 0; i < KWD_STUB_HIT_RUNS; i++) {
    run_once();
    CHECK(argmax() == KWD_TARGET_CLASS);
    CHECK(scores[KWD_TARGET_CLASS] >= 120);
  }
  run_once();
  CHECK(argmax() != KWD_TARGET_CLASS);
}

int main(void)
{
  perf_fake_step = 1000u;
  test_stub_init_rejects_empty();
  test_stub_touches_only_arena();
  test_stub_burns_cpu();
  test_stub_trigger_hits();
  TEST_MAIN_END();
}
