/*
 * ble_adv.h - Quang ba BLE v2 CO MA HOA (Cau 3, lop bao mat L1).
 *
 * Goi quang ba (28 / 31 byte):
 *   [02 01 06]                          Flags
 *   [18 FF  FF FF  02  <khung L1 20 byte>]  Manufacturer Specific Data, company 0xFFFF, ver 2
 *        khung L1 = hdr(1) src(2) ctr(4) | ciphertext(9) | MIC(4)     (gtmt_crypto.h)
 *        ban ro 9 byte = T1 H1 T2 H2 (int16/uint16 LE, x100) + status (bit0 HTU21, bit1 DHT22)
 *        src = 16 bit thap cua UID chip (giong "GTMT-xxxx"), ctr = (boot << 20) | meas_seq
 * Scan response: [0A 09 'G' 'T' 'M' 'T' '-' x x x x]  (ten khong con cho trong goi chinh)
 *
 * Ai cung bat duoc goi nhung chi thay ciphertext; Client co khoa L1 moi giai ma duoc.
 * Sua 1 bit -> sai MIC; phat lai goi cu -> ctr cu -> Client tu choi.
 */
#ifndef BLE_ADV_H
#define BLE_ADV_H

#include <stdint.h>
#include "gtmt_proto.h"

#define BLE_COMPANY_ID   0xFFFF
#define BLE_ADV_VERSION  2

/* Goi sau su kien sl_bt_evt_system_boot_id */
void ble_adv_start(const char *name, uint16_t interval_ms);
void ble_adv_set_interval(uint16_t interval_ms);
void ble_adv_update(const gtmt_data_t *d);
int  ble_adv_ready(void);

#endif
