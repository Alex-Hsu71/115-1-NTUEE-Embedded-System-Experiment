/* Board tilt from the accelerometer's gravity reading (pure math, host-testable).
 * At rest an accelerometer reads +1 g along the board axis that points up. */
#ifndef TILT_H
#define TILT_H

typedef struct {
  float axis_deg[3];   /* angle between board axis +X/+Y/+Z and straight up, 0..180 */
  int   vertical_axis; /* board axis closest to vertical (0 = X, 1 = Y, 2 = Z)      */
  int   up_sign;       /* +1: that axis points up, -1: it points down               */
  float tilt_deg;      /* how far that axis is off vertical, 0..90                  */
  float lean_deg[3];   /* elevation of each other axis above horizontal (+ = tipped
                          up); 0 for vertical_axis. Small tilts split into these two. */
  float g_norm;        /* |a| in g; a reading far from 1 g means the board moved    */
} tilt_t;

/* a: acceleration in g on the board axes. Returns 0, or -1 when |a| is outside
 * 0.8..1.2 g (board moving or sensor fault). */
int tilt_from_accel(const float a[3], tilt_t *out);

#endif /* TILT_H */
