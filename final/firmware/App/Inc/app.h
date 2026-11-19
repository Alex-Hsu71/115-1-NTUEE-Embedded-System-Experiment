#ifndef APP_H
#define APP_H

#include <stdint.h>

/* Called from main() after peripherals are initialised and before
 * osKernelStart(): creates all application tasks and RTOS objects. */
void app_start(void);

/* Thread-safe printf to USART1 (ST-LINK VCP, 115200 8N1).
 * Only call from task context. */
void uart_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#include "doa.h"
/* Copies DOA frames with t_ms > t_from_ms (oldest first) under a critical section. */
void doa_ring_copy_since(uint32_t t_from_ms, doa_frame_t *out, int max, int *n);

#endif /* APP_H */
