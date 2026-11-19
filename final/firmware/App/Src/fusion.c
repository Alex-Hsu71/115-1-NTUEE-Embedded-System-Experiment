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

int fusion_on_scores(const int8_t *scores, int n_classes, uint32_t t_ms,
                     const doa_frame_t *frames, int n_frames, kw_event_t *ev)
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

  ev->seq = next_seq++;
  ev->dir = fusion_vote(window, m, &ev->confidence);
  ev->keyword_id = (uint8_t)KWD_TARGET_CLASS;
  have_event = 1;
  last_event_ms = t_ms;
  return 1;
}
