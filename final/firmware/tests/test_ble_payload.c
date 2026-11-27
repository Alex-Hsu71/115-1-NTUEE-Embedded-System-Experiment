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
  kw_event_t ev = { 3, DIR_LEFT, 90, 2, -30, -45, -12, EVENT_MODE_MIRRORED };
  uint8_t b[BLE_EVENT_LEN] = { 0 };
  ble_encode_event(&ev, b);
  CHECK(BLE_EVENT_LEN == 11);
  CHECK(b[4] == 0);
  CHECK(b[5] == 0xE2 && b[6] == 0xFF);
  CHECK(b[7] == 0xD3 && b[8] == 0xFF);
  CHECK(b[9] == 0xF4 && b[10] == 0xFF);
  kw_event_t u = { 4, DIR_UNCERTAIN, 0, 2, FUSION_ANGLE_UNKNOWN, FUSION_ANGLE_UNKNOWN, FUSION_ANGLE_UNKNOWN, 0 };
  ble_encode_event(&u, b);
  for (int i = 5; i < 11; i += 2) CHECK(b[i] == 0x00 && b[i + 1] == 0x80);
}

static void test_encode_event_360(void)
{
  TEST_BEGIN("encode_event_360");
  kw_event_t ev = { 4, DIR_UNCERTAIN, 70, 2, 178, 165, -170, EVENT_MODE_360 };
  uint8_t b[BLE_EVENT_LEN] = { 0 };
  ble_encode_event(&ev, b);
  CHECK(b[4] == 1);
  CHECK(b[5] == 0xB2 && b[6] == 0x00);
  CHECK(b[7] == 0xA5 && b[8] == 0x00);
  CHECK(b[9] == 0x56 && b[10] == 0xFF);
}

static void test_encode_status_flags(void)
{
  TEST_BEGIN("encode_status_flags");
  uint8_t b[4] = { 0 };
  ble_encode_status(5, BLE_STATE_LISTENING, BLE_FLAG_B_LINKED, b);
  CHECK(b[3] == 0x01);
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
  test_encode_event_360();
  test_encode_status_flags();
  TEST_MAIN_END();
}
