#include "app_config.h"
#include "test_util.h"
#include "uart_cmd.h"

static uart_cmd_t c;

static int ok(const char *s, cmd_kind_t kind, uint32_t value)
{
  return uart_cmd_parse(s, &c) == 0 && c.kind == kind && c.value == value;
}

static int err(const char *s)
{
  return uart_cmd_parse(s, &c) == -1 && c.kind == CMD_ERR;
}

static void test_cmd_ok(void)
{
  TEST_BEGIN("ok");
  CHECK(ok("arena 98304", CMD_ARENA, 98304));
  CHECK(ok("cpu 15000", CMD_CPU, 15000));
  CHECK(ok("cpu 0", CMD_CPU, 0));
  CHECK(ok("period 40", CMD_PERIOD, 40));
  CHECK(ok("period 40\r\n", CMD_PERIOD, 40));
  CHECK(ok("fake button", CMD_FAKE, 0) && c.fake == FAKE_BUTTON);
  CHECK(ok("fake timer 5", CMD_FAKE, 5) && c.fake == FAKE_TIMER);
  CHECK(ok("fake off", CMD_FAKE, 0) && c.fake == FAKE_OFF);
  CHECK(ok("report", CMD_REPORT, 0));
  CHECK(ok("  report  ", CMD_REPORT, 0));
  CHECK(ok("tilt", CMD_TILT, 0));
  CHECK(err("tilt 3"));
}

static void test_cmd_empty(void)
{
  TEST_BEGIN("empty");
  CHECK(ok("", CMD_NONE, 0));
  CHECK(ok("\r\n", CMD_NONE, 0));
}

static void test_cmd_rejects_out_of_range(void)
{
  TEST_BEGIN("rejects_out_of_range");
  CHECK(err("arena 999999999"));
  CHECK(err("arena 0"));
  CHECK(err("period 30"));
  CHECK(err("period 10"));
  CHECK(err("period 1020"));
  CHECK(err("cpu 2000000"));
  CHECK(err("fake timer 0"));
  CHECK(err("fake timer 61"));
  CHECK(err("fake sometimes"));
  CHECK(err("bogus"));
  CHECK(err("arena abc"));
  CHECK(err("arena 12abc"));
  CHECK(err("arena"));
  CHECK(err("cpu -5"));
}

int main(void)
{
  test_cmd_ok();
  test_cmd_empty();
  test_cmd_rejects_out_of_range();
  TEST_MAIN_END();
}
