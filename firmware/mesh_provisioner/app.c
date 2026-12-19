/*
 * app.c - mesh_provisioner (Cau 3): TU DONG provision va cau hinh moi node GTMT.
 *
 * Quy trinh cho tung node (lan luot, 1 node 1 luc):
 *   thay beacon chua provision (PB-ADV) -> provision -> them AppKey -> bind AppKey vao vendor
 *   model (0x1221/0x2222) -> dang ky 4 nhom 0xC010..0xC013 -> xong -> node tiep theo.
 * Buoc nao loi / qua 20 s khong tra loi thi thu lai (toi da 3 lan), van loi thi bo qua node do.
 * Node da tung provision (con trong DDB) ma bi factory reset -> xoa khoi DDB roi provision lai.
 *
 * Vai tro (Client/Relay/Server) do tung node tu chon bang nut, nen Provisioner cau hinh moi
 * node GIONG NHAU (dang ky du 4 nhom), node tu loc theo vai tro.
 *
 * Nut: giu PB0 luc khoi dong = xoa toan bo mang (full factory reset).
 *      PB1 = in danh sach node ra cong COM (Simplicity: Launch Console / PuTTY 115200).
 * Sau khi provision xong, mang Mesh chay KHONG can Provisioner (khoa da luu trong tung node)
 * -> co the nap lai board nay thanh board cam bien (sensor_adv).
 */
#include <stdio.h>
#include <string.h>

#include "sl_component_catalog.h"
#include "sl_bt_api.h"
#include "sl_btmesh_api.h"
#include "sl_sleeptimer.h"
#include "app.h"
#include "app_log.h"
#include "app_button_press.h"
#include "sl_simple_button_instances.h"
#include "sl_btmesh_factory_reset.h"
#ifdef SL_CATALOG_BTMESH_WSTK_LCD_PRESENT
#include "sl_btmesh_wstk_lcd.h"
#endif

#include "gtmt_mesh.h"
#include "secrets.h"

#define NETKEY_INDEX     0
#define APPKEY_INDEX     0
#define MAX_DEV          8
#define MAX_TRIES        3
#define STEP_TIMEOUT_S   20

#ifdef SL_CATALOG_BTMESH_WSTK_LCD_PRESENT
#define LCD(row, ...)  do { char _l[24]; snprintf(_l, sizeof(_l), __VA_ARGS__); \
                            sl_btmesh_LCD_write(_l, (row)); } while (0)
#else
#define LCD(row, ...)  do { } while (0)
#endif

static const uint16_t groups[] = { GTMT_GRP_TO_RELAY, GTMT_GRP_TO_SERVER, GTMT_GRP_CTRL,
                                   GTMT_GRP_ACK };
#define NUM_GROUPS (sizeof(groups) / sizeof(groups[0]))

typedef enum { DEV_EMPTY = 0, DEV_SEEN, DEV_BUSY, DEV_DONE, DEV_FAILED } node_state_t;

typedef struct {
  uuid_128    uuid;
  bd_addr     addr;
  int8_t      rssi;
  node_state_t state;
  uint16_t    mesh_addr;
  uint8_t     ddb_cleared;
} node_t;

typedef enum { ST_IDLE, ST_PROV, ST_APPKEY, ST_BIND, ST_SUB } step_t;

static node_t    devs[MAX_DEV];
static int      cur = -1;           /* node dang xu ly */
static step_t   step = ST_IDLE;
static uint8_t  sub_idx;
static uint8_t  tries;
static uint32_t step_t0;
static uint32_t ticks;
static bool     ready;
static uint8_t  n_done, n_failed;

static volatile bool flag_tick;
static volatile uint8_t pending_button = 0xFF;
static sl_sleeptimer_timer_handle_t tick_timer;

/* ------------------------------------------------------------------ */
static void lcd_status(const char *s)
{
  LCD(2, "%s", s);
  app_log("%s\r\n", s);
}

static void lcd_summary(void)
{
  LCD(4, "Da xong : %u node", n_done);
  LCD(5, "Loi     : %u node", n_failed);
  int seen = 0;
  for (int i = 0; i < MAX_DEV; i++) {
    seen += devs[i].state != DEV_EMPTY;
  }
  LCD(6, "Da thay : %d node", seen);
  LCD(8, "PB1: in danh sach");
  LCD(9, "Giu PB0+RST: xoa mang");
}

static int find_dev(const uuid_128 *u)
{
  for (int i = 0; i < MAX_DEV; i++) {
    if (devs[i].state != DEV_EMPTY && memcmp(devs[i].uuid.data, u->data, 16) == 0) {
      return i;
    }
  }
  return -1;
}

static void print_table(void)
{
  app_log("\r\n--- Danh sach node (%u xong, %u loi) ---\r\n", n_done, n_failed);
  static const char *st[] = { "", "cho", "dang lam", "XONG", "LOI" };
  for (int i = 0; i < MAX_DEV; i++) {
    if (devs[i].state == DEV_EMPTY) {
      continue;
    }
    app_log("%d. UUID ..%02X%02X  BT %02X:%02X  RSSI %d  mesh 0x%04X  %s\r\n", i,
            devs[i].uuid.data[1], devs[i].uuid.data[0], devs[i].addr.addr[1],
            devs[i].addr.addr[0], devs[i].rssi, devs[i].mesh_addr, st[devs[i].state]);
  }
}

/* ------------------------------------------------------------------ */
static void start_next(void);

static void finish_dev(bool ok)
{
  if (cur >= 0) {
    devs[cur].state = ok ? DEV_DONE : DEV_FAILED;
    if (ok) {
      n_done++;
      LCD(3, "Node 0x%04X: XONG", devs[cur].mesh_addr);
      app_log(">>> Node 0x%04X da cau hinh xong\r\n", devs[cur].mesh_addr);
    } else {
      n_failed++;
      LCD(3, "Node ..%02X%02X: LOI", devs[cur].uuid.data[1], devs[cur].uuid.data[0]);
    }
  }
  cur = -1;
  step = ST_IDLE;
  lcd_summary();
  start_next();
}

/* Thuc hien (hoac thu lai) buoc hien tai */
static void do_step(void)
{
  sl_status_t sc = SL_STATUS_OK;
  uint32_t h;
  node_t *d = &devs[cur];
  step_t0 = ticks;

  switch (step) {
    case ST_PROV:
      LCD(3, "Provision ..%02X%02X", d->uuid.data[1], d->uuid.data[0]);
      sc = sl_btmesh_prov_create_provisioning_session(NETKEY_INDEX, d->uuid, 0);
      if (sc == SL_STATUS_OK) {
        sc = sl_btmesh_prov_provision_adv_device(d->uuid);
      }
      break;
    case ST_APPKEY:
      LCD(3, "0x%04X: AppKey", d->mesh_addr);
      sc = sl_btmesh_config_client_add_appkey(NETKEY_INDEX, d->mesh_addr, APPKEY_INDEX,
                                              NETKEY_INDEX, &h);
      break;
    case ST_BIND:
      LCD(3, "0x%04X: bind model", d->mesh_addr);
      sc = sl_btmesh_config_client_bind_model(NETKEY_INDEX, d->mesh_addr, 0, GTMT_VENDOR_ID,
                                              GTMT_MODEL_ID, APPKEY_INDEX, &h);
      break;
    case ST_SUB:
      LCD(3, "0x%04X: sub %04X", d->mesh_addr, groups[sub_idx]);
      sc = sl_btmesh_config_client_add_model_sub(NETKEY_INDEX, d->mesh_addr, 0, GTMT_VENDOR_ID,
                                                 GTMT_MODEL_ID, groups[sub_idx], &h);
      break;
    default:
      return;
  }
  if (sc != SL_STATUS_OK) {
    app_log("Buoc %d loi ngay khi gui: 0x%04lX\r\n", step, (unsigned long)sc);
    /* De bo dem thoi gian xu ly thu lai sau ~2 s */
    step_t0 = ticks - STEP_TIMEOUT_S + 2;
  }
}

static void retry_or_fail(const char *why, uint16_t code)
{
  app_log("Buoc %d that bai (%s 0x%04X), lan %u/%u\r\n", step, why, code, tries + 1, MAX_TRIES);
  if (++tries < MAX_TRIES) {
    do_step();
    return;
  }
  if (step == ST_APPKEY) {
    /* Node co the da co AppKey tu lan truoc -> van thu bind */
    tries = 0;
    step = ST_BIND;
    do_step();
    return;
  }
  finish_dev(false);
}

static void next_step(step_t s)
{
  step = s;
  tries = 0;
  do_step();
}

static void start_next(void)
{
  if (!ready || cur >= 0) {
    return;
  }
  for (int i = 0; i < MAX_DEV; i++) {
    if (devs[i].state == DEV_SEEN) {
      cur = i;
      devs[i].state = DEV_BUSY;
      next_step(ST_PROV);
      return;
    }
  }
  lcd_status("Dang quet node...");
}

/* ------------------------------------------------------------------ */
static void tick_cb(sl_sleeptimer_timer_handle_t *h, void *d)
{
  (void)h; (void)d;
  flag_tick = true;
}

void app_button_press_cb(uint8_t button, uint8_t duration)
{
  pending_button = (uint8_t)(button | (duration << 4));
}

void app_init(void)
{
  app_log("\r\n===== GTMT mesh_provisioner =====\r\n");
  app_button_press_enable();
  sl_sleeptimer_start_periodic_timer_ms(&tick_timer, 1000, tick_cb, NULL, 0, 0);
}

void app_process_action(void)
{
  if (pending_button != 0xFF) {
    uint8_t b = pending_button;
    pending_button = 0xFF;
    if ((b & 0x0F) == 1) {
      print_table();
    }
  }
  if (flag_tick) {
    flag_tick = false;
    ticks++;
    if (cur >= 0 && step != ST_IDLE && ticks - step_t0 >= STEP_TIMEOUT_S) {
      retry_or_fail("qua thoi gian", 0);
    }
  }
}

/* ------------------------------------------------------------------ */
void sl_bt_on_event(sl_bt_msg_t *evt)
{
  switch (SL_BT_MSG_ID(evt->header)) {
    case sl_bt_evt_system_boot_id:
      LCD(1, "GTMT PROVISIONER");
      if (sl_simple_button_get_state(&sl_button_btn0) == SL_SIMPLE_BUTTON_PRESSED) {
        lcd_status("Xoa toan bo mang...");
        sl_btmesh_initiate_full_reset();
      }
      break;
    default:
      break;
  }
}

void sl_btmesh_on_event(sl_btmesh_msg_t *evt)
{
  switch (SL_BT_MSG_ID(evt->header)) {
    case sl_btmesh_evt_prov_initialized_id: {
      if (evt->data.evt_prov_initialized.networks == 0) {
        size_t klen = 0;
        uint8_t kbuf[16];
        sl_status_t s1 = sl_btmesh_prov_create_network(NETKEY_INDEX, 16, GTMT_MESH_NETKEY);
        sl_status_t s2 = sl_btmesh_prov_create_appkey(NETKEY_INDEX, APPKEY_INDEX, 16,
                                                      GTMT_MESH_APPKEY, sizeof(kbuf), &klen, kbuf);
        app_log("Tao mang moi: netkey 0x%04lX, appkey 0x%04lX\r\n", (unsigned long)s1,
                (unsigned long)s2);
      } else {
        app_log("Dung lai mang da co (dia chi provisioner 0x%04X)\r\n",
                evt->data.evt_prov_initialized.address);
      }
      sl_status_t sc = sl_btmesh_prov_scan_unprov_beacons();
      app_log("Bat dau quet beacon: 0x%04lX\r\n", (unsigned long)sc);
      ready = true;
      lcd_summary();
      start_next();
      break;
    }

    case sl_btmesh_evt_prov_initialization_failed_id:
      lcd_status("Khoi tao LOI");
      break;

    case sl_btmesh_evt_prov_unprov_beacon_id: {
      sl_btmesh_evt_prov_unprov_beacon_t *b = &evt->data.evt_prov_unprov_beacon;
      if (b->bearer != 0) {
        break;                                      /* chi dung PB-ADV */
      }
      int i = find_dev(&b->uuid);
      if (i < 0) {
        for (i = 0; i < MAX_DEV && devs[i].state != DEV_EMPTY; i++) {
        }
        if (i == MAX_DEV) {
          break;
        }
        memset(&devs[i], 0, sizeof(devs[i]));
        devs[i].uuid = b->uuid;
        devs[i].addr = b->address;
        devs[i].state = DEV_SEEN;
        app_log("Thay node moi ..%02X%02X RSSI %d\r\n", b->uuid.data[1], b->uuid.data[0], b->rssi);
      } else if (devs[i].state == DEV_DONE || devs[i].state == DEV_FAILED) {
        /* Node da xong ma van phat beacon = no vua bi factory reset -> lam lai */
        devs[i].state = DEV_SEEN;
        devs[i].ddb_cleared = 0;
      }
      devs[i].rssi = b->rssi;
      lcd_summary();
      start_next();
      break;
    }

    case sl_btmesh_evt_prov_device_provisioned_id:
      if (cur >= 0 && step == ST_PROV) {
        devs[cur].mesh_addr = evt->data.evt_prov_device_provisioned.address;
        app_log("Provision xong -> dia chi 0x%04X\r\n", devs[cur].mesh_addr);
        next_step(ST_APPKEY);
      }
      break;

    case sl_btmesh_evt_prov_provisioning_failed_id:
      if (cur >= 0 && step == ST_PROV) {
        /* Co the node con trong DDB tu lan truoc: xoa roi thu lai (1 lan) */
        if (!devs[cur].ddb_cleared) {
          devs[cur].ddb_cleared = 1;
          sl_btmesh_prov_delete_ddb_entry(devs[cur].uuid);
          app_log("Xoa node khoi DDB va thu lai\r\n");
        }
        retry_or_fail("provision", evt->data.evt_prov_provisioning_failed.reason);
      }
      break;

    case sl_btmesh_evt_config_client_appkey_status_id:
      if (cur >= 0 && step == ST_APPKEY) {
        uint16_t r = evt->data.evt_config_client_appkey_status.result;
        if (r == SL_STATUS_OK) {
          next_step(ST_BIND);
        } else {
          retry_or_fail("appkey", r);
        }
      }
      break;

    case sl_btmesh_evt_config_client_binding_status_id:
      if (cur >= 0 && step == ST_BIND) {
        uint16_t r = evt->data.evt_config_client_binding_status.result;
        if (r == SL_STATUS_OK) {
          sub_idx = 0;
          next_step(ST_SUB);
        } else {
          retry_or_fail("bind", r);
        }
      }
      break;

    case sl_btmesh_evt_config_client_model_sub_status_id:
      if (cur >= 0 && step == ST_SUB) {
        uint16_t r = evt->data.evt_config_client_model_sub_status.result;
        if (r == SL_STATUS_OK) {
          if (++sub_idx < NUM_GROUPS) {
            next_step(ST_SUB);
          } else {
            finish_dev(true);
          }
        } else {
          retry_or_fail("sub", r);
        }
      }
      break;

    case sl_btmesh_evt_node_reset_id:
      sl_btmesh_initiate_full_reset();
      break;

    default:
      break;
  }
}
