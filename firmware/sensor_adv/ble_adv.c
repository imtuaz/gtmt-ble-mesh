/*
 * ble_adv.c - Dong goi + MA HOA goi quang ba (AES-128-CCM, lop L1 cua Cau 3).
 */
#include "ble_adv.h"

#include <string.h>
#include "sl_bt_api.h"
#include "em_system.h"

#include "gtmt_mesh.h"
#include "gtmt_crypto.h"
#include "secrets.h"

#define ADV_MAX_LEN 31

static uint8_t  adv_handle = 0xFF;
static uint8_t  adv_data[ADV_MAX_LEN];
static uint8_t  adv_len;
static uint8_t  rsp_data[ADV_MAX_LEN];
static uint8_t  rsp_len;
static uint16_t cur_interval_ms;
static uint16_t my_src;

static uint32_t ms_to_adv_units(uint16_t ms)
{
  return (uint32_t)ms * 16u / 10u;   /* don vi 0.625 ms */
}

static void push_data(void)
{
  if (adv_handle != 0xFF && adv_len > 0) {
    sl_bt_legacy_advertiser_set_data(adv_handle, sl_bt_advertiser_advertising_data_packet,
                                     adv_len, adv_data);
  }
}

/* Dong goi 1 mau thanh khung L1 da ma hoa */
static void build_packet(const gtmt_sample_t *s, uint32_t ctr)
{
  uint8_t pt[GTMT_SAMPLE_WIRE];
  gtmt_sample_pack(s, pt);

  uint8_t i = 0;
  adv_data[i++] = 0x02;            /* Flags */
  adv_data[i++] = 0x01;
  adv_data[i++] = 0x06;
  uint8_t len_pos = i++;           /* do dai AD, dien sau */
  adv_data[i++] = 0xFF;
  adv_data[i++] = (uint8_t)(BLE_COMPANY_ID & 0xFF);
  adv_data[i++] = (uint8_t)(BLE_COMPANY_ID >> 8);
  adv_data[i++] = BLE_ADV_VERSION;
  int n = gtmt_frame_seal(GTMT_KEY_L1, GTMT_FT_ADV_SAMPLE, my_src, ctr, pt, sizeof(pt),
                          &adv_data[i], sizeof(adv_data) - i);
  if (n <= 0) {
    adv_len = 0;
    return;
  }
  i = (uint8_t)(i + n);
  adv_data[len_pos] = (uint8_t)(i - len_pos - 1);
  adv_len = i;
}

void ble_adv_start(const char *name, uint16_t interval_ms)
{
  if (adv_handle == 0xFF) {
    sl_bt_advertiser_create_set(&adv_handle);
  }
  my_src = (uint16_t)(SYSTEM_GetUnique() & 0xFFFF);

  /* Ten -> scan response */
  size_t n = strlen(name);
  if (n > ADV_MAX_LEN - 2) {
    n = ADV_MAX_LEN - 2;
  }
  rsp_data[0] = (uint8_t)(n + 1);
  rsp_data[1] = 0x09;
  memcpy(&rsp_data[2], name, n);
  rsp_len = (uint8_t)(n + 2);
  sl_bt_legacy_advertiser_set_data(adv_handle, sl_bt_advertiser_scan_response_packet,
                                   rsp_len, rsp_data);

  /* Truoc lan do dau tien: chi phat Flags (chua co du lieu -> Client bo qua).
   * Khong phat khung voi ctr = 0, neu khong Client se tinh nham la goi phat lai. */
  adv_data[0] = 0x02;
  adv_data[1] = 0x01;
  adv_data[2] = 0x06;
  adv_len = 3;
  cur_interval_ms = interval_ms;
  sl_bt_advertiser_set_timing(adv_handle, ms_to_adv_units(interval_ms),
                              ms_to_adv_units(interval_ms), 0, 0);
  sl_bt_advertiser_set_channel_map(adv_handle, 7);   /* ca 3 kenh 37, 38, 39 */
  push_data();
  sl_bt_legacy_advertiser_start(adv_handle, sl_bt_legacy_advertiser_scannable);
}

void ble_adv_set_interval(uint16_t interval_ms)
{
  if (adv_handle == 0xFF || interval_ms == cur_interval_ms) {
    return;
  }
  cur_interval_ms = interval_ms;
  sl_bt_advertiser_stop(adv_handle);
  sl_bt_advertiser_set_timing(adv_handle, ms_to_adv_units(interval_ms),
                              ms_to_adv_units(interval_ms), 0, 0);
  sl_bt_legacy_advertiser_start(adv_handle, sl_bt_legacy_advertiser_scannable);
}

void ble_adv_update(const gtmt_data_t *d)
{
  gtmt_sample_t s = { 0 };
  if (d->si_status == SENS_OK) {
    s.t1 = d->si_t;
    s.h1 = d->si_rh;
    s.status |= GTMT_ST_S1_OK;
  }
  if (d->dht_status == SENS_OK) {
    s.t2 = d->dht_t;
    s.h2 = d->dht_rh;
    s.status |= GTMT_ST_S2_OK;
  }
  /* ctr tang dan qua moi lan do va qua moi lan khoi dong -> nonce khong bao gio lap lai */
  build_packet(&s, gtmt_make_ctr(d->boot_count & 0xFFF, d->meas_seq));
  push_data();
}

int ble_adv_ready(void) { return adv_handle != 0xFF; }
