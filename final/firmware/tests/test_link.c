#include <string.h>

#include "app_config.h"
#include "link.h"
#include "test_util.h"

static doa_frame_t sample_frame(void)
{
  doa_frame_t f = { 123460u, -17.25f, 11.37f, -42.5f, 1 };
  return f;
}

/* Feeds n bytes; returns how many frames came out, last one in *out. */
static int feed_all(link_parser_t *p, const uint8_t *b, int n, link_rx_t *out)
{
  int frames = 0;
  for (int i = 0; i < n; i++) frames += link_parser_feed(p, b[i], out);
  return frames;
}

static void test_roundtrip(void)
{
  TEST_BEGIN("roundtrip");
  doa_frame_t f = sample_frame();
  uint8_t b[LINK_FRAME_LEN];
  link_encode(&f, 9, b);
  CHECK(b[0] == 0xA5 && b[1] == 0x5A);

  link_parser_t p;
  link_parser_init(&p);
  link_rx_t rx;
  memset(&rx, 0, sizeof rx);
  for (int i = 0; i < (int)LINK_FRAME_LEN - 1; i++) CHECK(link_parser_feed(&p, b[i], &rx) == 0);
  CHECK(link_parser_feed(&p, b[LINK_FRAME_LEN - 1], &rx) == 1);
  CHECK(rx.seq == 9);
  CHECK(rx.valid == 1);
  CHECK(rx.tdoa_us == -17.25f);
  CHECK_NEAR(rx.confidence, 11.37, 0.01);
  CHECK_NEAR(rx.energy_db, -42.5, 0.01);
  CHECK(rx.b_t_ms == (123460u & 0xFFFFFFu));
  CHECK(p.ok == 1);
}

static void test_crc_error(void)
{
  TEST_BEGIN("crc_error");
  doa_frame_t f = sample_frame();
  uint8_t b[LINK_FRAME_LEN];
  link_encode(&f, 1, b);
  uint8_t bad[LINK_FRAME_LEN];
  memcpy(bad, b, sizeof bad);
  bad[6] ^= 0x04;

  link_parser_t p;
  link_parser_init(&p);
  link_rx_t rx;
  CHECK(feed_all(&p, bad, LINK_FRAME_LEN, &rx) == 0);
  CHECK(p.crc_err == 1 && p.ok == 0);
  CHECK(feed_all(&p, b, LINK_FRAME_LEN, &rx) == 1);
}

static void test_resync_after_garbage(void)
{
  TEST_BEGIN("resync_after_garbage");
  doa_frame_t f = sample_frame();
  uint8_t b[LINK_FRAME_LEN];
  link_encode(&f, 42, b);
  const uint8_t junk[] = { 0x00, 0xA5, 0x11, 0xA5 };

  link_parser_t p;
  link_parser_init(&p);
  link_rx_t rx;
  memset(&rx, 0, sizeof rx);
  int n = feed_all(&p, junk, (int)sizeof junk, &rx);
  n += feed_all(&p, b, LINK_FRAME_LEN, &rx);
  CHECK(n == 1);
  CHECK(rx.seq == 42 && rx.tdoa_us == -17.25f);
}

static void test_start_mid_frame(void)
{
  TEST_BEGIN("start_mid_frame");
  doa_frame_t f = sample_frame();
  uint8_t b[LINK_FRAME_LEN];
  link_encode(&f, 7, b);

  link_parser_t p;
  link_parser_init(&p);
  link_rx_t rx;
  memset(&rx, 0, sizeof rx);
  int n = feed_all(&p, b + 7, LINK_FRAME_LEN - 7, &rx);
  n += feed_all(&p, b, LINK_FRAME_LEN, &rx);
  CHECK(n == 1);
  CHECK(rx.seq == 7);
}

static void test_seq_gap_and_wrap(void)
{
  TEST_BEGIN("seq_gap_and_wrap");
  doa_frame_t f = sample_frame();
  link_parser_t p;
  link_parser_init(&p);
  link_rx_t rx;
  const uint8_t seqs[] = { 254, 255, 0, 1 };
  uint8_t b[LINK_FRAME_LEN];
  for (unsigned i = 0; i < sizeof seqs; i++) {
    link_encode(&f, seqs[i], b);
    feed_all(&p, b, LINK_FRAME_LEN, &rx);
  }
  CHECK(p.seq_gap == 0 && p.ok == 4);
  link_encode(&f, 5, b);
  feed_all(&p, b, LINK_FRAME_LEN, &rx);
  CHECK(p.seq_gap == 1);
}

static void test_link_is_up(void)
{
  TEST_BEGIN("link_is_up");
  CHECK(link_is_up(1000u, 600u, 1) == 1);
  CHECK(link_is_up(1100u, 600u, 1) == 0);
  CHECK(link_is_up(1000u, 0u, 0) == 0);
  CHECK(link_is_up(100u, 0xFFFFFF00u, 1) == 1);
}

static void test_clamp_ranges(void)
{
  TEST_BEGIN("clamp_ranges");
  doa_frame_t f = { 0u, 1.0f, 900.0f, -400.0f, 0 };
  uint8_t b[LINK_FRAME_LEN];
  link_encode(&f, 3, b);
  link_parser_t p;
  link_parser_init(&p);
  link_rx_t rx;
  CHECK(feed_all(&p, b, LINK_FRAME_LEN, &rx) == 1);
  CHECK_NEAR(rx.confidence, 655.35, 0.01);
  CHECK_NEAR(rx.energy_db, -327.68, 0.01);
  CHECK(rx.valid == 0);
}

/* A frame whose CRC is fixed up after patching the payload. */
static void reseal(uint8_t b[LINK_FRAME_LEN]) { b[15] = link_crc8(&b[2], 13); }

static void test_rejects_bogus_payload(void)
{
  TEST_BEGIN("rejects_bogus_payload");
  doa_frame_t f = sample_frame();
  uint8_t b[LINK_FRAME_LEN];
  link_parser_t p;
  link_rx_t rx;

  link_encode(&f, 1, b);                         /* NaN tdoa */
  b[4] = 0x00; b[5] = 0x00; b[6] = 0xC0; b[7] = 0x7F;
  reseal(b);
  link_parser_init(&p);
  CHECK(feed_all(&p, b, LINK_FRAME_LEN, &rx) == 0);

  link_encode(&f, 1, b);                         /* +inf tdoa */
  b[4] = 0x00; b[5] = 0x00; b[6] = 0x80; b[7] = 0x7F;
  reseal(b);
  link_parser_init(&p);
  CHECK(feed_all(&p, b, LINK_FRAME_LEN, &rx) == 0);

  f.tdoa_us = 2.0f * LINK_MAX_TDOA_US;           /* beyond the GCC lag search: corrupt */
  link_encode(&f, 1, b);
  link_parser_init(&p);
  CHECK(feed_all(&p, b, LINK_FRAME_LEN, &rx) == 0);

  f = sample_frame();                            /* unknown flag bits */
  link_encode(&f, 1, b);
  b[3] = 0x03;
  reseal(b);
  link_parser_init(&p);
  CHECK(feed_all(&p, b, LINK_FRAME_LEN, &rx) == 0);
  CHECK(p.ok == 0);

  f.tdoa_us = (float)DOA_MAX_LAG * 1e6f / AUDIO_FS_HZ_ACTUAL;   /* largest real GCC lag: kept */
  link_encode(&f, 2, b);
  link_parser_init(&p);
  CHECK(feed_all(&p, b, LINK_FRAME_LEN, &rx) == 1);
}

int main(void)
{
  test_roundtrip();
  test_crc_error();
  test_resync_after_garbage();
  test_start_mid_frame();
  test_seq_gap_and_wrap();
  test_link_is_up();
  test_clamp_ranges();
  test_rejects_bogus_payload();
  TEST_MAIN_END();
}
