/*
 * app.c - Dieu phoi toan he thong (thay the app.c cua project "Bluetooth - SoC Empty").
 *
 * Luong du lieu:
 *   sleeptimer (chu ky do) --co--> bat dau do Si7021 (khong chan) + doc DHT22 (~5 ms)
 *   --> Si7021 xong --> hai con kiem tra lan nhau --> loc
 *   --> [UART: CMD_RAW + CMD_DATA] [BLE: cap nhat goi quang ba] [LCD]
 *
 * Nguyen tac: callback cua timer (chay trong ngat) CHI dat co; moi xu ly nam trong
 * app_process_action() -> khong co ham nao chan vong lap chinh lau.
 */
#include <stdio.h>
#include <string.h>

#include "em_common.h"
#include "sl_bluetooth.h"
#include "sl_sleeptimer.h"
#include "sl_board_control.h"
#include "em_system.h"
#include "app.h"

#include "gtmt_proto.h"
#include "app_config.h"
#include "si7021_drv.h"
#include "dht22_drv.h"
#include "crosscheck.h"
#include "filter.h"
#include "uart_link.h"
#include "ble_adv.h"
#include "lcd_view.h"

#define PC_TIMEOUT_MS   6000   /* khong nhan PING trong 6 s -> coi nhu PC mat ket noi */

/* ---- Co su kien (dat trong ngat, xu ly trong vong lap) ---- */
static volatile bool flag_measure;
static volatile bool flag_tick_1s;

static sl_sleeptimer_timer_handle_t meas_timer;
static sl_sleeptimer_timer_handle_t tick_timer;

/* ---- Trang thai ---- */
static char        dev_name[12];
static uint64_t    dev_uid;
static uint32_t    boot_count;
static uint32_t    meas_seq;
static bool        measuring;
static bool        si_pending;
static gtmt_data_t cur;        /* phep do dang thuc hien */
static gtmt_data_t last;       /* ket qua da loc gan nhat */
static bool        have_last;
static filter_t    f_si_t, f_si_h, f_dht_t, f_dht_h;
static xcheck_t    xc;         /* hai cam bien kiem tra lan nhau */
static gtmt_raw_t  raw;        /* so goc cua lan do vua xong     */
static uint64_t    last_pc_tick;
static bool        pc_online;
static bool        lcd_dirty;
static int         si_ready;   /* ket qua si7021_init */

/* ------------------------------------------------------------------ */
static void meas_timer_cb(sl_sleeptimer_timer_handle_t *h, void *d)
{
  (void)h; (void)d;
  flag_measure = true;
}

static void tick_timer_cb(sl_sleeptimer_timer_handle_t *h, void *d)
{
  (void)h; (void)d;
  flag_tick_1s = true;
}

static void restart_meas_timer(void)
{
  sl_sleeptimer_stop_timer(&meas_timer);
  sl_sleeptimer_start_periodic_timer_ms(&meas_timer, (uint32_t)g_cfg.period_s * 1000u,
                                        meas_timer_cb, NULL, 0, 0);
}

static void reset_filters(void)
{
  filter_reset(&f_si_t);
  filter_reset(&f_si_h);
  filter_reset(&f_dht_t);
  filter_reset(&f_dht_h);
}

static uint32_t uptime_ms(void)
{
  uint64_t ms = 0;
  sl_sleeptimer_tick64_to_ms(sl_sleeptimer_get_tick_count64(), &ms);
  return (uint32_t)ms;
}

static void render_lcd(void)
{
  lcd_model_t m = {
    .name = dev_name,
    .cfg = &g_cfg,
    .data = have_last ? &last : NULL,
    .use = raw.use,
    .use_t = raw.use_t,
    .pc_online = pc_online,
    .err_si = si7021_error_count(),
    .err_dht = dht22_error_count(),
    .err_uart = uart_link_crc_errors()
  };
  lcd_view_render(&m);
  lcd_dirty = false;
}

/* ------------------------------------------------------------------ */
/* Gui thong tin thiet bi (dung cho BOOT va PONG) */
static void send_info(uint8_t cmd)
{
  uint8_t p[INFO_WIRE_SIZE];
  put_u32(&p[0], (uint32_t)dev_uid);
  put_u32(&p[4], (uint32_t)(dev_uid >> 32));
  put_u32(&p[8], boot_count);
  put_u32(&p[12], uptime_ms());
  p[16] = PROTO_FW_VERSION;
  uart_link_send(cmd, p, sizeof(p));
}

static void send_cfg(void)
{
  uint8_t p[CFG_WIRE_SIZE];
  cfg_encode(&g_cfg, p);
  uart_link_send(CMD_CFG, p, sizeof(p));
}

/* Xu ly 1 khung nhan tu PC */
static void on_frame(uint8_t seq, uint8_t cmd, const uint8_t *pl, uint8_t len)
{
  last_pc_tick = sl_sleeptimer_get_tick_count64();
  if (!pc_online) {
    pc_online = true;
    lcd_dirty = true;
  }

  switch (cmd) {
    case CMD_PING:
      send_info(CMD_PONG);
      break;

    case CMD_GET_CFG:
      send_cfg();
      break;

    case CMD_SET_CFG: {
      if (len != CFG_WIRE_SIZE) {
        uart_link_nack(seq, ERR_BAD_LEN);
        break;
      }
      gtmt_cfg_t c;
      cfg_decode(pl, &c);
      if (!cfg_is_valid(&c)) {
        uart_link_nack(seq, ERR_BAD_PARAM);
        break;
      }
      bool period_changed = c.period_s != g_cfg.period_s;
      bool filter_changed = c.filter_mode != g_cfg.filter_mode || c.filter_n != g_cfg.filter_n;
      g_cfg = c;
      if (app_config_save() != 0) {
        uart_link_nack(seq, ERR_NVM);   /* van ap dung nhung bao loi luu */
      } else {
        uart_link_ack(seq);
      }
      if (period_changed) {
        restart_meas_timer();
      }
      if (filter_changed) {
        reset_filters();
      }
      ble_adv_set_interval(g_cfg.adv_interval_ms);
      send_cfg();                       /* PC dong bo lai cau hinh thuc te */
      lcd_dirty = true;
      break;
    }

    case CMD_MEASURE_NOW:
      uart_link_ack(seq);
      flag_measure = true;
      break;

    default:
      uart_link_nack(seq, ERR_UNKNOWN_CMD);
      break;
  }
}

/* ------------------------------------------------------------------ */
static void begin_measurement(void)
{
  memset(&cur, 0, sizeof(cur));
  cur.boot_count = boot_count;
  cur.uptime_ms = uptime_ms();

  /* Si7021: bat dau do (khong chan) */
  si_pending = false;
  if (!(g_cfg.sensor_mask & SENSOR_MASK_SI7021)) {
    cur.si_status = SENS_DISABLED;
  } else {
    if (si_ready != SENS_OK) {
      si_ready = si7021_init();      /* thu khoi tao lai (vd: luc truoc day bi long) */
    }
    cur.si_status = (si_ready == SENS_OK) ? (uint8_t)si7021_start() : (uint8_t)si_ready;
    si_pending = (cur.si_status == SENS_OK);
  }

  /* DHT22: doc ngay trong luc Si7021 dang tu do */
  if (!(g_cfg.sensor_mask & SENSOR_MASK_DHT22)) {
    cur.dht_status = SENS_DISABLED;
  } else {
    int r = dht22_read(&cur.dht_t, &cur.dht_rh);
    if (r == SENS_BUSY && have_last) {     /* do qua nhanh -> giu gia tri cu */
      cur.dht_status = last.dht_status;
      cur.dht_t = last.dht_t;
      cur.dht_rh = last.dht_rh;
    } else {
      cur.dht_status = (uint8_t)(r == SENS_BUSY ? SENS_TIMEOUT : r);
    }
  }
  measuring = true;
}

static void finish_measurement(void)
{
  uint8_t mode = g_cfg.filter_mode, n = g_cfg.filter_n;

  /* Giu so goc de gui kem, PC dat canh so sau loc */
  raw.si_t = cur.si_t;
  raw.si_rh = cur.si_rh;
  raw.dht_t = cur.dht_t;
  raw.dht_rh = cur.dht_rh;

  /* Hai con kiem tra lan nhau TRUOC khi loc: so sai khong duoc lot vao bo dem cua bo loc */
  raw.use = xcheck_run(&xc, cur.uptime_ms, &cur.si_status, cur.si_t, &cur.dht_status, cur.dht_t);
  if (cur.si_status == SENS_MISMATCH) {
    cur.si_t = 0;
    cur.si_rh = 0;
  }
  if (cur.dht_status == SENS_MISMATCH) {
    cur.dht_t = 0;
    cur.dht_rh = 0;
  }

  if (cur.si_status == SENS_OK) {
    cur.si_t  = (int16_t)filter_push(&f_si_t, cur.si_t, mode, n);
    cur.si_rh = (uint16_t)filter_push(&f_si_h, cur.si_rh, mode, n);
  }
  if (cur.dht_status == SENS_OK) {
    cur.dht_t  = (int16_t)filter_push(&f_dht_t, cur.dht_t, mode, n);
    cur.dht_rh = (uint16_t)filter_push(&f_dht_h, cur.dht_rh, mode, n);
  }
  cur.meas_seq = ++meas_seq;
  raw.meas_seq = meas_seq;
  raw.use_t = xcheck_temp(&xc, cur.si_t, cur.dht_t);
  raw.offset = xcheck_offset(&xc);

  last = cur;
  have_last = true;
  measuring = false;

  /* 1. Gui len PC: so goc truoc, so da loc sau */
  uint8_t p[DATA_WIRE_SIZE];
  raw_encode(&raw, p);
  uart_link_send(CMD_RAW, p, RAW_WIRE_SIZE);
  data_encode(&last, p);
  uart_link_send(CMD_DATA, p, DATA_WIRE_SIZE);

  /* 2. Cap nhat goi quang ba */
  if (ble_adv_ready()) {
    ble_adv_update(&last);
  }

  /* 3. LCD */
  lcd_dirty = true;
}

/* ------------------------------------------------------------------ */
void app_init(void)
{
  dev_uid = SYSTEM_GetUnique();
  snprintf(dev_name, sizeof(dev_name), "GTMT-%04X", (unsigned)(dev_uid & 0xFFFF));

  app_config_load();
  boot_count = app_config_next_boot_count();

  /* Si7021 la module gan ngoai (BRD4180B khong noi Si7021 tren mainboard).
   * Cho module on dinh nguon sau khi cap dien */
  sl_sleeptimer_delay_millisecond(30);
  si_ready = si7021_init();
  dht22_init();

  lcd_view_init();
  uart_link_init(on_frame);
  reset_filters();
  xcheck_reset(&xc);

  restart_meas_timer();
  sl_sleeptimer_start_periodic_timer_ms(&tick_timer, 1000, tick_timer_cb, NULL, 0, 0);

  send_info(CMD_BOOT);
  send_cfg();
  flag_measure = true;    /* do ngay lan dau, khong doi het chu ky */
  lcd_dirty = true;
}

void app_process_action(void)
{
  uart_link_poll();

  if (flag_measure && !measuring) {
    flag_measure = false;
    begin_measurement();
  }

  if (measuring) {
    if (si_pending) {
      int r = si7021_poll(&cur.si_t, &cur.si_rh);
      if (r != SENS_BUSY) {
        cur.si_status = (uint8_t)r;
        si_pending = false;
        if (r != SENS_OK) {
          si_ready = SENS_NO_RESPONSE;   /* lan sau khoi tao lai */
        }
      }
    }
    if (!si_pending) {
      finish_measurement();
    }
  }

  if (flag_tick_1s) {
    flag_tick_1s = false;
    uint64_t now = sl_sleeptimer_get_tick_count64();
    if (pc_online && (now - last_pc_tick) > sl_sleeptimer_ms_to_tick(PC_TIMEOUT_MS)) {
      pc_online = false;
      lcd_dirty = true;
    }
  }

  if (lcd_dirty && !measuring) {
    render_lcd();
  }
}

/* ------------------------------------------------------------------ */
void sl_bt_on_event(sl_bt_msg_t *evt)
{
  switch (SL_BT_MSG_ID(evt->header)) {
    case sl_bt_evt_system_boot_id:
      ble_adv_start(dev_name, g_cfg.adv_interval_ms);
      if (have_last) {
        ble_adv_update(&last);
      }
      break;

    default:
      break;
  }
}
