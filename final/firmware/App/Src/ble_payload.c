/* BLE payload encoding (contract with the phone app, see ble_payload.h). */
#include "ble_payload.h"

void ble_encode_event(const kw_event_t *ev, uint8_t out[BLE_EVENT_LEN])
{
  out[0] = ev->seq;
  out[1] = (uint8_t)ev->dir;
  out[2] = ev->confidence;
  out[3] = ev->keyword_id;
  out[4] = (uint8_t)ev->angle_deg;
  out[5] = (uint8_t)ev->angle_left_deg;
  out[6] = (uint8_t)ev->angle_right_deg;
}

void ble_encode_status(uint16_t uptime_s, uint8_t state, uint8_t flags, uint8_t out[4])
{
  out[0] = (uint8_t)(uptime_s & 0xFFu);
  out[1] = (uint8_t)(uptime_s >> 8);
  out[2] = state;
  out[3] = flags;
}
