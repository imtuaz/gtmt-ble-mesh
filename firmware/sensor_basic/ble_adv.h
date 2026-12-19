/*
 * ble_adv.h - Quang ba BLE (legacy advertising, khong ket noi) chua du lieu cam bien.
 *
 * Goi quang ba (29 / 31 byte):
 *   [02 01 06]                                   Flags
 *   [0E FF  FF FF  01  SEQ  T1 T1  H1 H1  T2 T2  H2 H2  ST]   Manufacturer Specific Data
 *        |   |      |   |    \__ Si7021 __/  \__ DHT22 __/   ST: bit0 Si OK, bit1 DHT OK
 *        |   |      |   seq (8 bit, tang moi lan cap nhat -> app biet du lieu moi)
 *        |   |      version dinh dang = 1
 *        |   Company ID 0xFFFF (danh rieng cho thu nghiem theo Bluetooth SIG)
 *        type 0xFF
 *   [0A 09 'G' 'T' 'M' 'T' '-' x x x x]           Complete Local Name, vd "GTMT-1A2B"
 *   T: int16 x100 do C, H: uint16 x100 %RH, little-endian. 0x7FFF / 0xFFFF = khong hop le.
 */
#ifndef BLE_ADV_H
#define BLE_ADV_H

#include <stdint.h>
#include "gtmt_proto.h"

#define BLE_COMPANY_ID   0xFFFF
#define BLE_ADV_VERSION  1

/* Goi sau su kien sl_bt_evt_system_boot_id */
void ble_adv_start(const char *name, uint16_t interval_ms);
void ble_adv_set_interval(uint16_t interval_ms);
void ble_adv_update(const gtmt_data_t *d);
int  ble_adv_ready(void);

#endif
