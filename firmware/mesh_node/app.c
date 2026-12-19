/*
 * app.c - mesh_node: 1 firmware, 3 vai tro (Client / Relay / Server) cho Cau 3.
 *
 * Chon vai tro: lan dau chay (hoac giu PB1 luc khoi dong, hoac giu PB1 > 1 s luc dang chay)
 *   LCD hien menu -> PB0 = doi lua chon, PB1 = chon. Vai tro luu NVM3, reset khong mat.
 * Factory reset Mesh (xoa provisioning, giu vai tro): giu PB0 luc khoi dong.
 *
 *  CLIENT : quet goi quang ba v2 cua board cam bien -> giai ma L1 (AES-CCM) -> chong phat lai
 *           -> gom N mau lien tiep -> nen (gtmt_codec) -> ma hoa L3 -> gui Mesh.
 *           Nhan ACK tu Server -> do RTT. Moi 10 s gui STATS.
 *  RELAY  : nhan tu nhom 0xC010 -> gui lai sang 0xC011 (relay tang ung dung, khong giai ma).
 *  SERVER : nhan tu 0xC011 -> loc trung -> gui ACK -> chuyen KHUNG CON MA HOA len PC qua UART.
 *           Nhan lenh CTRL tu PC -> phat cho moi node.
 *
 * Moi xu ly nang (gui Mesh, ghi LCD, ghi NVM) chay trong vong lap chinh; ngat chi dat co.
 */
#include <stdio.h>
#include <string.h>

#include "sl_component_catalog.h"
#include "sl_bt_api.h"
#include "sl_btmesh_api.h"
#include "sl_sleeptimer.h"
#include "nvm3_default.h"
#include "app.h"
#include "app_assert.h"
#include "app_button_press.h"
#include "sl_simple_button_instances.h"
#include "sl_btmesh_factory_reset.h"
#ifdef SL_CATALOG_SIMPLE_LED_PRESENT
#include "sl_simple_led_instances.h"
#endif
#ifdef SL_CATALOG_BTMESH_WSTK_LCD_PRESENT
#include "sl_btmesh_wstk_lcd.h"
#endif

#include "gtmt_proto.h"
#include "gtmt_mesh.h"
#include "gtmt_codec.h"
#include "gtmt_crypto.h"
#include "secrets.h"
#include "uart_link.h"

/* ------------------------------------------------------------------ */
#define ELEM                  0
#define APPKEY_INDEX          0
#define STATS_PERIOD_S        10
#define BATCH_MAX_AGE_S       30     /* lo chua du N mau qua 30 s thi gui luon */
#define RTT_SLOTS             8

#define NVM_KEY_ROLE          0x0A001
#define NVM_KEY_BATCH         0x0A002
#define NVM_KEY_BOOT          0x0A003
#define NVM_KEY_NETTX         0x0A004

#define BTN_PB0               0
#define BTN_PB1               1

#ifdef SL_CATALOG_BTMESH_WSTK_LCD_PRESENT
#define LCD(row, ...)  do { char _l[24]; snprintf(_l, sizeof(_l), __VA_ARGS__); \
                            sl_btmesh_LCD_write(_l, (row)); } while (0)
#else
#define LCD(row, ...)  do { } while (0)
#endif

static const uint8_t opcodes[] = { GTMT_OP_DATA, GTMT_OP_ACK, GTMT_OP_STATS, GTMT_OP_CTRL };

static const char *const role_names[GTMT_ROLE_COUNT] = {
  "(chua chon)", "Client->Server", "Client->Relay", "Relay", "Server"
};

/* ---- Cau hinh / trang thai ---- */
static uint8_t  role;
static uint8_t  batch_n = 4;
static uint8_t  nettx = 2;
static uint32_t boot_count;
static uint16_t my_addr;
static bool     provisioned;
static bool     model_ready;
static bool     in_menu;
static uint8_t  menu_sel = GTMT_ROLE_CLIENT_DIRECT;

/* ---- Co tu ngat ---- */
static volatile bool flag_tick;
static volatile uint8_t pending_button = 0xFF;   /* ma nut nhan (button | duration << 4) */
static sl_sleeptimer_timer_handle_t tick_timer;
static uint32_t ticks;
static bool lcd_dirty = true;

/* ---- Bo dem ---- */
static uint32_t cnt[GTMT_STATS_N];
static uint32_t rtt_sum, rtt_n;

/* ---- Client ---- */
static gtmt_replay_t  adv_replay;
static uint16_t       last_adv_src;
static uint32_t       last_adv_ctr;
static bool           have_last_adv;
static gtmt_sample_t  last_sample;
static bool           have_sample;
static gtmt_sample_t  batch[GTMT_BATCH_MAX];
static uint8_t        batch_cnt;
static uint16_t       batch_src;
static uint32_t       batch_first;
static uint32_t       batch_t0;
static uint32_t       tx_n;
static struct { uint32_t ctr; uint32_t tick; } rtt_ring[RTT_SLOTS];
static uint8_t        rtt_pos;

/* ---- Server ---- */
static gtmt_replay_t  srv_replay;
static bool           pc_online;
static uint32_t       last_pc_s;
static uint8_t        ctrl_buf[GTMT_CTRL_WIRE];
static uint8_t        ctrl_repeat;

/* ---- Ghep tin nhan bi chia thanh nhieu su kien (final = 0) ---- */
static uint8_t  rx_buf[160];
static size_t   rx_len;
static uint16_t rx_src;
static uint8_t  rx_op;

/* ================================================================== */
static uint32_t now_ms(void)
{
  uint64_t ms = 0;
  sl_sleeptimer_tick64_to_ms(sl_sleeptimer_get_tick_count64(), &ms);
  return (uint32_t)ms;
}

static void nvm_read_u8(uint32_t key, uint8_t *v)
{
  uint8_t t;
  if (nvm3_readData(nvm3_defaultHandle, key, &t, 1) == ECODE_NVM3_OK) {
    *v = t;
  }
}

static void nvm_write_u8(uint32_t key, uint8_t v)
{
  nvm3_writeData(nvm3_defaultHandle, key, &v, 1);
}

static void led_blink(void)
{
#ifdef SL_CATALOG_SIMPLE_LED_PRESENT
  sl_led_toggle(&sl_led_led0);
#endif
}

static bool is_client(void)
{
  return role == GTMT_ROLE_CLIENT_DIRECT || role == GTMT_ROLE_CLIENT_RELAY;
}

/* Dia chi unicast cua Server (hoc tu goi ACK / CTRL). 0 = chua biet.
 * Gui UNICAST: tang transport co ACK tung doan + tu gui lai doan mat -> tin cay.
 * Gui vao NHOM: tin phan doan KHONG duoc ACK -> mat 1 doan la mat ca tin (do duoc PDR 55-75 %). */
static uint16_t server_addr;

static uint16_t data_dst(void)
{
  if (role == GTMT_ROLE_CLIENT_RELAY) {
    return GTMT_GRP_TO_RELAY;
  }
  return server_addr ? server_addr : GTMT_GRP_TO_SERVER;
}

static sl_status_t mesh_send(uint16_t dst, uint8_t op, const uint8_t *p, size_t len)
{
  if (!model_ready || !provisioned) {
    return SL_STATUS_INVALID_STATE;
  }
  return sl_btmesh_vendor_model_send(dst, 0, APPKEY_INDEX, ELEM, GTMT_VENDOR_ID, GTMT_MODEL_ID,
                                     0 /* duoc relay */, op, 1 /* final */, len, p);
}

static void apply_net_settings(void)
{
  /* Relay tang mang luon bat (de mang chiu duoc khi node o xa); nettx chinh tu PC */
  sl_btmesh_test_set_relay(1, 0, 0);
  sl_btmesh_test_set_nettx(nettx, 1);
}

static void reset_counters(void)
{
  memset(cnt, 0, sizeof(cnt));
  rtt_sum = rtt_n = 0;
  lcd_dirty = true;
}

/* ================================================================== */
/* LCD */
static void lcd_menu(void)
{
  LCD(1, "GTMT Mesh node");
  LCD(2, "CHON VAI TRO:");
  for (uint8_t r = 1; r < GTMT_ROLE_COUNT; r++) {
    LCD(2 + r, "%c %s", r == menu_sel ? '>' : ' ', role_names[r]);
  }
  LCD(7, " ");
  LCD(8, "PB0: doi  PB1: chon");
  LCD(9, " ");
}

static void lcd_render(void)
{
  lcd_dirty = false;
  if (in_menu) {
    lcd_menu();
    return;
  }
  LCD(1, "%s %04X", role == GTMT_ROLE_SERVER ? "SERVER" : role == GTMT_ROLE_RELAY ? "RELAY"
      : role == GTMT_ROLE_CLIENT_RELAY ? "CLIENT>R" : "CLIENT", my_addr);
  LCD(2, "%s", !provisioned ? "Cho provision..." : "Mesh: san sang");

  if (is_client()) {
    /* newlib-nano khong in duoc %f -> in so nguyen: x100 -> "dd.d" */
#define D1(v)  (int)((v) / 100), (int)((((v) < 0 ? -(v) : (v)) % 100) / 10)
    if (have_sample && (last_sample.status & GTMT_ST_S1_OK)) {
      LCD(3, "HTU T%d.%d H%d.%d", D1(last_sample.t1), D1((int)last_sample.h1));
    } else {
      LCD(3, "HTU --");
    }
    if (have_sample && (last_sample.status & GTMT_ST_S2_OK)) {
      LCD(4, "DHT T%d.%d H%d.%d", D1(last_sample.t2), D1((int)last_sample.h2));
    } else {
      LCD(4, "DHT --");
    }
    LCD(5, "Adv%5lu MIC%3lu RP%3lu", (unsigned long)cnt[0], (unsigned long)cnt[1],
        (unsigned long)cnt[2]);
    LCD(6, "Gui%5lu ACK%5lu N=%u", (unsigned long)cnt[3], (unsigned long)cnt[4], batch_n);
    if (rtt_n) {
      LCD(7, "RTT %lu/%lu/%lu ms", (unsigned long)cnt[5], (unsigned long)(rtt_sum / rtt_n),
          (unsigned long)cnt[7]);
    } else {
      LCD(7, "RTT --");
    }
  } else if (role == GTMT_ROLE_RELAY) {
    LCD(3, "Nhan     %6lu", (unsigned long)cnt[0]);
    LCD(4, "Chuyen   %6lu", (unsigned long)cnt[1]);
    LCD(5, "Loi      %6lu", (unsigned long)cnt[2]);
    LCD(6, "0xC010 -> 0xC011");
    LCD(7, "Khong co khoa L3");
  } else if (role == GTMT_ROLE_SERVER) {
    LCD(3, "DATA %6lu trung %lu", (unsigned long)cnt[0], (unsigned long)cnt[1]);
    LCD(4, "ACK  %6lu", (unsigned long)cnt[2]);
    LCD(5, "STATS%6lu", (unsigned long)cnt[3]);
    LCD(6, "PC: %s", pc_online ? "OK" : "--");
    LCD(7, "Chi thay ciphertext");
  }
  LCD(8, "nettx=%u boot=%lu", nettx, (unsigned long)boot_count);
  LCD(9, "Giu PB1: doi vai tro");
}

/* ================================================================== */
/* STATS */
static void build_stats(gtmt_stats_t *s)
{
  memset(s, 0, sizeof(*s));
  s->origin = my_addr;
  s->role = role;
  s->batch_n = batch_n;
  memcpy(s->c, cnt, sizeof(cnt));
  if (is_client() && rtt_n) {
    s->c[6] = rtt_sum / rtt_n;
  }
}

static void send_stats(void)
{
  gtmt_stats_t s;
  uint8_t p[GTMT_STATS_WIRE];
  build_stats(&s);
  gtmt_stats_pack(&s, p);
  if (role == GTMT_ROLE_SERVER) {
    uart_link_send(CMD_MESH_STATS, p, sizeof(p));     /* Server: thang len PC */
  } else if (is_client()) {
    mesh_send(data_dst(), GTMT_OP_STATS, p, sizeof(p));
  } else if (role == GTMT_ROLE_RELAY) {
    mesh_send(GTMT_GRP_TO_SERVER, GTMT_OP_STATS, p, sizeof(p));
  }
}

/* ================================================================== */
/* CLIENT */
static void client_flush(void)
{
  if (batch_cnt == 0) {
    return;
  }
  uint8_t pt[GTMT_DATA_PT_MAX];
  pt[0] = (uint8_t)batch_src;
  pt[1] = (uint8_t)(batch_src >> 8);
  gtmt_u32_put(&pt[2], batch_first);
  size_t clen = gtmt_codec_encode(batch, batch_cnt, (uint16_t)batch_first, &pt[GTMT_DATA_HDR],
                                  sizeof(pt) - GTMT_DATA_HDR);
  batch_cnt = 0;
  if (clen == 0) {
    return;
  }
  uint8_t frame[GTMT_DATA_PT_MAX + GTMT_FRAME_OVERHEAD];
  uint32_t ctr = gtmt_make_ctr(boot_count, ++tx_n);
  int flen = gtmt_frame_seal(GTMT_KEY_L3, GTMT_FT_MESH_BATCH, my_addr, ctr, pt,
                             GTMT_DATA_HDR + clen, frame, sizeof(frame));
  if (flen <= 0) {
    return;
  }
  if (mesh_send(data_dst(), GTMT_OP_DATA, frame, (size_t)flen) == SL_STATUS_OK) {
    cnt[3]++;
    rtt_ring[rtt_pos].ctr = ctr;
    rtt_ring[rtt_pos].tick = now_ms();
    rtt_pos = (uint8_t)((rtt_pos + 1) % RTT_SLOTS);
    led_blink();
  }
  lcd_dirty = true;
}

static void client_on_sample(uint16_t src, uint32_t ctr, const gtmt_sample_t *s)
{
  /* Lo chi chua cac mau LIEN TIEP cua cung 1 cam bien */
  if (batch_cnt > 0 && (src != batch_src || ctr != batch_first + batch_cnt)) {
    client_flush();
  }
  if (batch_cnt == 0) {
    batch_src = src;
    batch_first = ctr;
    batch_t0 = ticks;
  }
  batch[batch_cnt++] = *s;
  if (batch_cnt >= batch_n) {
    client_flush();
  }
}

/* Duyet cac cau truc AD trong goi quang ba, tim Manufacturer Data v2 cua GTMT */
static void client_on_adv(const uint8_t *d, uint8_t len)
{
  uint8_t i = 0;
  while (i + 1 < len) {
    uint8_t l = d[i];
    if (l == 0 || i + 1 + l > len) {
      return;
    }
    const uint8_t *ad = &d[i + 1];   /* ad[0] = type */
    if (ad[0] == 0xFF && l >= 4 + GTMT_FRAME_OVERHEAD + GTMT_SAMPLE_WIRE
        && ad[1] == (uint8_t)GTMT_COMPANY_ID && ad[2] == (uint8_t)(GTMT_COMPANY_ID >> 8)
        && ad[3] == GTMT_ADV_VER_SECURE) {
      const uint8_t *frame = &ad[4];
      size_t flen = (size_t)l - 4;
      gtmt_frame_info_t info;
      uint8_t pt[16];
      int r = gtmt_frame_open(GTMT_KEY_L1, frame, flen, &info, pt, sizeof(pt));
      if (r == GTMT_CRYPTO_ERR_AUTH) {
        cnt[1]++;                    /* sai MIC: bi sua hoac sai khoa */
        lcd_dirty = true;
        return;
      }
      if (r != GTMT_SAMPLE_WIRE || info.type != GTMT_FT_ADV_SAMPLE) {
        return;
      }
      /* Cung 1 phep do duoc quang ba lap lai nhieu lan -> bo qua ban sao (khong phai tan cong) */
      if (have_last_adv && info.src == last_adv_src && info.ctr == last_adv_ctr) {
        return;
      }
      if (gtmt_replay_check(&adv_replay, info.src, info.ctr) != GTMT_CRYPTO_OK) {
        cnt[2]++;                    /* bo dem cu hon: goi bi phat lai */
        lcd_dirty = true;
        return;
      }
      have_last_adv = true;
      last_adv_src = info.src;
      last_adv_ctr = info.ctr;
      cnt[0]++;
      gtmt_sample_unpack(pt, &last_sample);
      have_sample = true;
      client_on_sample(info.src, info.ctr, &last_sample);
      lcd_dirty = true;
      return;
    }
    i = (uint8_t)(i + 1 + l);
  }
}

static void client_on_ack(const uint8_t *p, size_t len)
{
  if (len < 4) {
    return;
  }
  uint32_t ctr = gtmt_u32_get(p);
  for (int i = 0; i < RTT_SLOTS; i++) {
    if (rtt_ring[i].tick != 0 && rtt_ring[i].ctr == ctr) {
      uint32_t rtt = now_ms() - rtt_ring[i].tick;
      rtt_ring[i].tick = 0;
      cnt[4]++;
      if (rtt_n == 0 || rtt < cnt[5]) {
        cnt[5] = rtt;
      }
      if (rtt > cnt[7]) {
        cnt[7] = rtt;
      }
      rtt_sum += rtt;
      rtt_n++;
      lcd_dirty = true;
      return;
    }
  }
}

/* ================================================================== */
/* CTRL (tu PC qua Server) */
static void apply_ctrl(const uint8_t *p, size_t len)
{
  if (len < GTMT_CTRL_WIRE) {
    return;
  }
  if (p[0] >= 1 && p[0] <= GTMT_BATCH_MAX && p[0] != batch_n) {
    batch_n = p[0];
    nvm_write_u8(NVM_KEY_BATCH, batch_n);
  }
  if (p[1] != GTMT_CTRL_KEEP && p[1] <= 7 && p[1] != nettx) {
    nettx = p[1];
    nvm_write_u8(NVM_KEY_NETTX, nettx);
    apply_net_settings();
  }
  if (p[2] & GTMT_CTRL_RESET_CNT) {
    reset_counters();
  }
  lcd_dirty = true;
}

/* ================================================================== */
/* SERVER */
static void server_on_data(uint16_t mesh_src, uint8_t nonrelayed, const uint8_t *f, size_t len)
{
  if (len < GTMT_FRAME_OVERHEAD) {
    return;
  }
  /* Header khung L3 la ban ro (chi duoc xac thuc): [hdr][src BE16][ctr BE32] */
  uint16_t src = (uint16_t)((f[1] << 8) | f[2]);
  uint32_t ctr = ((uint32_t)f[3] << 24) | ((uint32_t)f[4] << 16) | ((uint32_t)f[5] << 8) | f[6];

  uint8_t ack[4];
  gtmt_u32_put(ack, ctr);
  if (gtmt_replay_check(&srv_replay, src, ctr) != GTMT_CRYPTO_OK) {
    cnt[1]++;                                          /* ban sao (Mesh phat lai) */
    mesh_send(GTMT_GRP_ACK, GTMT_OP_ACK, ack, sizeof(ack));
    return;
  }
  cnt[0]++;
  uint8_t out[3 + 120];
  if (len > sizeof(out) - 3) {
    return;
  }
  out[0] = (uint8_t)mesh_src;
  out[1] = (uint8_t)(mesh_src >> 8);
  out[2] = nonrelayed ? 1 : 0;
  memcpy(&out[3], f, len);
  uart_link_send(CMD_MESH_DATA, out, (uint8_t)(len + 3));
  if (mesh_send(GTMT_GRP_ACK, GTMT_OP_ACK, ack, sizeof(ack)) == SL_STATUS_OK) {
    cnt[2]++;
  }
  led_blink();
  lcd_dirty = true;
}

static void server_on_uart(uint8_t seq, uint8_t cmd, const uint8_t *pl, uint8_t len)
{
  last_pc_s = ticks;
  if (!pc_online) {
    pc_online = true;
    lcd_dirty = true;
  }
  switch (cmd) {
    case CMD_PING: {
      uint8_t p[INFO_WIRE_SIZE];
      uint64_t uid = 0;
      bd_addr a;
      uint8_t t;
      if (sl_bt_system_get_identity_address(&a, &t) == SL_STATUS_OK) {
        for (int i = 0; i < 6; i++) {
          uid |= (uint64_t)a.addr[i] << (8 * i);
        }
      }
      put_u32(&p[0], (uint32_t)uid);
      put_u32(&p[4], (uint32_t)(uid >> 32) | 0x4D450000u);   /* "ME" -> danh dau la Mesh */
      put_u32(&p[8], boot_count);
      put_u32(&p[12], now_ms());
      p[16] = PROTO_FW_VERSION;
      uart_link_send(CMD_PONG, p, sizeof(p));
      uint8_t info[4] = { role, (uint8_t)my_addr, (uint8_t)(my_addr >> 8), provisioned };
      uart_link_send(CMD_MESH_INFO, info, sizeof(info));
      break;
    }
    case CMD_GET_CFG:
      break;                                           /* Server khong co cau hinh Cau 1 */
    case CMD_MESH_CTRL:
      if (len != GTMT_CTRL_WIRE) {
        uart_link_nack(seq, ERR_BAD_LEN);
        break;
      }
      uart_link_ack(seq);
      apply_ctrl(pl, len);
      /* Tin CTRL gui vao nhom khong co ACK -> phat 3 lan (ngay + 2 giay tiep theo) */
      memcpy(ctrl_buf, pl, GTMT_CTRL_WIRE);
      ctrl_repeat = 3;
      break;
    default:
      uart_link_nack(seq, ERR_UNKNOWN_CMD);
      break;
  }
}

/* ================================================================== */
/* Nhan tin nhan Mesh (da ghep du) */
static void on_mesh_msg(uint16_t dst, uint16_t src, uint8_t nonrelayed, uint8_t op,
                        const uint8_t *p, size_t len)
{
  if (src == my_addr) {
    return;
  }
  if (dst == GTMT_GRP_CTRL && op == GTMT_OP_CTRL && role != GTMT_ROLE_SERVER) {
    if (role == GTMT_ROLE_CLIENT_DIRECT) {
      server_addr = src;                     /* CTRL do Server phat */
    }
    apply_ctrl(p, len);
    return;
  }
  switch (role) {
    case GTMT_ROLE_CLIENT_DIRECT:
    case GTMT_ROLE_CLIENT_RELAY:
      if (dst == GTMT_GRP_ACK && op == GTMT_OP_ACK) {
        if (role == GTMT_ROLE_CLIENT_DIRECT && server_addr != src) {
          server_addr = src;                 /* tu nay gui unicast toi Server */
          lcd_dirty = true;
        }
        client_on_ack(p, len);
      }
      break;
    case GTMT_ROLE_RELAY:
      if (dst == GTMT_GRP_TO_RELAY && (op == GTMT_OP_DATA || op == GTMT_OP_STATS)) {
        cnt[0]++;
        if (mesh_send(GTMT_GRP_TO_SERVER, op, p, len) == SL_STATUS_OK) {
          cnt[1]++;
          led_blink();
        } else {
          cnt[2]++;
        }
        lcd_dirty = true;
      }
      break;
    case GTMT_ROLE_SERVER:
      if ((dst == GTMT_GRP_TO_SERVER || dst == my_addr) && op == GTMT_OP_DATA) {
        server_on_data(src, nonrelayed, p, len);
      } else if ((dst == GTMT_GRP_TO_SERVER || dst == my_addr) && op == GTMT_OP_STATS
                 && len == GTMT_STATS_WIRE) {
        cnt[3]++;
        uart_link_send(CMD_MESH_STATS, p, (uint8_t)len);
        lcd_dirty = true;
      }
      break;
    default:
      break;
  }
}

/* ================================================================== */
static void tick_cb(sl_sleeptimer_timer_handle_t *h, void *d)
{
  (void)h; (void)d;
  flag_tick = true;
}

static void enter_menu(void)
{
  in_menu = true;
  menu_sel = (role > GTMT_ROLE_NONE && role < GTMT_ROLE_COUNT) ? role : GTMT_ROLE_CLIENT_DIRECT;
  lcd_dirty = true;
}

static void set_role(uint8_t r)
{
  role = r;
  nvm_write_u8(NVM_KEY_ROLE, role);
  in_menu = false;
  server_addr = 0;
  batch_cnt = 0;
  reset_counters();
  /* UART (Server <-> PC) chi can o vai tro Server nhung khoi tao san cho moi vai tro */
}

static void handle_button(uint8_t button, uint8_t duration)
{
  if (in_menu) {
    if (duration > APP_BUTTON_PRESS_DURATION_MEDIUM) {
      return;
    }
    if (button == BTN_PB0) {
      menu_sel = (uint8_t)(menu_sel % (GTMT_ROLE_COUNT - 1) + 1);
      lcd_dirty = true;
    } else {
      set_role(menu_sel);
    }
    return;
  }
  if (button == BTN_PB1 && duration >= APP_BUTTON_PRESS_DURATION_MEDIUM) {
    enter_menu();
  } else if (button == BTN_PB0 && is_client()) {
    client_flush();                              /* PB0: gui ngay lo dang gom */
  }
}

/* Goi tu ngat cua app_button_press -> chi ghi lai, xu ly trong vong lap */
void app_button_press_cb(uint8_t button, uint8_t duration)
{
  pending_button = (uint8_t)(button | (duration << 4));
}

/* ================================================================== */
void app_init(void)
{
  nvm_read_u8(NVM_KEY_ROLE, &role);
  if (role >= GTMT_ROLE_COUNT) {
    role = GTMT_ROLE_NONE;
  }
  nvm_read_u8(NVM_KEY_BATCH, &batch_n);
  if (batch_n < 1 || batch_n > GTMT_BATCH_MAX) {
    batch_n = 4;
  }
  nvm_read_u8(NVM_KEY_NETTX, &nettx);
  if (nettx > 7) {
    nettx = 2;
  }
  uint32_t b = 0;
  nvm3_readData(nvm3_defaultHandle, NVM_KEY_BOOT, &b, sizeof(b));
  boot_count = (b + 1) & 0xFFF;                  /* 12 bit (ctr = boot << 20 | n) */
  nvm3_writeData(nvm3_defaultHandle, NVM_KEY_BOOT, &boot_count, sizeof(boot_count));

  gtmt_replay_init(&adv_replay);
  gtmt_replay_init(&srv_replay);
  uart_link_init(server_on_uart);

  if (role == GTMT_ROLE_NONE || sl_simple_button_get_state(&sl_button_btn1) == SL_SIMPLE_BUTTON_PRESSED) {
    enter_menu();
  }
  app_button_press_enable();
  sl_sleeptimer_start_periodic_timer_ms(&tick_timer, 1000, tick_cb, NULL, 0, 0);
}

void app_process_action(void)
{
  if (role == GTMT_ROLE_SERVER) {
    uart_link_poll();
  }

  if (pending_button != 0xFF) {
    uint8_t b = pending_button;
    pending_button = 0xFF;
    handle_button(b & 0x0F, b >> 4);
  }

  if (flag_tick) {
    flag_tick = false;
    ticks++;
    if (is_client() && batch_cnt > 0 && ticks - batch_t0 >= BATCH_MAX_AGE_S) {
      client_flush();
    }
    if (role == GTMT_ROLE_SERVER && ctrl_repeat > 0) {
      mesh_send(GTMT_GRP_CTRL, GTMT_OP_CTRL, ctrl_buf, GTMT_CTRL_WIRE);
      ctrl_repeat--;
    }
    if (role == GTMT_ROLE_SERVER && pc_online && ticks - last_pc_s > 6) {
      pc_online = false;
      lcd_dirty = true;
    }
    if (!in_menu && provisioned && ticks % STATS_PERIOD_S == 0) {
      send_stats();
    }
    if (ticks % 2 == 0) {
      lcd_dirty = true;                          /* cap nhat dinh ky (2 s) */
    }
  }

  if (lcd_dirty) {
    lcd_render();
  }
}

/* ================================================================== */
void sl_bt_on_event(sl_bt_msg_t *evt)
{
  switch (SL_BT_MSG_ID(evt->header)) {
    case sl_bt_evt_system_boot_id:
      /* Giu PB0 luc khoi dong: xoa du lieu provisioning (giu vai tro) */
      if (sl_simple_button_get_state(&sl_button_btn0) == SL_SIMPLE_BUTTON_PRESSED) {
        LCD(2, "Factory reset Mesh...");
        sl_btmesh_initiate_node_reset();
        break;
      }
      sl_btmesh_node_init();
      break;

    case sl_bt_evt_scanner_legacy_advertisement_report_id:
      if (is_client() && !in_menu) {
        client_on_adv(evt->data.evt_scanner_legacy_advertisement_report.data.data,
                      evt->data.evt_scanner_legacy_advertisement_report.data.len);
      }
      break;

    default:
      break;
  }
}

void sl_btmesh_on_event(sl_btmesh_msg_t *evt)
{
  switch (SL_BT_MSG_ID(evt->header)) {
    case sl_btmesh_evt_node_initialized_id:
      if (sl_btmesh_vendor_model_init(ELEM, GTMT_VENDOR_ID, GTMT_MODEL_ID, 1,
                                      sizeof(opcodes), opcodes) == SL_STATUS_OK) {
        model_ready = true;
      }
      if (evt->data.evt_node_initialized.provisioned) {
        provisioned = true;
        sl_btmesh_node_get_element_address(ELEM, &my_addr);
        apply_net_settings();
      }
      lcd_dirty = true;
      break;

    case sl_btmesh_evt_node_provisioning_started_id:
      LCD(2, "Dang provision...");
      break;

    case sl_btmesh_evt_node_provisioned_id:
      provisioned = true;
      my_addr = evt->data.evt_node_provisioned.address;
      apply_net_settings();
      lcd_dirty = true;
      break;

    case sl_btmesh_evt_node_provisioning_failed_id:
      LCD(2, "Provision LOI %04X", evt->data.evt_node_provisioning_failed.result);
      break;

    case sl_btmesh_evt_node_reset_id:
      sl_btmesh_initiate_node_reset();
      break;

    case sl_btmesh_evt_vendor_model_receive_id: {
      sl_btmesh_evt_vendor_model_receive_t *r = &evt->data.evt_vendor_model_receive;
      if (r->vendor_id != GTMT_VENDOR_ID || r->model_id != GTMT_MODEL_ID) {
        break;
      }
      /* Tin nhan dai co the den thanh nhieu manh: ghep cho den khi final = 1 */
      if (rx_len > 0 && (r->source_address != rx_src || r->opcode != rx_op)) {
        rx_len = 0;
      }
      if (rx_len + r->payload.len > sizeof(rx_buf)) {
        rx_len = 0;
        break;
      }
      memcpy(&rx_buf[rx_len], r->payload.data, r->payload.len);
      rx_len += r->payload.len;
      rx_src = r->source_address;
      rx_op = r->opcode;
      if (r->final) {
        on_mesh_msg(r->destination_address, r->source_address, r->nonrelayed, r->opcode,
                    rx_buf, rx_len);
        rx_len = 0;
      }
      break;
    }

    default:
      break;
  }
}
