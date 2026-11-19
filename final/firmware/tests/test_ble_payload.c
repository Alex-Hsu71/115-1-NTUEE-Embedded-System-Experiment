#include "ble_payload.h"
#include "test_util.h"

static void test_encode_event(void)
{
  TEST_BEGIN("encode_event");
  kw_event_t ev = { 7, DIR_RIGHT, 83, 2 };
  uint8_t b[BLE_EVENT_LEN] = { 0 };
  ble_encode_event(&ev, b);
  CHECK(b[0] == 7 && b[1] == 1 && b[2] == 83 && b[3] == 2);
}

static void test_encode_event_cone(void)
{
  TEST_BEGIN("encode_event_cone");
  kw_event_t ev = { 3, DIR_LEFT, 90, 2, -30, -45, -12 };
  uint8_t b[BLE_EVENT_LEN] = { 0 };
  ble_encode_event(&ev, b);
  CHECK(BLE_EVENT_LEN == 7);
  CHECK((int8_t)b[4] == -30 && (int8_t)b[5] == -45 && (int8_t)b[6] == -12);
  kw_event_t u = { 4, DIR_UNCERTAIN, 0, 2, FUSION_ANGLE_UNKNOWN, FUSION_ANGLE_UNKNOWN, FUSION_ANGLE_UNKNOWN };
  ble_encode_event(&u, b);
  CHECK(b[4] == 0x80 && b[5] == 0x80 && b[6] == 0x80);
}

static void test_encode_event_uncertain(void)
{
  TEST_BEGIN("encode_event_uncertain");
  kw_event_t ev = { 255, DIR_UNCERTAIN, 40, 2 };
  uint8_t b[BLE_EVENT_LEN] = { 0 };
  ble_encode_event(&ev, b);
  CHECK(b[0] == 255 && b[1] == 2 && b[2] == 40 && b[3] == 2);
}

static void test_encode_status_little_endian(void)
{
  TEST_BEGIN("encode_status_little_endian");
  uint8_t b[4] = { 9, 9, 9, 9 };
  ble_encode_status(0x1234, BLE_STATE_LISTENING, 0, b);
  CHECK(b[0] == 0x34 && b[1] == 0x12 && b[2] == 1 && b[3] == 0);
}

int main(void)
{
  test_encode_event();
  test_encode_event_uncertain();
  test_encode_event_cone();
  test_encode_status_little_endian();
  TEST_MAIN_END();
}
