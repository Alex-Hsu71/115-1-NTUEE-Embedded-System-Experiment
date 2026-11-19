/* KWD stub: consumes realistic resources without a model (spec 5.3 "kwd").
 * - RAM: every run writes every byte of the arena it was given (one pass).
 * - Flash: kwd_fake_weights (KWD_FAKE_WEIGHTS_BYTES) is read in full each run,
 *   so the linker keeps it and the map reports it like real model weights.
 * - CPU: after that pass, MACs over features x weights continue until cpu_us
 *   has elapsed (DWT cycle counter, checked every CHECK_EVERY MACs).
 * Results go to a volatile sink so the compiler cannot drop any of the work.
 * The mandatory pass is word-wide to keep its own cost well below 1 ms. */
#include "kwd.h"
#include "kwd_stub.h"

#include <string.h>

#include "app_config.h"
#include "perf.h"

#define CHECK_EVERY 256u
#define W_WORDS     (KWD_FAKE_WEIGHTS_BYTES / 4u)

/* Odd, non-zero bytes. */
__attribute__((used, aligned(4))) static const int8_t kwd_fake_weights[KWD_FAKE_WEIGHTS_BYTES] = {
  [0 ... KWD_FAKE_WEIGHTS_BYTES - 1] = 37
};

static uint8_t *arena_p;
static size_t arena_n;
static uint32_t cpu_us = KWD_CPU_US_DEFAULT;
static volatile uint8_t trigger_pending;
static int hit_remaining;
volatile uint32_t kwd_stub_sink;   /* keeps every computed value observable */

void kwd_stub_set_cpu_us(uint32_t us) { cpu_us = us; }
void kwd_stub_trigger(void) { trigger_pending = 1; }

int kwd_init(uint8_t *arena, size_t arena_bytes)
{
  if (arena == NULL || arena_bytes == 0) return -1;
  arena_p = arena;
  arena_n = arena_bytes;
  return 0;
}

/* Reads every weight word once. */
static uint32_t read_all_weights(void)
{
  const uint32_t *w = (const uint32_t *)(const void *)kwd_fake_weights;
  uint32_t acc = 0;
  for (uint32_t k = 0; k < W_WORDS; k++) acc += w[k] ^ (acc >> 3);
  return acc;
}

/* XORs 0x01 into bit 0 of every arena byte: every byte is read and written. */
static void touch_arena(uint32_t salt)
{
  uint8_t *p = arena_p;
  size_t n = arena_n;
  while (n && ((uintptr_t)p & 3u)) { *p++ ^= 0x01u; n--; }
  uint32_t pattern = 0x01010101u | (salt & 0xFEFEFEFEu);
  uint32_t *q = (uint32_t *)(void *)p;
  for (size_t i = 0; i < n / 4u; i++) q[i] ^= pattern;
  p += (n / 4u) * 4u;
  for (size_t i = 0; i < (n & 3u); i++) p[i] ^= 0x01u;
}

int kwd_run(const int8_t *features, int n_frames, int n_coeffs, int8_t *scores, int n_classes)
{
  if (arena_p == NULL || n_frames <= 0 || n_coeffs <= 0 || n_classes <= 0) return -1;

  const uint32_t start = perf_cycles();
  const uint32_t budget = perf_us_to_cycles(cpu_us);
  const size_t in_len = (size_t)n_frames * (size_t)n_coeffs;

  uint32_t acc = read_all_weights();
  touch_arena(acc);

  /* Burn the remaining budget with int8 MACs (like a quantised conv layer). */
  int32_t mac = 0;
  size_t f = 0, k = 0;
  while ((uint32_t)(perf_cycles() - start) < budget) {
    for (uint32_t i = 0; i < CHECK_EVERY; i++) {
      mac += (int32_t)features[f] * (int32_t)kwd_fake_weights[k];
      if (++f == in_len) f = 0;
      if (++k == KWD_FAKE_WEIGHTS_BYTES) k = 0;
    }
  }
  kwd_stub_sink = acc + (uint32_t)mac;

  if (trigger_pending) {
    trigger_pending = 0;
    hit_remaining = KWD_STUB_HIT_RUNS;
  }
  int top = 0;
  if (hit_remaining > 0) {
    top = KWD_TARGET_CLASS < n_classes ? KWD_TARGET_CLASS : 0;
    hit_remaining--;
  }
  for (int c = 0; c < n_classes; c++) scores[c] = (c == top) ? 120 : -100;
  return 0;
}

int kwd_input_quant(float *scale, int32_t *zero_point)
{
  *scale = 1.0f / (float)(1 << MFCC_DEC_BITS);   /* ML-KWS: q7 with MFCC_DEC_BITS fraction bits */
  *zero_point = 0;
  return 0;
}
