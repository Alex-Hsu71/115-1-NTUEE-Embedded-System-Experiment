/* BlueNRG-MS SPI transport (see bnrg_hci.h).
 * SPI protocol (BlueNRG-MS datasheet / X-CUBE-BLE1):
 *   write: CS low, xfer {0x0A,0,0,0,0} -> slave header; slave[0]==0x02 means
 *          ready and slave[1] is the free write-buffer size; then send packet.
 *   read:  CS low, xfer {0x0B,0,0,0,0} -> slave header; slave[3..4] (LE) is
 *          the number of bytes to read; clock them out with 0xFF.
 * Packets are HCI over SPI: command 0x01|opcode(LE)|len|params,
 * event 0x04|code|len|params. */
#include "bnrg_hci.h"

#include <string.h>

#include "cmsis_os.h"
#include "hci_const.h"
#include "hci_tl_io.h"
#include "stm32l4xx_hal.h"

#define CS_PORT   GPIOD
#define CS_PIN    GPIO_PIN_13
#define RST_PORT  GPIOA
#define RST_PIN   GPIO_PIN_8
#define IRQ_PORT  GPIOE
#define IRQ_PIN   GPIO_PIN_6

#define CMD_TIMEOUT_MS   1000u
#define WRITE_RETRY_MS   100u

static SPI_HandleTypeDef hspi3;
static bnrg_event_cb_t event_cb;
static uint8_t rx_pkt[BNRG_PKT_MAX];
static uint32_t timeouts;

uint32_t bnrg_timeouts(void) { return timeouts; }

static int irq_high(void) { return HAL_GPIO_ReadPin(IRQ_PORT, IRQ_PIN) == GPIO_PIN_SET; }
static void cs(int low) { HAL_GPIO_WritePin(CS_PORT, CS_PIN, low ? GPIO_PIN_RESET : GPIO_PIN_SET); }

static void hw_init(void)
{
  GPIO_InitTypeDef g = {0};
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOD_CLK_ENABLE();
  __HAL_RCC_GPIOE_CLK_ENABLE();
  __HAL_RCC_SPI3_CLK_ENABLE();

  g.Pin = GPIO_PIN_10 | GPIO_PIN_11 | GPIO_PIN_12;    /* SCK, MISO, MOSI */
  g.Mode = GPIO_MODE_AF_PP;
  g.Pull = GPIO_NOPULL;
  g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  g.Alternate = GPIO_AF6_SPI3;
  HAL_GPIO_Init(GPIOC, &g);

  HAL_GPIO_WritePin(CS_PORT, CS_PIN, GPIO_PIN_SET);
  g.Pin = CS_PIN;
  g.Mode = GPIO_MODE_OUTPUT_PP;
  g.Alternate = 0;
  HAL_GPIO_Init(CS_PORT, &g);

  hspi3.Instance = SPI3;
  hspi3.Init.Mode = SPI_MODE_MASTER;
  hspi3.Init.Direction = SPI_DIRECTION_2LINES;
  hspi3.Init.DataSize = SPI_DATASIZE_8BIT;
  hspi3.Init.CLKPolarity = SPI_POLARITY_LOW;
  hspi3.Init.CLKPhase = SPI_PHASE_1EDGE;
  hspi3.Init.NSS = SPI_NSS_SOFT;
  hspi3.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_16;   /* 120 MHz / 16 = 7.5 MHz */
  hspi3.Init.FirstBit = SPI_FIRSTBIT_MSB;
  hspi3.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi3.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi3.Init.CRCPolynomial = 7;
  hspi3.Init.NSSPMode = SPI_NSS_PULSE_DISABLE;
  HAL_SPI_Init(&hspi3);
}

/* One SPI read transaction; returns bytes read (0 if none). */
static int spi_read(uint8_t *buf, int max)
{
  static const uint8_t hdr_m[5] = { 0x0B, 0, 0, 0, 0 };
  uint8_t hdr_s[5];
  int n = 0;

  cs(1);
  HAL_SPI_TransmitReceive(&hspi3, (uint8_t *)hdr_m, hdr_s, 5, 10);
  if (hdr_s[0] == 0x02) {
    int count = hdr_s[3] | (hdr_s[4] << 8);
    if (count > max) count = max;
    for (int i = 0; i < count; i++) {
      uint8_t ff = 0xFF;
      HAL_SPI_TransmitReceive(&hspi3, &ff, &buf[i], 1, 10);
    }
    n = count;
  }
  cs(0);
  return n;
}

/* One SPI write transaction; 0 on success, -1 if the module is not ready. */
static int spi_write_once(const uint8_t *data, int len)
{
  static const uint8_t hdr_m[5] = { 0x0A, 0, 0, 0, 0 };
  uint8_t hdr_s[5];
  int rc = -1;

  cs(1);
  HAL_SPI_TransmitReceive(&hspi3, (uint8_t *)hdr_m, hdr_s, 5, 10);
  if (hdr_s[0] == 0x02 && hdr_s[1] >= len) {
    HAL_SPI_Transmit(&hspi3, (uint8_t *)data, (uint16_t)len, 10);
    rc = 0;
  }
  cs(0);
  return rc;
}

static int spi_write(const uint8_t *data, int len)
{
  uint32_t t0 = osKernelGetTickCount();
  while (spi_write_once(data, len) != 0) {
    if (osKernelGetTickCount() - t0 > WRITE_RETRY_MS) return -1;
    /* answer anything the module wants to say first, or it never gets ready */
    if (irq_high()) bnrg_poll(); else osDelay(1);
  }
  return 0;
}

static void dispatch(const uint8_t *pkt, int len)
{
  if (event_cb && len >= 3 && pkt[0] == HCI_EVENT_PKT) event_cb(pkt, len);
}

void bnrg_poll(void)
{
  while (irq_high()) {
    int n = spi_read(rx_pkt, sizeof rx_pkt);
    if (n == 0) break;
    dispatch(rx_pkt, n);
  }
}

int bnrg_init(bnrg_event_cb_t on_event)
{
  event_cb = on_event;
  hw_init();

  HAL_GPIO_WritePin(RST_PORT, RST_PIN, GPIO_PIN_RESET);
  osDelay(5);
  HAL_GPIO_WritePin(RST_PORT, RST_PIN, GPIO_PIN_SET);

  /* After reset the module raises IRQ with its "initialized" vendor event. */
  uint32_t t0 = osKernelGetTickCount();
  while (!irq_high()) {
    if (osKernelGetTickCount() - t0 > 500u) return -1;
    osDelay(1);
  }
  bnrg_poll();
  return 0;
}

/* API imposed by the ble_core ACI layer: send one command, wait for its
 * Command Complete (copy return parameters) or Command Status. */
int32_t hci_send_req(struct hci_request *r, uint8_t async)
{
  (void)async;
  static uint8_t cmd[BNRG_PKT_MAX];
  uint16_t opcode = (uint16_t)(((r->ogf & 0x3Fu) << 10) | (r->ocf & 0x3FFu));

  if (r->clen + 4 > sizeof cmd) return -1;
  cmd[0] = HCI_COMMAND_PKT;
  cmd[1] = (uint8_t)(opcode & 0xFF);
  cmd[2] = (uint8_t)(opcode >> 8);
  cmd[3] = (uint8_t)r->clen;
  if (r->clen) memcpy(&cmd[4], r->cparam, r->clen);
  if (spi_write(cmd, 4 + r->clen) != 0) {
    timeouts++;
    return -1;
  }

  uint32_t t0 = osKernelGetTickCount();
  for (;;) {
    if (osKernelGetTickCount() - t0 > CMD_TIMEOUT_MS) {
      timeouts++;
      return -1;
    }
    if (!irq_high()) {
      osDelay(1);
      continue;
    }
    int n = spi_read(rx_pkt, sizeof rx_pkt);
    if (n < 3 || rx_pkt[0] != HCI_EVENT_PKT) continue;
    uint8_t evt = rx_pkt[1], plen = rx_pkt[2];
    const uint8_t *p = &rx_pkt[3];

    if (evt == EVT_CMD_COMPLETE && plen >= 3 && (p[1] | (p[2] << 8)) == opcode) {
      int rlen = plen - 3;
      if (rlen > r->rlen) rlen = r->rlen;
      if (rlen > 0) memcpy(r->rparam, &p[3], (size_t)rlen);
      r->rlen = (uint16_t)rlen;
      return 0;
    }
    if (evt == EVT_CMD_STATUS && plen >= 4 && (p[2] | (p[3] << 8)) == opcode) {
      if (r->event == EVT_CMD_STATUS) {
        if (r->rlen) *(uint8_t *)r->rparam = p[0];
        return 0;
      }
      if (p[0] != 0) return -1;
      continue;                       /* pending: a Command Complete follows */
    }
    dispatch(rx_pkt, n);             /* unrelated async event */
  }
}
