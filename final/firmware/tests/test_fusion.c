#include <string.h>

#include "app_config.h"
#include "fusion.h"
#include "test_util.h"

static doa_frame_t frames[100];
static int8_t hi[KWD_N_CLASSES], lo[KWD_N_CLASSES], other[KWD_N_CLASSES];

static void set_scores(void)
{
  for (int i = 0; i < KWD_N_CLASSES; i++) hi[i] = lo[i] = other[i] = -100;
  hi[KWD_TARGET_CLASS] = 120;     /* keyword */
  lo[0] = 120;                    /* silence */
  other[KWD_TARGET_CLASS == 3 ? 4 : 3] = 120;   /* some other word */
}

static doa_frame_t mk(uint32_t t_ms, float tdoa_us, uint8_t valid)
{
  doa_frame_t f = { t_ms, tdoa_us, 15.0f, -40.0f, valid };
  return f;
}

/* n frames 20 ms apart ending just before t_end, all with the same tdoa */
static int fill(uint32_t t_end, int n, float tdoa, uint8_t valid)
{
  for (int i = 0; i < n; i++) frames[i] = mk(t_end - (uint32_t)(n - i) * 20u, tdoa, valid);
  return n;
}

static void test_fusion_left(void)
{
  TEST_BEGIN("left");
  uint8_t conf;
  int n = fill(2000, 10, 30.0f, 1);
  CHECK(fusion_vote(frames, n, &conf) == DIR_LEFT);
  CHECK(conf >= 90);
}

static void test_fusion_right(void)
{
  TEST_BEGIN("right");
  uint8_t conf;
  int n = fill(2000, 10, -30.0f, 1);
  CHECK(fusion_vote(frames, n, &conf) == DIR_RIGHT);
}

static void test_fusion_split_uncertain(void)
{
  TEST_BEGIN("split_uncertain");
  uint8_t conf;
  int n = fill(2000, 10, 30.0f, 1);
  for (int i = 0; i < 5; i++) frames[i].tdoa_us = -30.0f;
  CHECK(fusion_vote(frames, n, &conf) == DIR_UNCERTAIN);
}

static void test_fusion_no_valid_frames_uncertain(void)
{
  TEST_BEGIN("no_valid_frames_uncertain");
  uint8_t conf;
  int n = fill(2000, 10, 30.0f, 0);
  CHECK(fusion_vote(frames, n, &conf) == DIR_UNCERTAIN);
  CHECK(fusion_vote(frames, 0, &conf) == DIR_UNCERTAIN);
}

static void test_fusion_front_uncertain(void)
{
  TEST_BEGIN("front_uncertain");
  uint8_t conf;
  int n = fill(2000, 10, 0.0f, 1);
  for (int i = 0; i < n; i++) frames[i].tdoa_us = (float)(i % 11) - 5.0f;   /* -5..+5 */
  CHECK(fusion_vote(frames, n, &conf) == DIR_UNCERTAIN);
}

static void test_fusion_window_ignores_old(void)
{
  TEST_BEGIN("window_ignores_old");
  fusion_init();
  int n = 0;
  for (uint32_t t = 0; t <= 400; t += 20) frames[n++] = mk(t, 30.0f, 1);      /* old: left  */
  for (uint32_t t = 1200; t <= 2000; t += 20) frames[n++] = mk(t, -30.0f, 1); /* recent: right */
  kw_event_t ev;
  int fired = 0;
  for (int k = 0; k < 3; k++) fired |= fusion_on_scores(hi, KWD_N_CLASSES, 2000, frames, n, &ev);
  CHECK(fired);
  CHECK(ev.dir == DIR_RIGHT);
}

static void test_fusion_needs_average(void)
{
  TEST_BEGIN("needs_average");
  fusion_init();
  kw_event_t ev;
  int n = fill(1000, 10, 30.0f, 1);
  int fired = fusion_on_scores(hi, KWD_N_CLASSES, 1000, frames, n, &ev);
  fired |= fusion_on_scores(lo, KWD_N_CLASSES, 1040, frames, n, &ev);
  fired |= fusion_on_scores(lo, KWD_N_CLASSES, 1080, frames, n, &ev);
  CHECK(!fired);
}

static void test_fusion_cooldown(void)
{
  TEST_BEGIN("cooldown");
  fusion_init();
  kw_event_t ev;
  int n = fill(1000, 10, 30.0f, 1);
  int events = 0;
  uint32_t t = 1000;
  for (int k = 0; k < 3; k++, t += 40)
    if (fusion_on_scores(hi, KWD_N_CLASSES, t, frames, n, &ev)) events++;
  CHECK(events == 1);
  CHECK(ev.seq == 0);
  uint32_t first_event_t = t - 40;
  for (; t < first_event_t + 1000; t += 40)          /* still high, inside cooldown */
    if (fusion_on_scores(hi, KWD_N_CLASSES, t, frames, n, &ev)) events++;
  CHECK(events == 1);
  t = first_event_t + COOLDOWN_MS;
  int later = 0;
  for (int k = 0; k < 3; k++, t += 40)
    if (fusion_on_scores(hi, KWD_N_CLASSES, t, frames, n, &ev)) later++;
  CHECK(later == 1);
  CHECK(ev.seq == 1);
}

static void test_fusion_wrong_top_class(void)
{
  TEST_BEGIN("wrong_top_class");
  fusion_init();
  kw_event_t ev;
  int n = fill(1000, 10, 30.0f, 1);
  int fired = 0;
  for (int k = 0; k < 5; k++) fired |= fusion_on_scores(other, KWD_N_CLASSES, 1000u + 40u * k, frames, n, &ev);
  CHECK(!fired);
}

int main(void)
{
  set_scores();
  test_fusion_left();
  test_fusion_right();
  test_fusion_split_uncertain();
  test_fusion_no_valid_frames_uncertain();
  test_fusion_front_uncertain();
  test_fusion_window_ignores_old();
  test_fusion_needs_average();
  test_fusion_cooldown();
  test_fusion_wrong_top_class();
  TEST_MAIN_END();
}
