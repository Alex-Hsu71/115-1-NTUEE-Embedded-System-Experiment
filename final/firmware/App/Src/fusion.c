/* Score smoothing + direction vote (spec 5.3 "event_fusion"). */
#include "fusion.h"

#include <math.h>
#include <string.h>

#include "app_config.h"

static int8_t   history[AVG_WINDOW_LEN][KWD_N_CLASSES];
static int      hist_pos;
static int      have_event;
static uint32_t last_event_ms;
static uint8_t  next_seq;

void fusion_init(void)
{
  memset(history, 0, sizeof history);
  hist_pos = 0;
  have_event = 0;
  last_event_ms = 0;
  next_seq = 0;
}

direction_t fusion_vote(const doa_frame_t *frames, int n, uint8_t *confidence)
{
  float w_left = 0.0f, w_right = 0.0f;
  int votes = 0;

  for (int i = 0; i < n; i++) {
    const doa_frame_t *f = &frames[i];
    if (!f->valid) continue;
    float w = powf(10.0f, f->energy_db / 10.0f);
    if (f->tdoa_us > DOA_SIDE_THRESH_US) { w_left += w; votes++; }
    else if (f->tdoa_us < -DOA_SIDE_THRESH_US) { w_right += w; votes++; }
  }

  float total = w_left + w_right;
  float share = total > 0.0f ? (w_left > w_right ? w_left : w_right) / total : 0.0f;
  *confidence = (uint8_t)(share * 100.0f + 0.5f);

  if (votes < FUSION_MIN_FRAMES || share < FUSION_AGREE_RATIO) return DIR_UNCERTAIN;
  return w_left > w_right ? DIR_LEFT : DIR_RIGHT;
}

static float tdoa_to_deg(float tdoa_us)
{
  float s = tdoa_us / DOA_TDOA_ENDFIRE_US;
  if (s > 1.0f) s = 1.0f;
  if (s < -1.0f) s = -1.0f;
  return -asinf(s) * 57.2957795f;          /* tdoa > 0 = left = negative angle */
}

static int16_t round_deg(float d)
{
  return (int16_t)(d < 0.0f ? d - 0.5f : d + 0.5f);
}

static float wrap180(float d)
{
  while (d > 180.0f) d -= 360.0f;
  while (d <= -180.0f) d += 360.0f;
  return d;
}

/* Weighted percentiles pct[0..2] of the ascending values v[0..m-1]. */
static void weighted_pct(const float *v, const float *w, int m, float total, const float pct[3],
                         float out[3])
{
  for (int k = 0; k < 3; k++) {
    float target = pct[k] * total * 0.99999f, cum = 0.0f;
    int i = 0;
    while (i < m - 1 && (cum += w[i]) < target) i++;
    out[k] = v[i];
  }
}

int fusion_cone(const doa_frame_t *frames, int n, doa_cone_t *cone)
{
  static float ang[DOA_RING_LEN], w[DOA_RING_LEN];
  int m = 0;
  float total = 0.0f;

  cone->center_deg = cone->left_deg = cone->right_deg = FUSION_ANGLE_UNKNOWN;
  for (int i = 0; i < n && m < (int)DOA_RING_LEN; i++) {
    if (!frames[i].valid) continue;
    float a = tdoa_to_deg(frames[i].tdoa_us);
    float wt = powf(10.0f, frames[i].energy_db / 10.0f);
    int j = m++;                                 /* insertion sort by angle */
    while (j > 0 && ang[j - 1] > a) { ang[j] = ang[j - 1]; w[j] = w[j - 1]; j--; }
    ang[j] = a;
    w[j] = wt;
    total += wt;
  }
  if (m < FUSION_MIN_FRAMES || total <= 0.0f) return 0;

  /* angle ascends left -> right; weighted percentiles of the angle */
  const float pct[3] = { 1.0f - FUSION_CONE_HI_PCT, 0.5f, 1.0f - FUSION_CONE_LO_PCT };
  float out[3];
  weighted_pct(ang, w, m, total, pct, out);
  if (out[2] - out[0] > (float)FUSION_CONE_MAX_DEG) return 0;

  cone->left_deg = round_deg(out[0]);
  cone->center_deg = round_deg(out[1]);
  cone->right_deg = round_deg(out[2]);
  return 1;
}

static float tdoa_to_sin(float tdoa_us)
{
  float s = tdoa_us / DOA_TDOA_ENDFIRE_US;
  return s > 1.0f ? 1.0f : s < -1.0f ? -1.0f : s;
}

int fusion_pair(const doa_frame_t *a, int na, const doa_frame_t *b, int nb, uint32_t tol_ms,
                doa_pair_t *out, int max)
{
  static uint8_t used[DOA_RING_LEN];
  int m = 0;
  if (nb > (int)DOA_RING_LEN) nb = (int)DOA_RING_LEN;
  memset(used, 0, sizeof used);

  for (int i = 0; i < na && m < max; i++) {
    if (!a[i].valid) continue;
    int best = -1;
    uint32_t best_dt = 0;
    for (int j = 0; j < nb; j++) {
      if (!b[j].valid || used[j]) continue;
      uint32_t dt = a[i].t_ms > b[j].t_ms ? a[i].t_ms - b[j].t_ms : b[j].t_ms - a[i].t_ms;
      if (best < 0 || dt < best_dt) { best = j; best_dt = dt; }
    }
    if (best < 0 || best_dt > tol_ms) continue;
    used[best] = 1;
    out[m].s_a = tdoa_to_sin(a[i].tdoa_us);
    out[m].s_b = tdoa_to_sin(b[best].tdoa_us);
    out[m].w = sqrtf(powf(10.0f, a[i].energy_db / 10.0f) * powf(10.0f, b[best].energy_db / 10.0f));
    m++;
  }
  return m;
}

int fusion_cone360(const doa_pair_t *pairs, int n, int b_front_sign, doa_cone_t *cone)
{
  static float th[DOA_RING_LEN], d[DOA_RING_LEN], w[DOA_RING_LEN], wd[DOA_RING_LEN];
  int m = 0;
  float total = 0.0f, sx = 0.0f, sy = 0.0f;

  cone->center_deg = cone->left_deg = cone->right_deg = FUSION_ANGLE_UNKNOWN;
  for (int i = 0; i < n && m < (int)DOA_RING_LEN; i++) {
    float r = -pairs[i].s_a, f = (float)b_front_sign * pairs[i].s_b;
    if (!isfinite(r) || !isfinite(f) || !isfinite(pairs[i].w) || !(pairs[i].w > 0.0f)) continue;
    if (hypotf(r, f) < FUSION_MIN_HORIZ) continue;
    float t = atan2f(r, f);
    th[m] = t * 57.2957795f;
    w[m] = pairs[i].w;
    sx += w[m] * cosf(t);
    sy += w[m] * sinf(t);
    total += w[m];
    m++;
  }
  if (m < FUSION_MIN_FRAMES || total <= 0.0f) return 0;

  float mean = atan2f(sy, sx) * 57.2957795f;
  for (int i = 0; i < m; i++) {                  /* offsets from the mean, insertion sorted */
    float v = wrap180(th[i] - mean);
    int j = i;
    while (j > 0 && d[j - 1] > v) { d[j] = d[j - 1]; wd[j] = wd[j - 1]; j--; }
    d[j] = v;
    wd[j] = w[i];
  }
  const float pct[3] = { FUSION_CONE_LO_PCT, 0.5f, FUSION_CONE_HI_PCT };
  float out[3];
  weighted_pct(d, wd, m, total, pct, out);
  if (out[2] - out[0] > (float)FUSION_CONE_MAX_DEG) return 0;

  cone->left_deg = round_deg(wrap180(mean + out[0]));
  cone->center_deg = round_deg(wrap180(mean + out[1]));
  cone->right_deg = round_deg(wrap180(mean + out[2]));
  return 1;
}

int fusion_on_scores(const int8_t *scores, int n_classes, uint32_t t_ms,
                     const doa_frame_t *frames, int n_frames,
                     const doa_frame_t *b_frames, int n_b, int link_up, kw_event_t *ev)
{
  int nc = n_classes < KWD_N_CLASSES ? n_classes : KWD_N_CLASSES;

  for (int c = 0; c < KWD_N_CLASSES; c++) history[hist_pos][c] = c < nc ? scores[c] : -128;
  hist_pos = (hist_pos + 1) % AVG_WINDOW_LEN;

  /* average over the last AVG_WINDOW_LEN results (zeros before the first) */
  int top = 0;
  int top_avg = -1000;
  for (int c = 0; c < nc; c++) {
    int sum = 0;
    for (int h = 0; h < AVG_WINDOW_LEN; h++) sum += history[h][c];
    int avg = sum / AVG_WINDOW_LEN;
    if (avg > top_avg) { top_avg = avg; top = c; }
  }

  if (top != KWD_TARGET_CLASS || top_avg < HIT_THRESHOLD_Q7) return 0;
  if (have_event && (uint32_t)(t_ms - last_event_ms) < COOLDOWN_MS) return 0;

  /* only frames inside (t_ms - FUSION_WINDOW_MS, t_ms] vote */
  static doa_frame_t window[DOA_RING_LEN];
  int m = 0;
  for (int i = 0; i < n_frames && m < (int)DOA_RING_LEN; i++) {
    if (frames[i].t_ms + FUSION_WINDOW_MS > t_ms && frames[i].t_ms <= t_ms) window[m++] = frames[i];
  }

  static doa_frame_t bwin[DOA_RING_LEN];
  int mb = 0;
  for (int i = 0; link_up && i < n_b && mb < (int)DOA_RING_LEN; i++) {
    if (b_frames[i].t_ms + FUSION_WINDOW_MS > t_ms && b_frames[i].t_ms <= t_ms) bwin[mb++] = b_frames[i];
  }

  ev->seq = next_seq++;
  /* confidence: the side vote's agreement; direction: the cone centre, so the
   * two never contradict (the vote ignores the +-DOA_SIDE_THRESH_US band). */
  (void)fusion_vote(window, m, &ev->confidence);
  doa_cone_t cone;
  static doa_pair_t pairs[DOA_RING_LEN];
  int np = mb ? fusion_pair(window, m, bwin, mb, LINK_PAIR_TOL_MS, pairs, (int)DOA_RING_LEN) : 0;
  if (np && fusion_cone360(pairs, np, B_FRONT_SIGN, &cone)) {
    ev->mode = EVENT_MODE_360;
    if (cone.center_deg >= -170 && cone.center_deg <= -FUSION_DIR_MIN_DEG) ev->dir = DIR_LEFT;
    else if (cone.center_deg >= FUSION_DIR_MIN_DEG && cone.center_deg <= 170) ev->dir = DIR_RIGHT;
    else ev->dir = DIR_UNCERTAIN;                 /* straight front or back */
  } else {
    ev->mode = EVENT_MODE_MIRRORED;
    if (!fusion_cone(window, m, &cone)) ev->dir = DIR_UNCERTAIN;
    else if (cone.center_deg <= -FUSION_DIR_MIN_DEG) ev->dir = DIR_LEFT;
    else if (cone.center_deg >= FUSION_DIR_MIN_DEG) ev->dir = DIR_RIGHT;
    else ev->dir = DIR_UNCERTAIN;                 /* straight front or back */
  }
  ev->angle_deg = cone.center_deg;
  ev->angle_left_deg = cone.left_deg;
  ev->angle_right_deg = cone.right_deg;
  ev->keyword_id = (uint8_t)KWD_TARGET_CLASS;
  have_event = 1;
  last_event_ms = t_ms;
  return 1;
}
