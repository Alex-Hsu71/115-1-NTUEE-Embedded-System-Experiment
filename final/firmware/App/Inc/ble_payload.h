/* BLE characteristic payloads - the contract with the phone app (spec 5.3 "ble").
 *   Event  (notify, 4 B): seq, direction (0=L 1=R 2=U), confidence 0..100, keyword_id
 *   Status (notify+read, 4 B, every 2 s): uptime_s u16 LE, state (0=idle 1=listening
 *          2=cooldown), fw_flags */
#ifndef BLE_PAYLOAD_H
#define BLE_PAYLOAD_H

#include <stdint.h>

#include "fusion.h"

#define BLE_STATE_IDLE      0u
#define BLE_STATE_LISTENING 1u
#define BLE_STATE_COOLDOWN  2u

void ble_encode_event(const kw_event_t *ev, uint8_t out[4]);
void ble_encode_status(uint16_t uptime_s, uint8_t state, uint8_t flags, uint8_t out[4]);

#endif /* BLE_PAYLOAD_H */
