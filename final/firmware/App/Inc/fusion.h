/* Event fusion: smooth KWD scores, and on a hit vote the direction from the
 * DOA frames of the last FUSION_WINDOW_MS (spec 5.3 "event_fusion"). */
#ifndef FUSION_H
#define FUSION_H

#include <stdint.h>

#include "doa.h"

typedef enum { DIR_LEFT = 0, DIR_RIGHT = 1, DIR_UNCERTAIN = 2 } direction_t;

typedef struct {
  uint8_t     seq;
  direction_t dir;
  uint8_t     confidence;   /* 0..100: winning side's share of the vote weight */
  uint8_t     keyword_id;
} kw_event_t;

void fusion_init(void);

/* Energy-weighted vote over valid frames: tdoa > +DOA_SIDE_THRESH_US votes
 * LEFT, < -DOA_SIDE_THRESH_US votes RIGHT. UNCERTAIN if fewer than
 * FUSION_MIN_FRAMES votes or the winner's share is below FUSION_AGREE_RATIO. */
direction_t fusion_vote(const doa_frame_t *frames, int n, uint8_t *confidence);

/* Feeds one inference result at audio time t_ms. frames may include frames
 * older than the window; only t_ms - FUSION_WINDOW_MS < frame.t_ms count.
 * Returns 1 and fills ev when a keyword event fires. */
int fusion_on_scores(const int8_t *scores, int n_classes, uint32_t t_ms,
                     const doa_frame_t *frames, int n_frames, kw_event_t *ev);

#endif /* FUSION_H */
