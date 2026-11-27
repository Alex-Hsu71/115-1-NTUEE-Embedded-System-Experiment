#include <math.h>

#include "test_util.h"
#include "tilt.h"

static tilt_t t;

static void test_flat_board(void)
{
  TEST_BEGIN("flat");
  const float a[3] = {0.0f, 0.0f, 1.0f};          /* lying flat, components up */
  CHECK(tilt_from_accel(a, &t) == 0);
  CHECK(t.vertical_axis == 2);
  CHECK_NEAR(t.tilt_deg, 0.0, 1e-3);
  CHECK_NEAR(t.axis_deg[0], 90.0, 1e-3);
  CHECK_NEAR(t.axis_deg[2], 0.0, 1e-3);
}

static void test_standing_with_small_lean(void)
{
  TEST_BEGIN("lean");
  /* Standing on its edge, +Y up, tipped 5 deg so +Z rises and 2 deg so +X drops. */
  float d2r = 3.14159265f / 180.0f;
  float ax = -sinf(2.0f * d2r), az = sinf(5.0f * d2r);
  float ay = sqrtf(1.0f - ax * ax - az * az);
  const float a[3] = {ax * 0.98f, ay * 0.98f, az * 0.98f}; /* gain error cancels out */
  CHECK(tilt_from_accel(a, &t) == 0);
  CHECK(t.vertical_axis == 1);
  CHECK(t.up_sign == 1);
  CHECK_NEAR(t.lean_deg[0], -2.0, 0.01);
  CHECK_NEAR(t.lean_deg[2], 5.0, 0.01);
  CHECK_NEAR(t.lean_deg[1], 0.0, 1e-6);
  CHECK_NEAR(t.tilt_deg, acos(ay) / d2r, 0.01);
}

static void test_upside_down_axis(void)
{
  TEST_BEGIN("down");
  const float a[3] = {0.0f, -1.0f, 0.0f};         /* -Y points up */
  CHECK(tilt_from_accel(a, &t) == 0);
  CHECK(t.vertical_axis == 1);
  CHECK(t.up_sign == -1);
  CHECK_NEAR(t.axis_deg[1], 180.0, 1e-3);
  CHECK_NEAR(t.tilt_deg, 0.0, 1e-3);
}

static void test_rejects_motion(void)
{
  TEST_BEGIN("motion");
  const float shaken[3] = {0.0f, 0.0f, 1.5f};
  const float zero[3] = {0.0f, 0.0f, 0.0f};
  CHECK(tilt_from_accel(shaken, &t) == -1);
  CHECK(tilt_from_accel(zero, &t) == -1);
}

int main(void)
{
  test_flat_board();
  test_standing_with_small_lean();
  test_upside_down_axis();
  test_rejects_motion();
  TEST_MAIN_END();
}
