/* Board tilt from gravity: see tilt.h. */
#include "tilt.h"

#include <math.h>

#define RAD2DEG (180.0f / 3.14159265f)

int tilt_from_accel(const float a[3], tilt_t *out)
{
  float n = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
  out->g_norm = n;
  if (n < 0.8f || n > 1.2f) return -1;

  int v = 0;
  for (int i = 1; i < 3; i++)
    if (fabsf(a[i]) > fabsf(a[v])) v = i;
  out->vertical_axis = v;
  out->up_sign = a[v] >= 0.0f ? 1 : -1;
  out->tilt_deg = acosf(fminf(1.0f, fabsf(a[v]) / n)) * RAD2DEG;

  for (int i = 0; i < 3; i++) {
    float u = fmaxf(-1.0f, fminf(1.0f, a[i] / n));
    out->axis_deg[i] = acosf(u) * RAD2DEG;
    out->lean_deg[i] = i == v ? 0.0f : asinf(u) * RAD2DEG;
  }
  return 0;
}
