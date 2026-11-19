/* DFSDM1 + DMA stereo microphone capture (spec 5.3 "audio_capture"). */
#include "audio_capture.h"

#include "app_config.h"
#include "stm32l4xx_hal.h"

/* CKOUT = SYSCLK / 39 = 3.0769 MHz, sinc3 FOSR 64 -> fs = 48 077 Hz */
#define DFSDM_CKOUT_DIV   39u
#define DFSDM_FOSR        64u
#define DFSDM_IRQ_PRIO    5u    /* = configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY */

static DFSDM_Channel_HandleTypeDef hch1, hch2;
static DFSDM_Filter_HandleTypeDef  hflt0, hflt1;
static DMA_HandleTypeDef           hdma_flt0, hdma_flt1;

/* [half][sample]; FLT0 = CH2 (rising edge), FLT1 = CH1 (falling edge) */
static int32_t buf_ch2[2 * AUDIO_BLOCK_SAMPLES];
static int32_t buf_ch1[2 * AUDIO_BLOCK_SAMPLES];

static audio_block_cb_t block_cb;
static volatile uint32_t block_counter;
static volatile uint32_t overruns;

uint32_t audio_capture_overruns(void) { return overruns; }
void audio_capture_note_overrun(void) { overruns++; }

static void gpio_init(void)
{
  GPIO_InitTypeDef g = {0};
  __HAL_RCC_GPIOE_CLK_ENABLE();
  g.Pin = GPIO_PIN_7 | GPIO_PIN_9;      /* PE7 DATIN2, PE9 CKOUT */
  g.Mode = GPIO_MODE_AF_PP;
  g.Pull = GPIO_NOPULL;
  g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  g.Alternate = GPIO_AF6_DFSDM1;
  HAL_GPIO_Init(GPIOE, &g);
}

static int dma_init(DMA_HandleTypeDef *h, DMA_Channel_TypeDef *ch, uint32_t req, IRQn_Type irq)
{
  h->Instance = ch;
  h->Init.Request = req;
  h->Init.Direction = DMA_PERIPH_TO_MEMORY;
  h->Init.PeriphInc = DMA_PINC_DISABLE;
  h->Init.MemInc = DMA_MINC_ENABLE;
  h->Init.PeriphDataAlignment = DMA_PDATAALIGN_WORD;
  h->Init.MemDataAlignment = DMA_MDATAALIGN_WORD;
  h->Init.Mode = DMA_CIRCULAR;
  h->Init.Priority = DMA_PRIORITY_HIGH;
  if (HAL_DMA_Init(h) != HAL_OK) return -1;
  HAL_NVIC_SetPriority(irq, DFSDM_IRQ_PRIO, 0);
  HAL_NVIC_EnableIRQ(irq);
  return 0;
}

static int channel_init(DFSDM_Channel_HandleTypeDef *h, DFSDM_Channel_TypeDef *inst,
                        uint32_t pins, uint32_t edge)
{
  h->Instance = inst;
  h->Init.OutputClock.Activation = ENABLE;
  h->Init.OutputClock.Selection = DFSDM_CHANNEL_OUTPUT_CLOCK_SYSTEM;
  h->Init.OutputClock.Divider = DFSDM_CKOUT_DIV;
  h->Init.Input.Multiplexer = DFSDM_CHANNEL_EXTERNAL_INPUTS;
  h->Init.Input.DataPacking = DFSDM_CHANNEL_STANDARD_MODE;
  h->Init.Input.Pins = pins;
  h->Init.SerialInterface.Type = edge;
  h->Init.SerialInterface.SpiClock = DFSDM_CHANNEL_SPI_CLOCK_INTERNAL;
  h->Init.Awd.FilterOrder = DFSDM_CHANNEL_FASTSINC_ORDER;
  h->Init.Awd.Oversampling = 1;
  h->Init.Offset = 0;
  h->Init.RightBitShift = 0;
  return HAL_DFSDM_ChannelInit(h) == HAL_OK ? 0 : -1;
}

static int filter_init(DFSDM_Filter_HandleTypeDef *h, DFSDM_Filter_TypeDef *inst,
                       uint32_t trigger, DMA_HandleTypeDef *dma)
{
  h->Instance = inst;
  h->Init.RegularParam.Trigger = trigger;
  h->Init.RegularParam.FastMode = ENABLE;
  h->Init.RegularParam.DmaMode = ENABLE;
  h->Init.InjectedParam.Trigger = DFSDM_FILTER_SW_TRIGGER;
  h->Init.InjectedParam.ScanMode = DISABLE;
  h->Init.InjectedParam.DmaMode = DISABLE;
  h->Init.InjectedParam.ExtTrigger = DFSDM_FILTER_EXT_TRIG_TIM1_TRGO;
  h->Init.InjectedParam.ExtTriggerEdge = DFSDM_FILTER_EXT_TRIG_RISING_EDGE;
  h->Init.FilterParam.SincOrder = DFSDM_FILTER_SINC3_ORDER;
  h->Init.FilterParam.Oversampling = DFSDM_FOSR;
  h->Init.FilterParam.IntOversampling = 1;
  __HAL_LINKDMA(h, hdmaReg, *dma);
  return HAL_DFSDM_FilterInit(h) == HAL_OK ? 0 : -1;
}

int audio_capture_start(audio_block_cb_t on_block)
{
  block_cb = on_block;
  block_counter = 0;

  __HAL_RCC_DFSDM1_CLK_ENABLE();
  __HAL_RCC_DMAMUX1_CLK_ENABLE();
  __HAL_RCC_DMA1_CLK_ENABLE();
  gpio_init();

  if (dma_init(&hdma_flt0, DMA1_Channel4, DMA_REQUEST_DFSDM1_FLT0, DMA1_Channel4_IRQn)) return -1;
  if (dma_init(&hdma_flt1, DMA1_Channel5, DMA_REQUEST_DFSDM1_FLT1, DMA1_Channel5_IRQn)) return -2;
  if (channel_init(&hch2, DFSDM1_Channel2, DFSDM_CHANNEL_SAME_CHANNEL_PINS, DFSDM_CHANNEL_SPI_RISING)) return -3;
  if (channel_init(&hch1, DFSDM1_Channel1, DFSDM_CHANNEL_FOLLOWING_CHANNEL_PINS, DFSDM_CHANNEL_SPI_FALLING)) return -4;
  if (filter_init(&hflt0, DFSDM1_Filter0, DFSDM_FILTER_SW_TRIGGER, &hdma_flt0)) return -5;
  if (filter_init(&hflt1, DFSDM1_Filter1, DFSDM_FILTER_SYNC_TRIGGER, &hdma_flt1)) return -6;
  if (HAL_DFSDM_FilterConfigRegChannel(&hflt0, DFSDM_CHANNEL_2, DFSDM_CONTINUOUS_CONV_ON) != HAL_OK) return -7;
  if (HAL_DFSDM_FilterConfigRegChannel(&hflt1, DFSDM_CHANNEL_1, DFSDM_CONTINUOUS_CONV_ON) != HAL_OK) return -8;

  /* FLT1 waits for FLT0's start (RSYNC), so both channels stay sample-aligned. */
  if (HAL_DFSDM_FilterRegularStart_DMA(&hflt1, buf_ch1, 2 * AUDIO_BLOCK_SAMPLES) != HAL_OK) return -9;
  if (HAL_DFSDM_FilterRegularStart_DMA(&hflt0, buf_ch2, 2 * AUDIO_BLOCK_SAMPLES) != HAL_OK) return -10;
  return 0;
}

static void deliver(int half)
{
  const int32_t *ch1 = &buf_ch1[half * AUDIO_BLOCK_SAMPLES];
  const int32_t *ch2 = &buf_ch2[half * AUDIO_BLOCK_SAMPLES];
#if AUDIO_LEFT_CHANNEL == 2
  block_cb(ch2, ch1, block_counter++);
#else
  block_cb(ch1, ch2, block_counter++);
#endif
}

/* Only FLT0 drives delivery; FLT1 runs in lock-step. */
void HAL_DFSDM_FilterRegConvHalfCpltCallback(DFSDM_Filter_HandleTypeDef *h)
{
  if (h == &hflt0 && block_cb) deliver(0);
}

void HAL_DFSDM_FilterRegConvCpltCallback(DFSDM_Filter_HandleTypeDef *h)
{
  if (h == &hflt0 && block_cb) deliver(1);
}

void DMA1_Channel4_IRQHandler(void) { HAL_DMA_IRQHandler(&hdma_flt0); }
void DMA1_Channel5_IRQHandler(void) { HAL_DMA_IRQHandler(&hdma_flt1); }
