/* Board B -> board A DOA link frame codec (see link.h). */
#include "link.h"

#include <math.h>
#include <string.h>

#include "app_config.h"

enum { ST_WAIT_A5 = 0, ST_WAIT_5A, ST_BODY };

uint8_t link_crc8(const uint8_t *p, int n)
{
  uint8_t crc = 0;
  for (int i = 0; i < n; i++) {
    crc ^= p[i];
    for (int b = 0; b < 8; b++) crc = (uint8_t)((crc & 0x80u) ? ((unsigned)crc << 1) ^ 0x07u : (unsigned)crc << 1);
  }
  return crc;
}

static int32_t sat_round(float v, int32_t lo, int32_t hi)
{
  float r = v < 0.0f ? v - 0.5f : v + 0.5f;
  if (r <= (float)lo) return lo;
  if (r >= (float)hi) return hi;
  return (int32_t)r;
}

void link_encode(const doa_frame_t *f, uint8_t seq, uint8_t out[LINK_FRAME_LEN])
{
  uint32_t tdoa_bits;
  memcpy(&tdoa_bits, &f->tdoa_us, sizeof tdoa_bits);
  uint16_t conf = (uint16_t)sat_round(f->confidence * 100.0f, 0, 65535);
  uint16_t en = (uint16_t)(int16_t)sat_round(f->energy_db * 100.0f, -32768, 32767);

  out[0] = LINK_SYNC0;
  out[1] = LINK_SYNC1;
  out[2] = seq;
  out[3] = f->valid ? 1u : 0u;
  for (int i = 0; i < 4; i++) out[4 + i] = (uint8_t)(tdoa_bits >> (8 * i));
  out[8] = (uint8_t)conf;
  out[9] = (uint8_t)(conf >> 8);
  out[10] = (uint8_t)en;
  out[11] = (uint8_t)(en >> 8);
  out[12] = (uint8_t)f->t_ms;
  out[13] = (uint8_t)(f->t_ms >> 8);
  out[14] = (uint8_t)(f->t_ms >> 16);
  out[15] = link_crc8(&out[2], 13);
}

void link_parser_init(link_parser_t *p)
{
  memset(p, 0, sizeof *p);
}

static void decode(const uint8_t *b, link_rx_t *out)
{
  uint32_t tdoa_bits = 0;
  for (int i = 0; i < 4; i++) tdoa_bits |= (uint32_t)b[4 + i] << (8 * i);
  memcpy(&out->tdoa_us, &tdoa_bits, sizeof tdoa_bits);
  out->seq = b[2];
  out->valid = (uint8_t)(b[3] & 1u);
  out->confidence = (float)(uint16_t)(b[8] | (b[9] << 8)) / 100.0f;
  out->energy_db = (float)(int16_t)(uint16_t)(b[10] | (b[11] << 8)) / 100.0f;
  out->b_t_ms = (uint32_t)b[12] | ((uint32_t)b[13] << 8) | ((uint32_t)b[14] << 16);
}

int link_parser_feed(link_parser_t *p, uint8_t byte, link_rx_t *out)
{
  switch (p->state) {
  case ST_WAIT_A5:
    if (byte == LINK_SYNC0) p->state = ST_WAIT_5A;
    return 0;
  case ST_WAIT_5A:
    if (byte == LINK_SYNC1) {
      p->buf[0] = LINK_SYNC0;
      p->buf[1] = LINK_SYNC1;
      p->pos = 2;
      p->state = ST_BODY;
    } else if (byte != LINK_SYNC0) {
      p->state = ST_WAIT_A5;
    }
    return 0;
  default:
    p->buf[p->pos++] = byte;
    if (p->pos < LINK_FRAME_LEN) return 0;
    p->state = ST_WAIT_A5;
    if (link_crc8(&p->buf[2], 13) != p->buf[15]) {
      p->crc_err++;
      return 0;
    }
    if ((p->buf[3] & ~1u) != 0u) { p->bad++; return 0; }
    decode(p->buf, out);
    if (!isfinite(out->tdoa_us) || fabsf(out->tdoa_us) > LINK_MAX_TDOA_US) { p->bad++; return 0; }
    if (p->have_seq && out->seq != (uint8_t)(p->last_seq + 1u)) p->seq_gap++;
    p->have_seq = 1;
    p->last_seq = out->seq;
    p->ok++;
    return 1;
  }
}

int link_is_up(uint32_t now_ms, uint32_t last_rx_ms, int ever_rx)
{
  return ever_rx && (uint32_t)(now_ms - last_rx_ms) < LINK_TIMEOUT_MS;
}
