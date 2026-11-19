/* Minimal blocking SPI transport for the on-board SPBTLE-RF (BlueNRG-MS),
 * replacing the scheduler-based TL of the CubeL4 BLE example so the ACI
 * layer (ble_core) can run inside one FreeRTOS task.
 * Pins (B-L4S5I-IOT01A, same as B-L475E-IOT01A): SPI3 PC10/PC11/PC12,
 * CS PD13, IRQ PE6 (EXTI6, high = data pending), RESET PA8. */
#ifndef BNRG_HCI_H
#define BNRG_HCI_H

#include <stdint.h>

#define BNRG_PKT_MAX 128

/* Called for every HCI event that is not the answer to a pending command. */
typedef void (*bnrg_event_cb_t)(const uint8_t *pkt, int len);

/* SPI + GPIO init, hardware reset, waits for the module to boot.
 * Returns 0 on success. Must be called from task context. */
int bnrg_init(bnrg_event_cb_t on_event);

/* Reads and dispatches all pending events (IRQ pin high). Task context. */
void bnrg_poll(void);

/* Number of commands that timed out (diagnostics). */
uint32_t bnrg_timeouts(void);

#endif /* BNRG_HCI_H */
