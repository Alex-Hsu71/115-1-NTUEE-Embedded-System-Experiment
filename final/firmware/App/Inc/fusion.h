/* Event fusion: smooth KWD scores, and on a hit vote the direction from the
 * DOA frames of the last FUSION_WINDOW_MS (spec 5.3 "event_fusion"). */
#ifndef FUSION_H
#define FUSION_H

#include <stdint.h>

#include "doa.h"

typedef enum { DIR_LEFT = 0, DIR_RIGHT = 1, DIR_UNCERTAIN = 2 } direction_t;

/* Angles are degrees from broadside (perpendicular to the mic axis), negative
 * = left, positive = right. Two mics cannot tell front from back, so every
 * angle stands for itself and its front/back mirror image. */
#define FUSION_ANGLE_UNKNOWN INT16_MIN

#define EVENT_MODE_MIRRORED 0u   /* single board: angle from broadside, front/back mirrored */
#define EVENT_MODE_360      1u   /* two boards: bearing, 0 front, +90 right, +-180 back   */

typedef struct {
  int16_t center_deg;  /* energy-weighted median                                  */
  int16_t left_deg;    /* left / counter-clockwise edge                          */
  int16_t right_deg;   /* right / clockwise edge (360: may be < left across 180) */
} doa_cone_t;

typedef struct {
  uint8_t     seq;
  direction_t dir;          /* from the cone centre: <= -FUSION_DIR_MIN_DEG L, >= + R, else
                               (or angle unknown) U */
  uint8_t     confidence;   /* 0..100: winning side's share of the vote weight */
  uint8_t     keyword_id;
  int16_t     angle_deg;        /* cone center, or FUSION_ANGLE_UNKNOWN */
  int16_t     angle_left_deg;   /* cone left edge                        */
  int16_t     angle_right_deg;  /* cone right edge                       */
  uint8_t     mode;             /* EVENT_MODE_MIRRORED or EVENT_MODE_360  */
} kw_event_t;

void fusion_init(void);

/* Energy-weighted vote over valid frames: tdoa > +DOA_SIDE_THRESH_US votes
 * LEFT, < -DOA_SIDE_THRESH_US votes RIGHT. UNCERTAIN if fewer than
 * FUSION_MIN_FRAMES votes or the winner's share is below FUSION_AGREE_RATIO. */
direction_t fusion_vote(const doa_frame_t *frames, int n, uint8_t *confidence);

/* Direction cone over the valid frames, energy-weighted. Returns 0 and sets
 * all three angles to FUSION_ANGLE_UNKNOWN with fewer than FUSION_MIN_FRAMES
 * valid frames or a cone wider than FUSION_CONE_MAX_DEG. */
int fusion_cone(const doa_frame_t *frames, int n, doa_cone_t *cone);

/* One board A frame paired with one board B frame. s_* = clamped
 * tdoa / DOA_TDOA_ENDFIRE_US (sine of the angle from that board's broadside). */
typedef struct {
  float s_a, s_b;
  float w;             /* sqrt(energy_A * energy_B), linear power */
} doa_pair_t;

/* Pairs each valid A frame with the valid B frame of nearest t_ms, if within
 * tol_ms; each B frame is used at most once. B frames carry A's audio time of
 * reception. Returns the number of pairs written (<= max). */
int fusion_pair(const doa_frame_t *a, int na, const doa_frame_t *b, int nb, uint32_t tol_ms,
                doa_pair_t *out, int max);

/* 360 bearing cone from A/B pairs: r = -s_a, f = b_front_sign * s_b,
 * theta = atan2(r, f). Pairs with hypot(r, f) < FUSION_MIN_HORIZ are dropped.
 * Weighted 10/50/90 percentiles around the weighted circular mean. Returns 0
 * (angles UNKNOWN) with fewer than FUSION_MIN_FRAMES usable pairs or a cone
 * wider than FUSION_CONE_MAX_DEG. */
int fusion_cone360(const doa_pair_t *pairs, int n, int b_front_sign, doa_cone_t *cone);

/* Feeds one inference result at audio time t_ms. frames (board A) and b_frames
 * (board B, stamped with A's audio time) may include frames older than the
 * window; only t_ms - FUSION_WINDOW_MS < frame.t_ms <= t_ms count. With
 * link_up and enough pairs the event is EVENT_MODE_360, else the single-board
 * mirrored cone. Returns 1 and fills ev when a keyword event fires. */
int fusion_on_scores(const int8_t *scores, int n_classes, uint32_t t_ms,
                     const doa_frame_t *frames, int n_frames,
                     const doa_frame_t *b_frames, int n_b, int link_up, kw_event_t *ev);

#endif /* FUSION_H */
