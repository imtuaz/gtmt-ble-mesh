/*
 * ble_adv.c - Dong goi va cap nhat goi quang ba BLE.
 */
#include "ble_adv.h"

#include <string.h>
#include "sl_bt_api.h"

#define ADV_MAX_LEN 31

static uint8_t  adv_handle = 0xFF;
static uint8_t  adv_data[ADV_MAX_LEN];
static uint8_t  adv_len;
static uint8_t  manuf_off;  /* vi tri bat dau phan du lieu dong trong goi */
static uint8_t  adv_seq;
static uint16_t cur_interval_ms;

static uint32_t ms_to_adv_units(uint16_t ms)
{
  return (uint32_t)ms * 16u / 10u;   /* don vi 0.625 ms */
}

static void put_i16(uint8_t *p, int16_t v) { put_u16(p, (uint16_t)v); }

static void build_static_part(const char *name)
{
  uint8_t i = 0;
  /* Flags: LE General Discoverable + BR/EDR not supported */
  adv_data[i++] = 0x02;
  adv_data[i++] = 0x01;
  adv_data[i++] = 0x06;

  /* Manufacturer specific data: len = 1(type)+2(company)+1(ver)+1(seq)+8(data)+1(status) = 14 */
  adv_data[i++] = 14;
  adv_data[i++] = 0xFF;
  adv_data[i++] = (uint8_t)(BLE_COMPANY_ID & 0xFF);
  adv_data[i++] = (uint8_t)(BLE_COMPANY_ID >> 8);
  adv_data[i++] = BLE_ADV_VERSION;
  manuf_off = i;                  /* seq, T1, H1, T2, H2, status */
  memset(&adv_data[i], 0, 10);
  put_i16(&adv_data[i + 1], 0x7FFF);
  put_u16(&adv_data[i + 3], 0xFFFF);
  put_i16(&adv_data[i + 5], 0x7FFF);
  put_u16(&adv_data[i + 7], 0xFFFF);
  i += 10;

  /* Complete local name */
  size_t n = strlen(name);
  if (n > (size_t)(ADV_MAX_LEN - i - 2)) {
    n = (size_t)(ADV_MAX_LEN - i - 2);
  }
  adv_data[i++] = (uint8_t)(n + 1);
  adv_data[i++] = 0x09;
  memcpy(&adv_data[i], name, n);
  i = (uint8_t)(i + n);
  adv_len = i;
}

static void push_data(void)
{
  if (adv_handle != 0xFF) {
    sl_bt_legacy_advertiser_set_data(adv_handle, sl_bt_advertiser_advertising_data_packet,
                                     adv_len, adv_data);
  }
}

void ble_adv_start(const char *name, uint16_t interval_ms)
{
  if (adv_handle == 0xFF) {
    sl_bt_advertiser_create_set(&adv_handle);
  }
  build_static_part(name);
  cur_interval_ms = interval_ms;
  sl_bt_advertiser_set_timing(adv_handle, ms_to_adv_units(interval_ms),
                              ms_to_adv_units(interval_ms), 0, 0);
  sl_bt_advertiser_set_channel_map(adv_handle, 7);   /* ca 3 kenh 37, 38, 39 */
  push_data();
  sl_bt_legacy_advertiser_start(adv_handle, sl_bt_legacy_advertiser_non_connectable);
}

void ble_adv_set_interval(uint16_t interval_ms)
{
  if (adv_handle == 0xFF || interval_ms == cur_interval_ms) {
    return;
  }
  cur_interval_ms = interval_ms;
  /* Thoi gian moi chi co hieu luc sau khi khoi dong lai quang ba */
  sl_bt_advertiser_stop(adv_handle);
  sl_bt_advertiser_set_timing(adv_handle, ms_to_adv_units(interval_ms),
                              ms_to_adv_units(interval_ms), 0, 0);
  sl_bt_legacy_advertiser_start(adv_handle, sl_bt_legacy_advertiser_non_connectable);
}

void ble_adv_update(const gtmt_data_t *d)
{
  uint8_t *p = &adv_data[manuf_off];
  uint8_t status = 0;

  p[0] = ++adv_seq;
  if (d->si_status == SENS_OK) {
    put_i16(&p[1], d->si_t);
    put_u16(&p[3], d->si_rh);
    status |= 0x01;
  } else {
    put_i16(&p[1], 0x7FFF);
    put_u16(&p[3], 0xFFFF);
  }
  if (d->dht_status == SENS_OK) {
    put_i16(&p[5], d->dht_t);
    put_u16(&p[7], d->dht_rh);
    status |= 0x02;
  } else {
    put_i16(&p[5], 0x7FFF);
    put_u16(&p[7], 0xFFFF);
  }
  p[9] = status;
  push_data();
}

int ble_adv_ready(void) { return adv_handle != 0xFF; }
