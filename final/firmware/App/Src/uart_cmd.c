/* UART command parser (spec 5.3 "uart_cmd"). */
#include "uart_cmd.h"

#include <string.h>

#include "app_config.h"

#define MAX_TOKENS 3
#define TOKEN_LEN  16

static int tokenize(const char *line, char tok[MAX_TOKENS][TOKEN_LEN])
{
  int n = 0;
  const char *p = line;
  while (*p) {
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (!*p) break;
    if (n == MAX_TOKENS) return -1;
    int len = 0;
    while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
      if (len == TOKEN_LEN - 1) return -1;
      tok[n][len++] = *p++;
    }
    tok[n][len] = '\0';
    n++;
  }
  return n;
}

/* Strict unsigned decimal: digits only, value <= max. */
static int parse_u32(const char *s, uint32_t max, uint32_t *out)
{
  uint64_t v = 0;
  if (!*s) return -1;
  for (; *s; s++) {
    if (*s < '0' || *s > '9') return -1;
    v = v * 10u + (uint64_t)(*s - '0');
    if (v > max) return -1;
  }
  *out = (uint32_t)v;
  return 0;
}

static int fail(uart_cmd_t *out)
{
  out->kind = CMD_ERR;
  return -1;
}

int uart_cmd_parse(const char *line, uart_cmd_t *out)
{
  char tok[MAX_TOKENS][TOKEN_LEN];
  uint32_t v = 0;

  out->kind = CMD_NONE;
  out->value = 0;
  out->fake = FAKE_OFF;

  int n = tokenize(line, tok);
  if (n < 0) return fail(out);
  if (n == 0) return 0;

  if (strcmp(tok[0], "report") == 0 && n == 1) {
    out->kind = CMD_REPORT;
    return 0;
  }
  if (strcmp(tok[0], "tilt") == 0 && n == 1) {
    out->kind = CMD_TILT;
    return 0;
  }
  if (strcmp(tok[0], "arena") == 0 && n == 2) {
    if (parse_u32(tok[1], KWD_ARENA_MAX, &v) || v == 0) return fail(out);
    out->kind = CMD_ARENA;
    out->value = v;
    return 0;
  }
  if (strcmp(tok[0], "cpu") == 0 && n == 2) {
    if (parse_u32(tok[1], 1000000u, &v)) return fail(out);
    out->kind = CMD_CPU;
    out->value = v;
    return 0;
  }
  if (strcmp(tok[0], "period") == 0 && n == 2) {
    if (parse_u32(tok[1], 1000u, &v) || v < 20u || v % AUDIO_BLOCK_MS) return fail(out);
    out->kind = CMD_PERIOD;
    out->value = v;
    return 0;
  }
  if (strcmp(tok[0], "fake") == 0) {
    if (n == 2 && strcmp(tok[1], "button") == 0) out->fake = FAKE_BUTTON;
    else if (n == 2 && strcmp(tok[1], "off") == 0) out->fake = FAKE_OFF;
    else if (n == 3 && strcmp(tok[1], "timer") == 0) {
      if (parse_u32(tok[2], 60u, &v) || v == 0) return fail(out);
      out->fake = FAKE_TIMER;
      out->value = v;
    } else {
      return fail(out);
    }
    out->kind = CMD_FAKE;
    return 0;
  }
  return fail(out);
}
