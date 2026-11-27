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
#include "ble_app.h"
#include "ble_payload.h"
#include "decim.h"
#include "doa.h"
#include "doa_synth.h"
#include "features.h"
#include "fusion.h"
#include "imu.h"
#include "kwd.h"
#include "kwd_stub.h"
#include "link.h"
#if KWD_MODEL_DSCNN
#include "kwd_dscnn.h"
#endif
#if KWD_MODEL_TFLM
#include "kwd_tflm.h"
#endif
#include "perf.h"
#include "stats.h"
#include "tilt.h"
#include "uart_cmd.h"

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
  stage_stat_t kwd;
  uint32_t     skipped_inferences;
} kwd_stats;

#ifndef DOA_DIAG
#define DOA_DIAG 0
#endif
/* The DOA_DIAG raw snapshot (2 x 25 blocks x 960 x int32) also lives in SRAM3. */
#define DOA_DIAG_ARENA_RESERVED (DOA_DIAG ? 2u * 25u * AUDIO_BLOCK_SAMPLES * 4u : 0u)

/* ---- runtime configuration (UART commands) ----------------------------- */
static volatile uint32_t    cfg_period_ms = KWD_PERIOD_MS_DEFAULT;
static volatile uint32_t    cfg_cpu_us = KWD_CPU_US_DEFAULT;
static volatile uint32_t    cfg_arena = KWD_ARENA_DEFAULT;
static volatile uint32_t    pending_arena;            /* 0 = no change requested */
static volatile fake_mode_t cfg_fake = FAKE_BUTTON;
static volatile uint32_t    cfg_fake_timer_s = 5;

/* KWD model arena: all of SRAM3 (linker section .kwd_arena). */
#if DOA_DIAG_ARENA_RESERVED
#define KWD_ARENA_ALLOC (KWD_ARENA_MAX - DOA_DIAG_ARENA_RESERVED)
#else
#define KWD_ARENA_ALLOC KWD_ARENA_MAX
#endif
static uint8_t kwd_arena[KWD_ARENA_ALLOC] __attribute__((section(".kwd_arena"), aligned(16)));

/* Keyword events from KwdTask to BleTask. */
static osMessageQueueId_t event_queue;
static volatile uint32_t events_total;
static osThreadId_t ble_task;
static volatile int ble_init_rc = 1;        /* 1 = not yet initialised */
static volatile uint32_t ble_drop;          /* events not delivered (no phone) */
static volatile uint32_t last_event_tick;
#define FLAG_BLE_IRQ 0x1u

/* USART1 line reception (interrupt driven, one byte at a time). */
static uint8_t rx_byte;
static char rx_line[48];
static volatile uint32_t rx_len;
static char cmd_line[48];
static volatile uint8_t cmd_ready;
#define FLAG_CMD 0x1u

/* ---- shared pipeline state (guarded by taskENTER_CRITICAL) ------------ */
typedef struct {
  doa_frame_t f[DOA_RING_LEN];
  uint32_t    head;                    /* next write index   */
  uint32_t    count;
} doa_ring_t;
static doa_ring_t a_ring;              /* this board's DOA frames */

/* ---- UART4 link to the other board (B streams, A receives) ------------- */
UART_HandleTypeDef huart4;
#if BOARD_ROLE_B
static uint8_t           link_tx_buf[LINK_FRAME_LEN];
static uint8_t           link_seq;
static volatile uint32_t link_tx_ok, link_tx_drop;
#else
static doa_ring_t        b_ring;       /* board B's frames, t_ms = A's audio time at reception */
static uint8_t           link_rx_byte;
static link_parser_t     link_parser;
static volatile uint32_t link_last_rx_ms;
static volatile int      link_ever_rx;
#endif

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
/* (Re)initialises the detector in the arena and adopts its input quantisation. */
static int kwd_init_rc;
#if !BOARD_ROLE_B
static void kwd_start(void)
{
  float scale;
  int32_t zero_point;
  kwd_init_rc = kwd_init(kwd_arena, cfg_arena);
  if (kwd_init_rc == 0 && kwd_input_quant(&scale, &zero_point) == 0)
    features_set_quant(scale, zero_point);
}
#endif

#if !BOARD_ROLE_B
static void KwdTask(void *arg);
static void BleTask(void *arg);
#endif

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

static void ring_copy_since(const doa_ring_t *r, uint32_t t_from_ms, doa_frame_t *out, int max, int *n)
{
  int k = 0;
  taskENTER_CRITICAL();
  for (uint32_t i = 0; i < r->count && k < max; i++) {
    uint32_t idx = (r->head + DOA_RING_LEN - r->count + i) % DOA_RING_LEN;
    if (r->f[idx].t_ms > t_from_ms || (t_from_ms == 0)) out[k++] = r->f[idx];
  }
  taskEXIT_CRITICAL();
  *n = k;
}

/* Caller holds the critical section (task or ISR flavour). */
static void ring_put(doa_ring_t *r, const doa_frame_t *f)
{
  r->f[r->head] = *f;
  r->head = (r->head + 1) % DOA_RING_LEN;
  if (r->count < DOA_RING_LEN) r->count++;
}

void doa_ring_copy_since(uint32_t t_from_ms, doa_frame_t *out, int max, int *n)
{
  ring_copy_since(&a_ring, t_from_ms, out, max, n);
}

static void doa_ring_push(const doa_frame_t *f)
{
  taskENTER_CRITICAL();
  ring_put(&a_ring, f);
  taskEXIT_CRITICAL();
}

#if BOARD_ROLE_B
/* Audio task: never blocks; a frame still being sent makes this one a drop. */
static void link_send(const doa_frame_t *f)
{
  if (huart4.gState != HAL_UART_STATE_READY) { link_tx_drop++; return; }
  link_encode(f, link_seq++, link_tx_buf);
  if (HAL_UART_Transmit_IT(&huart4, link_tx_buf, LINK_FRAME_LEN) != HAL_OK) link_tx_drop++;
}
#else
static uint32_t audio_now_ms(void) { return pending_block * AUDIO_BLOCK_MS; }

static int link_up_now(void)
{
  return link_is_up(audio_now_ms(), link_last_rx_ms, link_ever_rx);
}

/* UART4 RX ISR: one byte into the parser; good frames go into b_ring. */
static void link_on_byte(uint8_t byte)
{
  link_rx_t rx;
  if (!link_parser_feed(&link_parser, byte, &rx)) return;
  doa_frame_t f = { audio_now_ms(), rx.tdoa_us, rx.confidence, rx.energy_db, rx.valid };
  UBaseType_t s = taskENTER_CRITICAL_FROM_ISR();
  ring_put(&b_ring, &f);
  taskEXIT_CRITICAL_FROM_ISR(s);
  link_last_rx_ms = f.t_ms;
  link_ever_rx = 1;
}
#endif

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
  if (pin == GPIO_PIN_6) {                   /* SPBTLE-RF IRQ (PE6) */
    if (ble_task) osThreadFlagsSet(ble_task, FLAG_BLE_IRQ);
    return;
  }
  if (pin != BUTTON_EXTI13_Pin) return;
  uint32_t now = HAL_GetTick();
  if (now - last_tick < 250u) return;     /* debounce */
  last_tick = now;
  button_t_ms = pending_block * AUDIO_BLOCK_MS;
  button_presses++;
  if (cfg_fake == FAKE_BUTTON) kwd_stub_trigger();
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *h)
{
#if !BOARD_ROLE_B
  if (h == &huart4) {
    link_on_byte(link_rx_byte);
    HAL_UART_Receive_IT(&huart4, &link_rx_byte, 1);
    return;
  }
#endif
  if (h != &huart1) return;
  char c = (char)rx_byte;
  if (c == '\r' || c == '\n') {
    if (rx_len > 0 && !cmd_ready) {
      memcpy(cmd_line, rx_line, rx_len);
      cmd_line[rx_len] = '\0';
      cmd_ready = 1;
      osThreadFlagsSet(monitor_task, FLAG_CMD);
    }
    rx_len = 0;
  } else if (rx_len < sizeof rx_line - 1) {
    rx_line[rx_len++] = c;
  }
  HAL_UART_Receive_IT(&huart1, &rx_byte, 1);
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *h)
{
  if (h == &huart1) HAL_UART_Receive_IT(&huart1, &rx_byte, 1);   /* re-arm after overrun */
#if !BOARD_ROLE_B
  if (h == &huart4) HAL_UART_Receive_IT(&huart4, &link_rx_byte, 1);
#endif
}

#if BOARD_ROLE_B
void HAL_UART_TxCpltCallback(UART_HandleTypeDef *h)
{
  if (h == &huart4) link_tx_ok++;
}
#endif

void USART1_IRQHandler(void)
{
  HAL_UART_IRQHandler(&huart1);
}

void UART4_IRQHandler(void)
{
  HAL_UART_IRQHandler(&huart4);
}

/* UART4 on PA0 (TX, ARD_D1) / PA1 (RX, ARD_D0); pins are set up by MX_GPIO_Init. */
static void link_hw_init(void)
{
  __HAL_RCC_UART4_CLK_ENABLE();
  huart4.Instance = UART4;
  huart4.Init.BaudRate = LINK_BAUD;
  huart4.Init.WordLength = UART_WORDLENGTH_8B;
  huart4.Init.StopBits = UART_STOPBITS_1;
  huart4.Init.Parity = UART_PARITY_NONE;
  huart4.Init.Mode = UART_MODE_TX_RX;
  huart4.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart4.Init.OverSampling = UART_OVERSAMPLING_16;
  huart4.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
  huart4.Init.ClockPrescaler = UART_PRESCALER_DIV1;
  huart4.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
  if (HAL_UART_Init(&huart4) != HAL_OK) return;
  HAL_NVIC_SetPriority(UART4_IRQn, 6, 0);
  HAL_NVIC_EnableIRQ(UART4_IRQn);
#if !BOARD_ROLE_B
  link_parser_init(&link_parser);
  HAL_UART_Receive_IT(&huart4, &link_rx_byte, 1);
#endif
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
  event_queue = osMessageQueueNew(4, sizeof(kw_event_t), NULL);
  stage_stat_reset(&audio_stats.doa);
  stage_stat_reset(&kwd_stats.mfcc);
  stage_stat_reset(&kwd_stats.kwd);
  kwd_stub_set_cpu_us(cfg_cpu_us);
  monitor_task = osThreadNew(MonitorTask, NULL, &monitor_attr);
  audio_task = (TaskHandle_t)osThreadNew(AudioTask, NULL, &audio_attr);
#if !BOARD_ROLE_B                         /* board B: no KWD, no BLE (one NameAlert only) */
  kwd_task = osThreadNew(KwdTask, NULL, &kwd_attr);
  static const osThreadAttr_t ble_attr = {
    .name = "Ble", .stack_size = 2048, .priority = osPriorityNormal };
  ble_task = osThreadNew(BleTask, NULL, &ble_attr);
#else
  (void)kwd_attr;
  (void)kwd_arena;
  (void)kwd_init_rc;
#endif
  link_hw_init();

  HAL_NVIC_SetPriority(USART1_IRQn, 6, 0);
  HAL_NVIC_EnableIRQ(USART1_IRQn);
  HAL_UART_Receive_IT(&huart1, &rx_byte, 1);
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
    float est = (f.tdoa_us + DOA_TDOA_OFFSET_US) * AUDIO_FS_HZ_ACTUAL / 1e6f;  /* raw lag */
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

#if BOARD_ROLE_B
    link_send(&f);
    (void)mono;
    (void)hop_out;
#else
    /* mono 16 kHz hop for the KWS front end; never block the audio path */
    for (unsigned i = 0; i < AUDIO_BLOCK_SAMPLES; i++) mono[i] = 0.5f * (left_f[i] + right_f[i]);
    decim_process(mono, hop_out.hop);
    hop_out.t_ms = block * AUDIO_BLOCK_MS;
    if (osMessageQueuePut(hop_queue, &hop_out, 0, 0) != osOK) dropped_hops++;
#endif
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

#if !BOARD_ROLE_B
/* ---- KwdTask ----------------------------------------------------------- */
static void KwdTask(void *arg)
{
  (void)arg;
  static kws_hop_t hop_in;
  static int8_t scores[KWD_N_CLASSES];
  static doa_frame_t frames[DOA_RING_LEN], bframes[DOA_RING_LEN];
  uint32_t hops = 0, last_fake_ms = 0;

  features_init();
  fusion_init();
  kwd_start();

  for (;;) {
    if (osMessageQueueGet(hop_queue, &hop_in, NULL, osWaitForever) != osOK) continue;

    if (pending_arena) {                   /* UART "arena" command */
      cfg_arena = pending_arena;
      pending_arena = 0;
      kwd_start();
    }

    uint32_t c0 = perf_cycles();
    features_push_hop(hop_in.hop);
    uint32_t c1 = perf_cycles();
    taskENTER_CRITICAL();
    stage_stat_add(&kwd_stats.mfcc, c1 - c0);
    taskEXIT_CRITICAL();

    if (cfg_fake == FAKE_TIMER && hop_in.t_ms - last_fake_ms >= cfg_fake_timer_s * 1000u) {
      last_fake_ms = hop_in.t_ms;
      kwd_stub_trigger();
    }

    if (++hops % (cfg_period_ms / AUDIO_BLOCK_MS) != 0) continue;
    /* The previous inference made us fall behind: skip this one. */
    if (osMessageQueueGetCount(hop_queue) >= 2) {
      kwd_stats.skipped_inferences++;
      continue;
    }

    c0 = perf_cycles();
    kwd_run(features_matrix(), MFCC_NUM_FRAMES, MFCC_NUM_COEFFS, scores, KWD_N_CLASSES);
    c1 = perf_cycles();
    taskENTER_CRITICAL();
    stage_stat_add(&kwd_stats.kwd, c1 - c0);
    taskEXIT_CRITICAL();

#if KWD_TRACE
    {
      int top = 0;
      for (int k = 1; k < KWD_N_CLASSES; k++) if (scores[k] > scores[top]) top = k;
      if (top >= 2 && scores[top] >= 64)          /* a keyword above 50%: log it */
        uart_printf("#KWS t=%lu top=%d score=%d\r\n", (unsigned long)hop_in.t_ms, top, scores[top]);
    }
#endif

    int n, nb = 0;
    doa_ring_copy_since(0, frames, DOA_RING_LEN, &n);
    int up = link_up_now();
    if (up) ring_copy_since(&b_ring, 0, bframes, DOA_RING_LEN, &nb);
    kw_event_t ev;
    if (fusion_on_scores(scores, KWD_N_CLASSES, hop_in.t_ms, frames, n, bframes, nb, up, &ev)) {
      events_total++;
      osMessageQueuePut(event_queue, &ev, 0, 0);      /* never block inference */
    }
  }
}

#endif /* !BOARD_ROLE_B */

/* ---- budget report ----------------------------------------------------- */
extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss, _estack;
extern uint32_t _kwd_arena_start, _kwd_arena_end, _Min_Heap_Size, _Min_Stack_Size;

#define RAM12_START 0x20000000u
#define RAM12_SIZE  (256u * 1024u)
#define FLASH_START 0x08000000u
#define APP_FLASH_SIZE  (2048u * 1024u)

static void print_budget(uint32_t cpu_pct, uint32_t drop, uint32_t skip)
{
  uint32_t flash_used = ((uint32_t)&_sidata - FLASH_START) + ((uint32_t)&_edata - (uint32_t)&_sdata);
  uint32_t ram12_static = ((uint32_t)&_ebss - RAM12_START) + (uint32_t)&_Min_Heap_Size +
                          (uint32_t)&_Min_Stack_Size;
  uint32_t heap_min_free = (uint32_t)xPortGetMinimumEverFreeHeapSize();
  uint32_t arena_max = (uint32_t)&_kwd_arena_end - (uint32_t)&_kwd_arena_start;

  uart_printf("#BUDGET flash_used=%luK flash_free=%luK ram12_static=%luK ram12_free=%luK "
              "heap_min_free=%luK\r\n",
              (unsigned long)(flash_used / 1024u), (unsigned long)((APP_FLASH_SIZE - flash_used) / 1024u),
              (unsigned long)(ram12_static / 1024u), (unsigned long)((RAM12_SIZE - ram12_static) / 1024u),
              (unsigned long)(heap_min_free / 1024u));
  uart_printf("#BUDGET ram3_arena_max=%luK arena_now=%luK period_ms=%lu kwd_cpu_us=%lu cpu=%lu%% "
              "drop=%lu skip=%lu\r\n",
              (unsigned long)(arena_max / 1024u), (unsigned long)(cfg_arena / 1024u),
              (unsigned long)cfg_period_ms, (unsigned long)cfg_cpu_us, (unsigned long)cpu_pct,
              (unsigned long)drop, (unsigned long)skip);
#if KWD_MODEL_DSCNN
  uint32_t p[KWD_PROF_N];
  kwd_dscnn_profile(p);
  uart_printf("#KWDPROF conv1_us=%lu dw_us=%lu pw_us=%lu pool_fc_us=%lu arena_need=%lu\r\n",
              (unsigned long)perf_cycles_to_us(p[0]), (unsigned long)perf_cycles_to_us(p[1]),
              (unsigned long)perf_cycles_to_us(p[2]), (unsigned long)perf_cycles_to_us(p[3]),
              (unsigned long)kwd_arena_required());
#endif
#if KWD_MODEL_TFLM
  uart_printf("#KWDPROF model=micronet_s init_rc=%d arena_used=%lu model_in_ram=%d\r\n", kwd_init_rc,
              (unsigned long)kwd_tflm_arena_used(), kwd_tflm_model_in_ram());
  {
    const char *tags[48];
    uint32_t cyc[48];
    int n = kwd_tflm_profile(tags, cyc, 48);
    for (int i = 0; i < n; i++)
      uart_printf("#KWDOP %d %s us=%lu\r\n", i, tags[i], (unsigned long)perf_cycles_to_us(cyc[i]));
  }
#endif
}

/* Board tilt from the LSM6DSL: which board axis is vertical and how far it is off.
 * Takes about 0.3 s; the board must be still. */
static int imu_rc = 1;  /* 1 = not initialised yet */
static void print_tilt(void)
{
  float a[3];
  tilt_t t;
  char b[6][12];
  static const char axis_name[3] = {'X', 'Y', 'Z'};

  if (imu_rc != 0) imu_rc = imu_init();
  if (imu_rc != 0) {
    uart_printf("#TILT imu_init rc=%d\r\n", imu_rc);
    return;
  }
  if (imu_read_accel_avg(a, 32) != 0) {
    uart_printf("#TILT read failed\r\n");
    return;
  }
  uart_printf("#TILT g_mg X=%s Y=%s Z=%s\r\n", fmt1(b[0], sizeof b[0], a[0] * 1000.0f),
              fmt1(b[1], sizeof b[1], a[1] * 1000.0f), fmt1(b[2], sizeof b[2], a[2] * 1000.0f));
  if (tilt_from_accel(a, &t) != 0) {
    uart_printf("#TILT |g|=%s mg: board moving? keep it still and retry\r\n",
                fmt1(b[0], sizeof b[0], t.g_norm * 1000.0f));
    return;
  }
  int v = t.vertical_axis, j = (v + 1) % 3, k = (v + 2) % 3;
  uart_printf("#TILT vertical=%c%c off_vertical=%s deg lean %c=%s %c=%s deg "
              "axis_from_up X=%s Y=%s Z=%s\r\n",
              t.up_sign > 0 ? '+' : '-', axis_name[v], fmt1(b[0], sizeof b[0], t.tilt_deg),
              axis_name[j], fmt1(b[1], sizeof b[1], t.lean_deg[j]),
              axis_name[k], fmt1(b[2], sizeof b[2], t.lean_deg[k]),
              fmt1(b[3], sizeof b[3], t.axis_deg[0]), fmt1(b[4], sizeof b[4], t.axis_deg[1]),
              fmt1(b[5], sizeof b[5], t.axis_deg[2]));
}

static void handle_command(uint32_t cpu_pct)
{
  uart_cmd_t c;
  char line[sizeof cmd_line];
  memcpy(line, cmd_line, sizeof line);
  cmd_ready = 0;

  if (uart_cmd_parse(line, &c) != 0) {
    uart_printf("#ERR %s\r\n", line);
    return;
  }
  switch (c.kind) {
  case CMD_NONE:
    return;
  case CMD_ARENA:
    pending_arena = c.value;
    break;
  case CMD_CPU:
    cfg_cpu_us = c.value;
    kwd_stub_set_cpu_us(c.value);
    break;
  case CMD_PERIOD:
    cfg_period_ms = c.value;
    break;
  case CMD_FAKE:
    cfg_fake_timer_s = c.value ? c.value : cfg_fake_timer_s;
    cfg_fake = c.fake;
    break;
  case CMD_REPORT:
    print_budget(cpu_pct, audio_capture_overruns(), kwd_stats.skipped_inferences);
    break;
  case CMD_TILT:
    print_tilt();
    break;
  default:
    break;
  }
  uart_printf("#OK %s\r\n", line);
}

#if !BOARD_ROLE_B
static const char *dir_name(direction_t d)
{
  return d == DIR_LEFT ? "L" : d == DIR_RIGHT ? "R" : "U";
}

/* ---- BleTask ----------------------------------------------------------- */
static void BleTask(void *arg)
{
  (void)arg;
  osDelay(200);                       /* let the audio path start first */
  ble_init_rc = ble_app_init();
  uart_printf("#BLE init rc=%d %s\r\n", ble_init_rc, ble_init_rc == 0 ? "advertising NameAlert" : "FAILED");

  uint32_t next_status = osKernelGetTickCount();
  for (;;) {
    osThreadFlagsWait(FLAG_BLE_IRQ, osFlagsWaitAny, 20);
    if (ble_init_rc == 0) ble_app_process();

    kw_event_t ev;
    while (osMessageQueueGet(event_queue, &ev, NULL, 0) == osOK) {
      last_event_tick = osKernelGetTickCount();
      int sent = (ble_init_rc == 0) && ble_app_send_event(&ev) == 0;
      if (!sent) ble_drop++;
      const char *mode = ev.mode == EVENT_MODE_360 ? "360" : "mir";
      if (ev.angle_deg == FUSION_ANGLE_UNKNOWN)
        uart_printf("#EVENT seq=%u dir=%s conf=%u kw=%u mode=%s ang=? ble=%s\r\n", ev.seq,
                    dir_name(ev.dir), ev.confidence, ev.keyword_id, mode, sent ? "sent" : "dropped");
      else
        uart_printf("#EVENT seq=%u dir=%s conf=%u kw=%u mode=%s ang=%d [%d,%d] ble=%s\r\n", ev.seq,
                    dir_name(ev.dir), ev.confidence, ev.keyword_id, mode, ev.angle_deg,
                    ev.angle_left_deg, ev.angle_right_deg, sent ? "sent" : "dropped");
    }

    uint32_t now = osKernelGetTickCount();
    if (ble_init_rc == 0 && (int32_t)(now - next_status) >= 0) {
      next_status = now + BLE_STATUS_PERIOD_MS;
      uint8_t state = (now - last_event_tick < COOLDOWN_MS && events_total) ? BLE_STATE_COOLDOWN
                                                                             : BLE_STATE_LISTENING;
      ble_app_send_status((uint16_t)(now / 1000u), state, link_up_now() ? BLE_FLAG_B_LINKED : 0u);
    }
  }
}

#endif /* !BOARD_ROLE_B */

/* ---- MonitorTask ------------------------------------------------------- */
static void MonitorTask(void *arg)
{
  (void)arg;
  uart_printf("\r\n#BOOT firmware L4S5 sysclk=%lu role=%s\r\n",
              (unsigned long)HAL_RCC_GetSysClockFreq(), BOARD_ROLE_B ? "B" : "A");
  print_tilt();

  uint32_t t_s = 0, marks_seen = 0, cpu_pct = 0;
  uint32_t last_idle = ulTaskGetIdleRunTimeCounter(), last_total = perf_cycles();
  uint32_t next_tick = osKernelGetTickCount() + MONITOR_PERIOD_MS;
#if DOA_TRACE_VALID
  uint32_t traced_until_ms = 0;
#endif
  for (;;) {
    /* Serve UART commands immediately; everything below runs once a second. */
    uint32_t now = osKernelGetTickCount();
    if ((int32_t)(next_tick - now) > 0) {
      uint32_t fl = osThreadFlagsWait(FLAG_CMD, osFlagsWaitAny, next_tick - now);
      if (!(fl & osFlagsError) && (fl & FLAG_CMD) && cmd_ready) handle_command(cpu_pct);
      continue;
    }
    next_tick += MONITOR_PERIOD_MS;
    t_s++;

    uint32_t idle = ulTaskGetIdleRunTimeCounter(), total = perf_cycles();
    uint32_t d_total = total - last_total, d_idle = idle - last_idle;
    cpu_pct = d_total ? 100u - (uint32_t)((uint64_t)d_idle * 100u / d_total) : 0u;
    last_idle = idle;
    last_total = total;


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
    stage_stat_t mfcc, kwd;
    taskENTER_CRITICAL();
    mfcc = kwd_stats.mfcc;
    kwd = kwd_stats.kwd;
    stage_stat_reset(&kwd_stats.mfcc);
    stage_stat_reset(&kwd_stats.kwd);
    taskEXIT_CRITICAL();

    char td[16], cf[16];
    uart_printf("#STAT t=%lus cpu=%lu%% drop=%lu dropped_hops=%lu skip=%lu events=%lu "
                "audio_us=%lu/%lu mfcc_us=%lu/%lu kwd_us=%lu/%lu valid=%lu tdoa=%s conf=%s\r\n",
                (unsigned long)t_s,
                (unsigned long)cpu_pct,
                (unsigned long)audio_capture_overruns(),
                (unsigned long)dropped_hops,
                (unsigned long)kwd_stats.skipped_inferences,
                (unsigned long)events_total,
                (unsigned long)perf_cycles_to_us(stage_stat_avg(&doa)),
                (unsigned long)perf_cycles_to_us(doa.max),
                (unsigned long)perf_cycles_to_us(stage_stat_avg(&mfcc)),
                (unsigned long)perf_cycles_to_us(mfcc.max),
                (unsigned long)perf_cycles_to_us(stage_stat_avg(&kwd)),
                (unsigned long)perf_cycles_to_us(kwd.max),
                (unsigned long)valid,
                fmt1(td, sizeof td, last.tdoa_us),
                fmt1(cf, sizeof cf, last.confidence));
    uart_printf("#MEM heap_min=%u mon_hwm=%lu audio_hwm=%lu kwd_hwm=%lu ble_hwm=%lu "
                "ble=%s ble_drop=%lu\r\n",
                (unsigned)xPortGetMinimumEverFreeHeapSize(),
                (unsigned long)(uxTaskGetStackHighWaterMark(monitor_task) * sizeof(StackType_t)),
                (unsigned long)(uxTaskGetStackHighWaterMark(audio_task) * sizeof(StackType_t)),
                (unsigned long)(kwd_task ? uxTaskGetStackHighWaterMark(kwd_task) * sizeof(StackType_t) : 0u),
                (unsigned long)(ble_task ? uxTaskGetStackHighWaterMark(ble_task) * sizeof(StackType_t) : 0u),
                BOARD_ROLE_B ? "off" : ble_init_rc ? "err" : (ble_app_is_connected() ? "connected" : "advertising"),
                (unsigned long)ble_drop);
#if BOARD_ROLE_B
    uart_printf("#LINK role=B tx_ok=%lu tx_drop=%lu\r\n", (unsigned long)link_tx_ok,
                (unsigned long)link_tx_drop);
#else
    uart_printf("#LINK role=A link=%s rx_ok=%lu crc=%lu gap=%lu\r\n", link_up_now() ? "up" : "down",
                (unsigned long)link_parser.ok, (unsigned long)link_parser.crc_err,
                (unsigned long)link_parser.seq_gap);
#endif
  }
}
