/* KWD stub: consumes realistic resources without a model (spec 5.3 "kwd").
 * - RAM: every run reads and writes every byte of the arena it was given.
 * - Flash: kwd_fake_weights (KWD_FAKE_WEIGHTS_BYTES) is read in full each run,
 *   so the linker keeps it and the map reports it like real model weights.
 * - CPU: MAC work continues until cpu_us has elapsed (DWT cycle counter),
 *   checked every 1024 MACs after at least one full pass. */
#include "kwd.h"
#include "kwd_stub.h"

#include "app_config.h"
#include "perf.h"

#define CHECK_EVERY 1024u

/* Odd, non-zero values so every MAC visibly changes the arena. */
__attribute__((used)) static const int8_t kwd_fake_weights[KWD_FAKE_WEIGHTS_BYTES] = {
  [0 ... KWD_FAKE_WEIGHTS_BYTES - 1] = 37
};

static uint8_t *arena_p;
static size_t arena_n;
static uint32_t cpu_us = KWD_CPU_US_DEFAULT;
static volatile uint8_t trigger_pending;
static int hit_remaining;

void kwd_stub_set_cpu_us(uint32_t us) { cpu_us = us; }
void kwd_stub_trigger(void) { trigger_pending = 1; }

int kwd_init(uint8_t *arena, size_t arena_bytes)
{
  if (arena == NULL || arena_bytes == 0) return -1;
  arena_p = arena;
  arena_n = arena_bytes;
  return 0;
}

int kwd_run(const int8_t *features, int n_frames, int n_coeffs, int8_t *scores, int n_classes)
{
  if (arena_p == NULL || n_frames <= 0 || n_coeffs <= 0 || n_classes <= 0) return -1;

  const size_t in_len = (size_t)n_frames * (size_t)n_coeffs;
  const size_t one_pass = arena_n > KWD_FAKE_WEIGHTS_BYTES ? arena_n : KWD_FAKE_WEIGHTS_BYTES;
  const volatile int8_t *w = kwd_fake_weights;   /* volatile: reads cannot be folded */
  const uint32_t budget = perf_us_to_cycles(cpu_us);
  const uint32_t start = perf_cycles();
  size_t a = 0, f = 0, k = 0;

  for (size_t i = 0;; i++) {
    arena_p[a] = (uint8_t)(arena_p[a] + features[f] * w[k]);
    if (++a == arena_n) a = 0;
    if (++f == in_len) f = 0;
    if (++k == KWD_FAKE_WEIGHTS_BYTES) k = 0;
    if ((i % CHECK_EVERY) == CHECK_EVERY - 1 && i + 1 >= one_pass &&
        (uint32_t)(perf_cycles() - start) >= budget)
      break;
  }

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
