/* "NameAlert" BLE peripheral (spec 5.3 "ble"). The phone app relies on these
 * UUIDs and on the payloads in ble_payload.h.
 *   Service  f2269328-c07c-4116-9918-222d1069d3ba
 *   Event    dba22a1d-d8db-48b8-afc5-974ffe7f5dc5  notify+read, 7 B
 *   Status   de38e7d1-3c2c-41b1-b1a7-10cb9877633f  notify+read, 4 B, every 2 s */
#ifndef BLE_APP_H
#define BLE_APP_H

#include <stdint.h>

#include "fusion.h"

#define BLE_DEVICE_NAME "NameAlert"

int  ble_app_init(void);           /* 0 on success; task context */
void ble_app_process(void);        /* handle pending module events */
int  ble_app_is_connected(void);
int  ble_app_send_event(const kw_event_t *ev);            /* -1 if not connected */
int  ble_app_send_status(uint16_t uptime_s, uint8_t state, uint8_t flags);  /* flags: BLE_FLAG_* */

#endif /* BLE_APP_H */
