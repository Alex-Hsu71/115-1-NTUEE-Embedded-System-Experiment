/* Board B -> board A DOA link over UART4 (spec 2026-11-27-dual-board-360-doa-design.md).
 * Frame, 16 bytes, little endian:
 *   0-1  sync 0xA5 0x5A
 *   2    seq u8
 *   3    flags (bit0 valid)
 *   4-7  tdoa_us float
 *   8-9  confidence x100 u16 (saturating)
 *   10-11 energy_db x100 int16 (saturating)
 *   12-14 B's t_ms, low 24 bits (diagnostics only)
 *   15   CRC-8 (poly 0x07, init 0) over bytes 2-14
 * Pure code: no HAL, host tested. */
#ifndef LINK_H
#define LINK_H

#include <stdint.h>

#include "doa.h"

#define LINK_FRAME_LEN 16u
#define LINK_SYNC0     0xA5u
#define LINK_SYNC1     0x5Au

typedef struct {
  uint8_t  seq;
  uint8_t  valid;
  float    tdoa_us;
  float    confidence;
  float    energy_db;
  uint32_t b_t_ms;           /* low 24 bits of B's t_ms */
} link_rx_t;

typedef struct {
  uint8_t  state;
  uint8_t  pos;
  uint8_t  buf[LINK_FRAME_LEN];
  int      have_seq;
  uint8_t  last_seq;
  uint32_t ok, crc_err, seq_gap;
  uint32_t bad;              /* CRC passed but payload implausible (dropped) */
} link_parser_t;

uint8_t link_crc8(const uint8_t *p, int n);
void link_encode(const doa_frame_t *f, uint8_t seq, uint8_t out[LINK_FRAME_LEN]);
void link_parser_init(link_parser_t *p);

/* Feeds one received byte. Returns 1 when out holds a good frame. Frames that
 * pass the CRC by chance but carry unknown flag bits or a non-finite or
 * implausible tdoa (|tdoa| > LINK_MAX_TDOA_US) are dropped and counted in bad. */
int link_parser_feed(link_parser_t *p, uint8_t byte, link_rx_t *out);

/* 1 if a good frame arrived less than LINK_TIMEOUT_MS before now_ms (wrap safe). */
int link_is_up(uint32_t now_ms, uint32_t last_rx_ms, int ever_rx);

#endif /* LINK_H */
