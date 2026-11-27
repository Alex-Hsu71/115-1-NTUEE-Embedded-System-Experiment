/* Text commands on USART1 for resource-budget experiments.
 *   arena <bytes>        1..KWD_ARENA_MAX         stub arena size
 *   cpu <us>             0..1000000               stub CPU time per inference
 *   period <ms>          20..1000, multiple of 20 inference period
 *   fake button|off      fake keyword from the blue button / disabled
 *   fake timer <s>       1..60                    fake keyword every <s> seconds
 *   report               print #BUDGET
 *   tilt                 print board tilt from the accelerometer (#TILT) */
#ifndef UART_CMD_H
#define UART_CMD_H

#include <stdint.h>

typedef enum { CMD_NONE, CMD_ARENA, CMD_CPU, CMD_PERIOD, CMD_FAKE, CMD_REPORT, CMD_TILT, CMD_ERR } cmd_kind_t;
typedef enum { FAKE_OFF, FAKE_BUTTON, FAKE_TIMER } fake_mode_t;

typedef struct {
  cmd_kind_t  kind;
  uint32_t    value;
  fake_mode_t fake;
} uart_cmd_t;

/* Returns 0 on success (kind may be CMD_NONE for an empty line),
 * -1 with kind = CMD_ERR for unknown commands or out-of-range values.
 * Trailing CR/LF and surrounding spaces are ignored. */
int uart_cmd_parse(const char *line, uart_cmd_t *out);

#endif /* UART_CMD_H */
