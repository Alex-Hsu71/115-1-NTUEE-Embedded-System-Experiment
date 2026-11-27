/* BLE payload encoding (contract with the phone app, see ble_payload.h). */
#include "ble_payload.h"

static void put16(uint8_t *out, int16_t v)
{
  out[0] = (uint8_t)((uint16_t)v & 0xFFu);
  out[1] = (uint8_t)((uint16_t)v >> 8);
}

void ble_encode_event(const kw_event_t *ev, uint8_t out[BLE_EVENT_LEN])
{
  out[0] = ev->seq;
  out[1] = (uint8_t)ev->dir;
  out[2] = ev->confidence;
  out[3] = ev->keyword_id;
  out[4] = ev->mode;
  put16(&out[5], ev->angle_deg);
  put16(&out[7], ev->angle_left_deg);
  put16(&out[9], ev->angle_right_deg);
}

void ble_encode_status(uint16_t uptime_s, uint8_t state, uint8_t flags, uint8_t out[4])
{
  out[0] = (uint8_t)(uptime_s & 0xFFu);
  out[1] = (uint8_t)(uptime_s >> 8);
  out[2] = state;
  out[3] = flags;
}
