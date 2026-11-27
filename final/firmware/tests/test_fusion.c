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

/* ---- direction cone ---------------------------------------------------- */

static void test_cone_half_endfire_left(void)
{
  TEST_BEGIN("cone_half_endfire_left");
  doa_cone_t c;
  int n = fill(2000, 10, 0.5f * DOA_TDOA_ENDFIRE_US, 1);
  CHECK(fusion_cone(frames, n, &c) == 1);
  CHECK(c.center_deg == -30 && c.left_deg == -30 && c.right_deg == -30);
}

static void test_cone_broadside(void)
{
  TEST_BEGIN("cone_broadside");
  doa_cone_t c;
  int n = fill(2000, 10, 0.0f, 1);
  CHECK(fusion_cone(frames, n, &c) == 1);
  CHECK(c.center_deg == 0 && c.left_deg == 0 && c.right_deg == 0);
}

static void test_cone_clamps_beyond_endfire(void)
{
  TEST_BEGIN("cone_clamps_beyond_endfire");
  doa_cone_t c;
  int n = fill(2000, 10, -1.5f * DOA_TDOA_ENDFIRE_US, 1);
  CHECK(fusion_cone(frames, n, &c) == 1);
  CHECK(c.center_deg == 90 && c.left_deg == 90 && c.right_deg == 90);
}

static void test_cone_percentile_edges(void)
{
  TEST_BEGIN("cone_percentile_edges");
  doa_cone_t c;
  int n = fill(2000, 10, 0.0f, 1);
  frames[3].tdoa_us = -DOA_TDOA_ENDFIRE_US;      /* 2 of 10 frames fully right */
  frames[7].tdoa_us = -DOA_TDOA_ENDFIRE_US;
  CHECK(fusion_cone(frames, n, &c) == 1);
  CHECK(c.center_deg == 0 && c.left_deg == 0 && c.right_deg == 90);
}

static void test_cone_energy_weighted(void)
{
  TEST_BEGIN("cone_energy_weighted");
  doa_cone_t c;
  int n = fill(2000, 10, 0.0f, 1);
  frames[0].tdoa_us = frames[1].tdoa_us = 0.5f * DOA_TDOA_ENDFIRE_US;
  frames[0].energy_db = frames[1].energy_db = -20.0f;   /* 100x the others */
  CHECK(fusion_cone(frames, n, &c) == 1);
  CHECK(c.center_deg == -30);
}

static void test_cone_too_few_frames_unknown(void)
{
  TEST_BEGIN("cone_too_few_frames_unknown");
  doa_cone_t c;
  int n = fill(2000, 10, 10.0f, 0);
  frames[0].valid = frames[1].valid = 1;
  CHECK(fusion_cone(frames, n, &c) == 0);
  CHECK(c.center_deg == FUSION_ANGLE_UNKNOWN && c.left_deg == FUSION_ANGLE_UNKNOWN &&
        c.right_deg == FUSION_ANGLE_UNKNOWN);
  CHECK(fusion_cone(frames, 0, &c) == 0);
}

static void test_cone_too_wide_unknown(void)
{
  TEST_BEGIN("cone_too_wide_unknown");
  doa_cone_t c;
  int n = fill(2000, 10, DOA_TDOA_ENDFIRE_US, 1);
  for (int i = 0; i < 5; i++) frames[i].tdoa_us = -DOA_TDOA_ENDFIRE_US;
  CHECK(fusion_cone(frames, n, &c) == 0);
  CHECK(c.center_deg == FUSION_ANGLE_UNKNOWN);
}

static void test_event_carries_cone(void)
{
  TEST_BEGIN("event_carries_cone");
  fusion_init();
  kw_event_t ev;
  int n = fill(5000, 40, 0.5f * DOA_TDOA_ENDFIRE_US, 1);
  int fired = 0;
  for (int k = 0; k < AVG_WINDOW_LEN && !fired; k++) fired = fusion_on_scores(hi, KWD_N_CLASSES, 5000, frames, n, &ev);
  CHECK(fired);
  CHECK(ev.dir == DIR_LEFT);
  CHECK(ev.angle_deg == -30 && ev.angle_left_deg == -30 && ev.angle_right_deg == -30);
}

static kw_event_t fire_event(int n)
{
  kw_event_t ev;
  memset(&ev, 0, sizeof ev);
  fusion_init();
  int fired = 0;
  for (int k = 0; k < AVG_WINDOW_LEN && !fired; k++) fired = fusion_on_scores(hi, KWD_N_CLASSES, 5000, frames, n, &ev);
  CHECK(fired);
  return ev;
}

static void test_event_dir_follows_cone_center(void)
{
  TEST_BEGIN("event_dir_follows_cone_center");
  /* most energy straight ahead, a few frames clearly left: the side vote alone
   * would say LEFT, but the cone centre is ~0 deg -> UNCERTAIN (front/back) */
  int n = fill(5000, 40, 0.0f, 1);
  for (int i = 0; i < 6; i++) frames[i].tdoa_us = 0.8f * DOA_TDOA_ENDFIRE_US;
  uint8_t conf;
  CHECK(fusion_vote(frames, n, &conf) == DIR_LEFT);
  kw_event_t ev = fire_event(n);
  CHECK(ev.angle_deg == 0);
  CHECK(ev.dir == DIR_UNCERTAIN);
}

static void test_event_dir_right_from_cone(void)
{
  TEST_BEGIN("event_dir_right_from_cone");
  int n = fill(5000, 40, -0.5f * DOA_TDOA_ENDFIRE_US, 1);
  kw_event_t ev = fire_event(n);
  CHECK(ev.angle_deg == 30);
  CHECK(ev.dir == DIR_RIGHT);
}

static void test_event_dir_unknown_cone_uncertain(void)
{
  TEST_BEGIN("event_dir_unknown_cone_uncertain");
  int n = fill(5000, 40, DOA_TDOA_ENDFIRE_US, 1);
  for (int i = 0; i < 20; i++) frames[i].tdoa_us = -DOA_TDOA_ENDFIRE_US;   /* 180 deg wide */
  kw_event_t ev = fire_event(n);
  CHECK(ev.angle_deg == FUSION_ANGLE_UNKNOWN);
  CHECK(ev.dir == DIR_UNCERTAIN);
}

/* ---- A/B frame pairing ------------------------------------------------- */
static void test_pair_nearest(void)
{
  TEST_BEGIN("pair_nearest");
  doa_frame_t a[3] = { mk(0, 0, 1), mk(20, 0, 1), mk(40, 0, 1) };
  doa_frame_t b[3] = { mk(3, 0, 1), mk(25, 0, 1), mk(58, 0, 1) };
  doa_pair_t out[8];
  CHECK(fusion_pair(a, 3, b, 3, 20, out, 8) == 3);
  b[2] = mk(61, 0, 1);
  CHECK(fusion_pair(a, 3, b, 3, 20, out, 8) == 2);
}

static void test_pair_skips_invalid(void)
{
  TEST_BEGIN("pair_skips_invalid");
  doa_frame_t a[1] = { mk(20, 0, 1) };
  doa_frame_t b[2] = { mk(22, 0, 0), mk(45, 0, 1) };
  doa_pair_t out[4];
  CHECK(fusion_pair(a, 1, b, 2, 20, out, 4) == 0);
}

static void test_pair_b_used_once(void)
{
  TEST_BEGIN("pair_b_used_once");
  doa_frame_t a[2] = { mk(0, 0, 1), mk(10, 0, 1) };
  doa_frame_t b[1] = { mk(5, 0, 1) };
  doa_pair_t out[4];
  CHECK(fusion_pair(a, 2, b, 1, 20, out, 4) == 1);
}

static void test_pair_values(void)
{
  TEST_BEGIN("pair_values");
  doa_frame_t a = { 100, DOA_TDOA_ENDFIRE_US, 15.0f, -20.0f, 1 };
  doa_frame_t b = { 105, -0.5f * DOA_TDOA_ENDFIRE_US, 15.0f, -20.0f, 1 };
  doa_pair_t out[1];
  CHECK(fusion_pair(&a, 1, &b, 1, 20, out, 1) == 1);
  CHECK_NEAR(out[0].s_a, 1.0, 1e-6);
  CHECK_NEAR(out[0].s_b, -0.5, 1e-6);
  CHECK_NEAR(out[0].w, 0.01, 1e-6);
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
  test_cone_half_endfire_left();
  test_cone_broadside();
  test_cone_clamps_beyond_endfire();
  test_cone_percentile_edges();
  test_cone_energy_weighted();
  test_cone_too_few_frames_unknown();
  test_cone_too_wide_unknown();
  test_event_carries_cone();
  test_event_dir_follows_cone_center();
  test_event_dir_right_from_cone();
  test_event_dir_unknown_cone_uncertain();
  test_pair_nearest();
  test_pair_skips_invalid();
  test_pair_b_used_once();
  test_pair_values();
  TEST_MAIN_END();
}
