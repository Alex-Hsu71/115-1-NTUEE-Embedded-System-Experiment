/* Application tasks for the DOA + KWD pipeline. */
#include "app.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "cmsis_os.h"
#include "main.h"

#include "app_config.h"
#include "audio_capture.h"
#include "decim.h"
#include "doa.h"
#include "doa_synth.h"
#include "features.h"
#include "perf.h"
#include "stats.h"

extern UART_HandleTypeDef huart1;

static osMutexId_t uart_mutex;
static osThreadId_t monitor_task;
static TaskHandle_t audio_task;
static osThreadId_t kwd_task;

/* 16 kHz hops from AudioTask to KwdTask. */
typedef struct {
  float    hop[KWS_HOP];
  uint32_t t_ms;
} kws_hop_t;
static osMessageQueueId_t hop_queue;
static volatile uint32_t dropped_hops;

static struct {
  stage_stat_t mfcc;
} kwd_stats;

/* ---- shared pipeline state (guarded by taskENTER_CRITICAL) ------------ */
static doa_frame_t doa_ring[DOA_RING_LEN];
static uint32_t    doa_ring_head;      /* next write index   */
static uint32_t    doa_ring_count;

static struct {
  stage_stat_t doa;
  uint32_t     valid_frames;
  doa_frame_t  last_valid;
} audio_stats;

/* Latest block handed over by the DMA ISR. */
static const int32_t *volatile pending_left;
static const int32_t *volatile pending_right;
static volatile uint32_t pending_block;

/* User button (PC13): press count and the audio time of the last press. */
static volatile uint32_t button_presses;
static volatile uint32_t button_t_ms;

static void MonitorTask(void *arg);
static void AudioTask(void *arg);
static void KwdTask(void *arg);

void uart_printf(const char *fmt, ...)
{
  static char buf[256];
  va_list ap;

  osMutexAcquire(uart_mutex, osWaitForever);
  va_start(ap, fmt);
  int len = vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  if (len > (int)sizeof(buf) - 1) len = (int)sizeof(buf) - 1;
  if (len > 0) HAL_UART_Transmit(&huart1, (uint8_t *)buf, (uint16_t)len, HAL_MAX_DELAY);
  osMutexRelease(uart_mutex);
}

/* Formats v with one decimal into a static-free caller buffer (no printf float). */
static const char *fmt1(char *out, size_t n, float v)
{
  long t = (long)(v * 10.0f + (v >= 0.0f ? 0.5f : -0.5f));
  const char *sign = t < 0 ? "-" : "+";
  if (t < 0) t = -t;
  snprintf(out, n, "%s%ld.%ld", sign, t / 10, t % 10);
  return out;
}

void doa_ring_copy_since(uint32_t t_from_ms, doa_frame_t *out, int max, int *n)
{
  int k = 0;
  taskENTER_CRITICAL();
  for (uint32_t i = 0; i < doa_ring_count && k < max; i++) {
    uint32_t idx = (doa_ring_head + DOA_RING_LEN - doa_ring_count + i) % DOA_RING_LEN;
    if (doa_ring[idx].t_ms > t_from_ms || (t_from_ms == 0)) out[k++] = doa_ring[idx];
  }
  taskEXIT_CRITICAL();
  *n = k;
}

static void doa_ring_push(const doa_frame_t *f)
{
  taskENTER_CRITICAL();
  doa_ring[doa_ring_head] = *f;
  doa_ring_head = (doa_ring_head + 1) % DOA_RING_LEN;
  if (doa_ring_count < DOA_RING_LEN) doa_ring_count++;
  taskEXIT_CRITICAL();
}

/* DMA ISR context. */
static void on_audio_block(const int32_t *left, const int32_t *right, uint32_t block_idx)
{
  BaseType_t woken = pdFALSE;
  pending_left = left;
  pending_right = right;
  pending_block = block_idx;
  vTaskNotifyGiveFromISR(audio_task, &woken);
  portYIELD_FROM_ISR(woken);
}

void HAL_GPIO_EXTI_Callback(uint16_t pin)
{
  static uint32_t last_tick;
  if (pin != BUTTON_EXTI13_Pin) return;
  uint32_t now = HAL_GetTick();
  if (now - last_tick < 250u) return;     /* debounce */
  last_tick = now;
  button_t_ms = pending_block * AUDIO_BLOCK_MS;
  button_presses++;
}

void app_start(void)
{
  static const osMutexAttr_t uart_mutex_attr = { .name = "uart" };
  static const osThreadAttr_t monitor_attr = {
    .name = "Monitor", .stack_size = 2048, .priority = osPriorityLow };
  static const osThreadAttr_t audio_attr = {
    .name = "Audio", .stack_size = 4096, .priority = osPriorityRealtime };
  static const osThreadAttr_t kwd_attr = {
    .name = "Kwd", .stack_size = 4096, .priority = osPriorityAboveNormal };

  __HAL_FLASH_PREFETCH_BUFFER_ENABLE();   /* 5 wait states at 120 MHz */
  perf_init();
  uart_mutex = osMutexNew(&uart_mutex_attr);
  hop_queue = osMessageQueueNew(KWS_HOP_QUEUE_LEN, sizeof(kws_hop_t), NULL);
  stage_stat_reset(&audio_stats.doa);
  stage_stat_reset(&kwd_stats.mfcc);
  monitor_task = osThreadNew(MonitorTask, NULL, &monitor_attr);
  audio_task = (TaskHandle_t)osThreadNew(AudioTask, NULL, &audio_attr);
  kwd_task = osThreadNew(KwdTask, NULL, &kwd_attr);
}

/* ---- AudioTask --------------------------------------------------------- */
/* Calibration diagnostics (off by default): per-channel level, raw xcorr at
 * lags -5..5, and a one-shot 0.5 s raw stereo dump at t=5 s (tools/raw_analyze.py). */
#ifndef DOA_DIAG
#define DOA_DIAG 0
#endif
#if DOA_DIAG
#include <math.h>
static volatile float diag_xc[11], diag_el, diag_er;
static volatile uint32_t diag_n;
/* raw snapshot: 25 blocks (0.5 s) of both channels, captured once at t=5 s */
#define SNAP_BLOCKS 25u
static int32_t snap_l[SNAP_BLOCKS * AUDIO_BLOCK_SAMPLES] __attribute__((section(".kwd_arena")));
static int32_t snap_r[SNAP_BLOCKS * AUDIO_BLOCK_SAMPLES] __attribute__((section(".kwd_arena")));
static volatile uint32_t snap_filled;
#endif
static float left_f[AUDIO_BLOCK_SAMPLES];
static float right_f[AUDIO_BLOCK_SAMPLES];

static void doa_self_test(void)
{
  static const float delays[] = { 1.5f, -2.0f };
  for (unsigned i = 0; i < sizeof delays / sizeof delays[0]; i++) {
    doa_frame_t f;
    doa_init();
    for (int k = 0; k < 5; k++) {          /* establish a quiet noise floor */
      doa_synth(left_f, AUDIO_BLOCK_SAMPLES, 0.0f, 1e-4f, 1u);
      doa_synth(right_f, AUDIO_BLOCK_SAMPLES, 0.0f, 1e-4f, 1u);
      doa_process(left_f, right_f, 0, &f);
    }
    doa_synth(left_f, AUDIO_BLOCK_SAMPLES, 0.0f, 0.1f, 1u);
    doa_synth(right_f, AUDIO_BLOCK_SAMPLES, delays[i], 0.1f, 1u);
    doa_process(left_f, right_f, 0, &f);
    float est = f.tdoa_us * AUDIO_FS_HZ_ACTUAL / 1e6f;
    float err = est - delays[i];
    if (err < 0.0f) err = -err;
    char a[16], b[16];
    uart_printf("#SELFTEST doa d=%s est=%s %s\r\n", fmt1(a, sizeof a, delays[i]),
                fmt1(b, sizeof b, est), err <= 0.3f ? "ok" : "FAIL");
  }
  doa_init();
}

static void to_float_dc_removed(const int32_t *raw, float *out, float *dc)
{
  float mean = 0.0f;
  for (unsigned i = 0; i < AUDIO_BLOCK_SAMPLES; i++) {
    out[i] = audio_raw_to_float(raw[i]);
    mean += out[i];
  }
  mean /= AUDIO_BLOCK_SAMPLES;
  *dc += 0.05f * (mean - *dc);
  for (unsigned i = 0; i < AUDIO_BLOCK_SAMPLES; i++) out[i] -= *dc;
}

static void AudioTask(void *arg)
{
  (void)arg;
  float dc_l = 0.0f, dc_r = 0.0f;

  static kws_hop_t hop_out;
  static float mono[AUDIO_BLOCK_SAMPLES];

  osDelay(50);                       /* let MonitorTask print #BOOT first */
  doa_self_test();
  decim_init();

  int rc = audio_capture_start(on_audio_block);
  if (rc != 0) {
    uart_printf("#ERROR audio_capture_start rc=%d\r\n", rc);
    vTaskSuspend(NULL);
  }

  for (;;) {
    uint32_t n = ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    if (n > 1) {
      for (uint32_t i = 1; i < n; i++) audio_capture_note_overrun();
    }
    const int32_t *l = pending_left, *r = pending_right;
    uint32_t block = pending_block;

    uint32_t c0 = perf_cycles();
    to_float_dc_removed(l, left_f, &dc_l);
    to_float_dc_removed(r, right_f, &dc_r);
    doa_frame_t f;
    doa_process(left_f, right_f, block * AUDIO_BLOCK_MS, &f);

    /* mono 16 kHz hop for the KWS front end; never block the audio path */
    for (unsigned i = 0; i < AUDIO_BLOCK_SAMPLES; i++) mono[i] = 0.5f * (left_f[i] + right_f[i]);
    decim_process(mono, hop_out.hop);
    hop_out.t_ms = block * AUDIO_BLOCK_MS;
    if (osMessageQueuePut(hop_queue, &hop_out, 0, 0) != osOK) dropped_hops++;
    uint32_t c1 = perf_cycles();

#if DOA_DIAG
    if (block >= 250u && snap_filled < SNAP_BLOCKS) {
      memcpy(&snap_l[snap_filled * AUDIO_BLOCK_SAMPLES], l, AUDIO_BLOCK_SAMPLES * sizeof(int32_t));
      memcpy(&snap_r[snap_filled * AUDIO_BLOCK_SAMPLES], r, AUDIO_BLOCK_SAMPLES * sizeof(int32_t));
      snap_filled++;
    }
    {
      float sl = 0, sr = 0;
      for (unsigned i = 0; i < AUDIO_BLOCK_SAMPLES; i++) {
        sl += left_f[i] * left_f[i];
        sr += right_f[i] * right_f[i];
      }
      for (int lag = -5; lag <= 5; lag++) {
        float acc = 0;
        for (int i = 8; i < (int)AUDIO_BLOCK_SAMPLES - 8; i++) acc += left_f[i] * right_f[i + lag];
        diag_xc[lag + 5] += acc / (sqrtf(sl * sr) + 1e-20f);
      }
      diag_el += sl;
      diag_er += sr;
      diag_n++;
    }
#endif
    doa_ring_push(&f);
    taskENTER_CRITICAL();
    stage_stat_add(&audio_stats.doa, c1 - c0);
    if (f.valid) {
      audio_stats.valid_frames++;
      audio_stats.last_valid = f;
    }
    taskEXIT_CRITICAL();
  }
}

/* ---- KwdTask ----------------------------------------------------------- */
static void KwdTask(void *arg)
{
  (void)arg;
  static kws_hop_t hop_in;

  features_init();
  for (;;) {
    if (osMessageQueueGet(hop_queue, &hop_in, NULL, osWaitForever) != osOK) continue;
    uint32_t c0 = perf_cycles();
    features_push_hop(hop_in.hop);
    uint32_t c1 = perf_cycles();
    taskENTER_CRITICAL();
    stage_stat_add(&kwd_stats.mfcc, c1 - c0);
    taskEXIT_CRITICAL();
  }
}

/* ---- MonitorTask ------------------------------------------------------- */
static void MonitorTask(void *arg)
{
  (void)arg;
  uart_printf("\r\n#BOOT firmware L4S5 sysclk=%lu\r\n",
              (unsigned long)HAL_RCC_GetSysClockFreq());

  uint32_t t_s = 0, marks_seen = 0;
#if DOA_TRACE_VALID
  uint32_t traced_until_ms = 0;
#endif
  for (;;) {
    osDelay(MONITOR_PERIOD_MS);
    t_s++;

    if (button_presses != marks_seen) {
      marks_seen = button_presses;
      uart_printf("#MARK n=%lu t=%lu\r\n", (unsigned long)marks_seen, (unsigned long)button_t_ms);
    }
#if DOA_TRACE_VALID
    {
      static doa_frame_t frames[DOA_RING_LEN];
      int n;
      doa_ring_copy_since(traced_until_ms, frames, DOA_RING_LEN, &n);
      for (int i = 0; i < n; i++) {
        traced_until_ms = frames[i].t_ms;
        if (!frames[i].valid) continue;
        char td[16], cf[16], en[16];
        uart_printf("#DOA t=%lu tdoa=%s conf=%s e=%s\r\n", (unsigned long)frames[i].t_ms,
                    fmt1(td, sizeof td, frames[i].tdoa_us), fmt1(cf, sizeof cf, frames[i].confidence),
                    fmt1(en, sizeof en, frames[i].energy_db));
      }
    }
#endif

    stage_stat_t doa;
    uint32_t valid;
    doa_frame_t last;
    taskENTER_CRITICAL();
    doa = audio_stats.doa;
    valid = audio_stats.valid_frames;
    last = audio_stats.last_valid;
    stage_stat_reset(&audio_stats.doa);
    audio_stats.valid_frames = 0;
    taskEXIT_CRITICAL();

#if DOA_DIAG
    {
      float xc[11], el, er;
      uint32_t dn;
      taskENTER_CRITICAL();
      for (int i = 0; i < 11; i++) { xc[i] = diag_xc[i]; diag_xc[i] = 0; }
      el = diag_el; er = diag_er; dn = diag_n;
      diag_el = diag_er = 0; diag_n = 0;
      taskEXIT_CRITICAL();
      if (dn) {
        char line[200];
        int k = snprintf(line, sizeof line, "#DIAG eL=%d eR=%d xc(-5..5)=",
                         (int)(10.0f * log10f(el / (dn * AUDIO_BLOCK_SAMPLES) + 1e-20f)),
                         (int)(10.0f * log10f(er / (dn * AUDIO_BLOCK_SAMPLES) + 1e-20f)));
        for (int i = 0; i < 11; i++)
          k += snprintf(line + k, sizeof line - k, "%d ", (int)(100.0f * xc[i] / dn));
        uart_printf("%s\r\n", line);
      }
      static int dumped;
      if (!dumped && snap_filled == SNAP_BLOCKS) {
        dumped = 1;
        uart_printf("#RAWBEGIN n=%lu fs=48077\r\n", (unsigned long)(SNAP_BLOCKS * AUDIO_BLOCK_SAMPLES));
        for (uint32_t i = 0; i < SNAP_BLOCKS * AUDIO_BLOCK_SAMPLES; i += 8) {
          char line[160];
          int k = 0;
          for (uint32_t j = i; j < i + 8; j++)
            k += snprintf(line + k, sizeof line - k, "%ld,%ld ", (long)(snap_l[j] >> 8), (long)(snap_r[j] >> 8));
          uart_printf("%s\r\n", line);
        }
        uart_printf("#RAWEND\r\n");
      }
    }
#endif
    stage_stat_t mfcc;
    taskENTER_CRITICAL();
    mfcc = kwd_stats.mfcc;
    stage_stat_reset(&kwd_stats.mfcc);
    taskEXIT_CRITICAL();

    char td[16], cf[16];
    uart_printf("#STAT t=%lus drop=%lu dropped_hops=%lu audio_us=%lu/%lu mfcc_us=%lu/%lu "
                "valid=%lu tdoa=%s conf=%s heap_min=%u mon_hwm=%lu audio_hwm=%lu kwd_hwm=%lu\r\n",
                (unsigned long)t_s,
                (unsigned long)audio_capture_overruns(),
                (unsigned long)dropped_hops,
                (unsigned long)perf_cycles_to_us(stage_stat_avg(&doa)),
                (unsigned long)perf_cycles_to_us(doa.max),
                (unsigned long)perf_cycles_to_us(stage_stat_avg(&mfcc)),
                (unsigned long)perf_cycles_to_us(mfcc.max),
                (unsigned long)valid,
                fmt1(td, sizeof td, last.tdoa_us),
                fmt1(cf, sizeof cf, last.confidence),
                (unsigned)xPortGetMinimumEverFreeHeapSize(),
                (unsigned long)(uxTaskGetStackHighWaterMark(monitor_task) * sizeof(StackType_t)),
                (unsigned long)(uxTaskGetStackHighWaterMark(audio_task) * sizeof(StackType_t)),
                (unsigned long)(uxTaskGetStackHighWaterMark(kwd_task) * sizeof(StackType_t)));
  }
}
