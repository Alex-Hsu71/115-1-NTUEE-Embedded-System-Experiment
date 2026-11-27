/* NameAlert GATT server on BlueNRG-MS (see ble_app.h). */
#include "ble_app.h"

#include <string.h>

#include "ble_payload.h"
#include "bluenrg_private_hal_types.h"   /* must precede the ACI headers */
#include "ble_status.h"
#include "bluenrg_aci_const.h"
#include "bluenrg_gap.h"
#include "bluenrg_gap_aci.h"
#include "bluenrg_gatt_aci.h"
#include "bluenrg_gatt_server.h"
#include "bluenrg_hal_aci.h"
#include "bnrg_hci.h"
#include "hci_const.h"
#include "link_layer.h"
#include "stm32l4xx_hal.h"

/* 128-bit UUIDs (ble_app.h), little-endian byte order as the ACI expects. */
static const uint8_t svc_uuid[16]    = { 0xba, 0xd3, 0x69, 0x10, 0x2d, 0x22, 0x18, 0x99,
                                         0x16, 0x41, 0x7c, 0xc0, 0x28, 0x93, 0x26, 0xf2 };
static const uint8_t event_uuid[16]  = { 0xc5, 0x5d, 0x7f, 0xfe, 0x4f, 0x97, 0xc5, 0xaf,
                                         0xb8, 0x48, 0xdb, 0xd8, 0x1d, 0x2a, 0xa2, 0xdb };
static const uint8_t status_uuid[16] = { 0x3f, 0x63, 0x77, 0x98, 0xcb, 0x10, 0xa7, 0xb1,
                                         0xb1, 0x41, 0x2c, 0x3c, 0xd1, 0xe7, 0x38, 0xde };

static uint16_t svc_handle, event_handle, status_handle;
static volatile int connected;
static int need_advertise;

int ble_app_is_connected(void) { return connected; }

static void on_event(const uint8_t *pkt, int len)
{
  uint8_t evt = pkt[1];
  if (evt == EVT_LE_META_EVENT && len >= 4 && pkt[3] == EVT_LE_CONN_COMPLETE) {
    connected = (len >= 5 && pkt[4] == 0);       /* status 0 = success */
  } else if (evt == EVT_DISCONN_COMPLETE) {
    connected = 0;
    need_advertise = 1;
  }
}

static int advertise(void)
{
  static const char local_name[] = { AD_TYPE_COMPLETE_LOCAL_NAME, 'N', 'a', 'm', 'e',
                                     'A', 'l', 'e', 'r', 't' };
  return aci_gap_set_discoverable(ADV_IND, 0x0040, 0x0080, PUBLIC_ADDR, NO_WHITE_LIST_USE,
                                  sizeof local_name, local_name, 0, NULL, 0, 0);
}

int ble_app_init(void)
{
  uint16_t gap_svc, name_char, appearance_char;
  uint8_t addr[6];
  uint32_t uid = HAL_GetUIDw0() ^ HAL_GetUIDw1() ^ HAL_GetUIDw2();

  if (bnrg_init(on_event) != 0) return -1;

  /* Public address from the MCU unique ID (ST company-ID prefix). */
  addr[0] = (uint8_t)uid; addr[1] = (uint8_t)(uid >> 8); addr[2] = (uint8_t)(uid >> 16);
  addr[3] = 0xE1; addr[4] = 0x80; addr[5] = 0x02;
  if (aci_hal_write_config_data(CONFIG_DATA_PUBADDR_OFFSET, CONFIG_DATA_PUBADDR_LEN, addr)) return -2;
  if (aci_gatt_init()) return -3;
  if (aci_gap_init(GAP_PERIPHERAL_ROLE, 0, (uint8_t)strlen(BLE_DEVICE_NAME), &gap_svc, &name_char,
                   &appearance_char)) return -4;
  if (aci_gatt_update_char_value(gap_svc, name_char, 0, (uint8_t)strlen(BLE_DEVICE_NAME),
                                 BLE_DEVICE_NAME)) return -5;

  /* service + 2 characteristics: 1 + 2*(decl + value + CCCD) = 7 records */
  if (aci_gatt_add_serv(UUID_TYPE_128, svc_uuid, PRIMARY_SERVICE, 7, &svc_handle)) return -6;
  if (aci_gatt_add_char(svc_handle, UUID_TYPE_128, event_uuid, BLE_EVENT_LEN, CHAR_PROP_NOTIFY | CHAR_PROP_READ,
                        ATTR_PERMISSION_NONE, GATT_DONT_NOTIFY_EVENTS, 16, 0, &event_handle)) return -7;
  if (aci_gatt_add_char(svc_handle, UUID_TYPE_128, status_uuid, 4, CHAR_PROP_NOTIFY | CHAR_PROP_READ,
                        ATTR_PERMISSION_NONE, GATT_DONT_NOTIFY_EVENTS, 16, 0, &status_handle)) return -8;

  aci_hal_set_tx_power_level(1, 4);
  if (advertise()) return -9;
  return 0;
}

void ble_app_process(void)
{
  bnrg_poll();
  if (need_advertise && !connected) {
    if (advertise() == 0) need_advertise = 0;
  }
}

int ble_app_send_event(const kw_event_t *ev)
{
  uint8_t b[BLE_EVENT_LEN];
  if (!connected) return -1;
  ble_encode_event(ev, b);
  return aci_gatt_update_char_value(svc_handle, event_handle, 0, BLE_EVENT_LEN, b) ? -1 : 0;
}

int ble_app_send_status(uint16_t uptime_s, uint8_t state, uint8_t flags)
{
  uint8_t b[4];
  ble_encode_status(uptime_s, state, flags, b);
  /* updates the readable value even when nobody is connected */
  return aci_gatt_update_char_value(svc_handle, status_handle, 0, 4, b) ? -1 : 0;
}
