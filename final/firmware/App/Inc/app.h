#ifndef APP_H
#define APP_H

/* Called from main() after peripherals are initialised and before
 * osKernelStart(): creates all application tasks and RTOS objects. */
void app_start(void);

/* Thread-safe printf to USART1 (ST-LINK VCP, 115200 8N1).
 * Only call from task context. */
void uart_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif /* APP_H */
