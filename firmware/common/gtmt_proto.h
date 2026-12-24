/*
 * gtmt_proto.h - Giao thuc UART dung chung cho firmware EFR32 va app PC.
 *
 * FILE NAY GIONG HET NHAU o firmware/ va pc_app/. Sua 1 ben thi copy sang ben kia.
 *
 * Khung ban tin:
 *   | 0xAA | LEN | SEQ | CMD | PAYLOAD (0..120 byte) | CRC16_L | CRC16_H |
 *   LEN   = so byte cua SEQ + CMD + PAYLOAD  (2..122)
 *   CRC16 = CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF) tinh tren LEN..PAYLOAD
 *   Moi so nhieu byte deu la little-endian.
 */
#ifndef GTMT_PROTO_H
#define GTMT_PROTO_H

#include <stdint.h>
#include <stddef.h>

#define PROTO_SOF            0xAA
#ifndef PROTO_MAX_PAYLOAD
#define PROTO_MAX_PAYLOAD    120   /* Cau 3: khung Mesh dai toi ~90 byte */
#endif
#define PROTO_MAX_FRAME      (4 + PROTO_MAX_PAYLOAD + 2)
#define PROTO_FW_VERSION     1

/* ---- Ma lenh ---- */
enum {
  CMD_PING        = 0x01, /* PC->MCU heartbeat                         */
  CMD_GET_CFG     = 0x02, /* PC->MCU xin cau hinh hien tai             */
  CMD_SET_CFG     = 0x03, /* PC->MCU ghi cau hinh moi (payload = cfg)  */
  CMD_MEASURE_NOW = 0x04, /* PC->MCU do ngay lap tuc                   */

  CMD_DATA        = 0x10, /* MCU->PC du lieu do                        */
  CMD_BOOT        = 0x11, /* MCU->PC bao vua khoi dong                 */
  CMD_RAW         = 0x12, /* MCU->PC so goc truoc khi loc, gui ngay truoc DATA */

  CMD_PONG        = 0x81, /* MCU->PC tra loi PING                      */
  CMD_CFG         = 0x82, /* MCU->PC gui cau hinh                      */

  CMD_ACK         = 0x7E, /* payload: [seq duoc xac nhan, ERR_OK]      */
  CMD_NACK        = 0x7F  /* payload: [seq bi tu choi, ma loi]         */
};

/* ---- Ma loi trong NACK ---- */
enum {
  ERR_OK          = 0,
  ERR_CRC         = 1,
  ERR_UNKNOWN_CMD = 2,
  ERR_BAD_LEN     = 3,
  ERR_BAD_PARAM   = 4,
  ERR_NVM         = 5
};

/* ---- Trang thai tung cam bien (gui kem du lieu) ---- */
enum {
  SENS_OK          = 0,
  SENS_DISABLED    = 1,
  SENS_NO_RESPONSE = 2, /* I2C NACK / DHT khong tra loi              */
  SENS_TIMEOUT     = 3, /* DHT mat xung giua chung                   */
  SENS_CRC         = 4, /* sai CRC-8 (Si7021) / checksum (DHT22)      */
  SENS_RANGE       = 5, /* gia tri ngoai dai do                      */
  SENS_BUSY        = 6, /* dang do (noi bo, khong gui di)            */
  SENS_MISMATCH    = 7  /* doc duoc nhung lech han cam bien kia -> loai (crosscheck.c) */
};

#define SENSOR_MASK_SI7021  0x01
#define SENSOR_MASK_DHT22   0x02

#define FILTER_NONE    0
#define FILTER_AVG     1
#define FILTER_MEDIAN  2
#define FILTER_MAX_N   8

/* ---- Gioi han cau hinh ---- */
#define CFG_PERIOD_MIN_S     2      /* DHT22 khong doc nhanh hon 2s */
#define CFG_PERIOD_MAX_S     3600
#define CFG_ADV_MIN_MS       100
#define CFG_ADV_MAX_MS       10000

typedef struct {
  uint16_t period_s;        /* chu ky do (giay)                         */
  uint16_t adv_interval_ms; /* chu ky quang ba BLE (ms)                 */
  uint8_t  filter_mode;     /* FILTER_NONE / AVG / MEDIAN               */
  uint8_t  filter_n;        /* so mau cua bo loc (1..8)                 */
  uint8_t  sensor_mask;     /* bit0 = Si7021, bit1 = DHT22              */
  uint8_t  temp_unit;       /* 0 = do C, 1 = do F (chi anh huong LCD)   */
} gtmt_cfg_t;
#define CFG_WIRE_SIZE 8

typedef struct {
  uint32_t boot_count;  /* so lan khoi dong (luu NVM3) -> chong trung khi MCU reset */
  uint32_t meas_seq;    /* so thu tu phep do trong lan khoi dong nay              */
  uint32_t uptime_ms;
  uint8_t  si_status;
  int16_t  si_t;        /* nhiet do x100 (do C) */
  uint16_t si_rh;       /* do am   x100 (%)     */
  uint8_t  dht_status;
  int16_t  dht_t;
  uint16_t dht_rh;
} gtmt_data_t;
#define DATA_WIRE_SIZE 22

/* So goc cua lan do, chua kiem tra cheo, chua loc -> PC dat canh so sau loc de so sanh */
typedef struct {
  uint32_t meas_seq;    /* trung voi khung DATA cua cung lan do */
  int16_t  si_t;
  uint16_t si_rh;
  int16_t  dht_t;
  uint16_t dht_rh;
  uint8_t  use;         /* con duoc dung: 0 = khong co, 1 = HTU21, 2 = DHT22 */
  int16_t  use_t;       /* nhiet do chot lai, x100 ; 0x7FFF = chua co        */
  int16_t  offset;      /* do lech quen thuoc HTU21 - DHT22, x100            */
} gtmt_raw_t;
#define RAW_WIRE_SIZE 17

/* PONG / BOOT payload: uid(8) + boot_count(4) + uptime_ms(4) + fw(1) */
#define INFO_WIRE_SIZE 17

/* ================= Ham tien ich (inline de dung chung) ================= */

static inline void put_u16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline void put_u32(uint8_t *p, uint32_t v) { put_u16(p, (uint16_t)v); put_u16(p + 2, (uint16_t)(v >> 16)); }
static inline uint16_t get_u16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static inline uint32_t get_u32(const uint8_t *p) { return (uint32_t)get_u16(p) | ((uint32_t)get_u16(p + 2) << 16); }

static inline uint16_t crc16_ccitt(const uint8_t *data, size_t len)
{
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < len; i++) {
    crc ^= (uint16_t)data[i] << 8;
    for (int b = 0; b < 8; b++) {
      crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    }
  }
  return crc;
}

static inline void cfg_encode(const gtmt_cfg_t *c, uint8_t *p)
{
  put_u16(p, c->period_s);
  put_u16(p + 2, c->adv_interval_ms);
  p[4] = c->filter_mode;
  p[5] = c->filter_n;
  p[6] = c->sensor_mask;
  p[7] = c->temp_unit;
}

static inline void cfg_decode(const uint8_t *p, gtmt_cfg_t *c)
{
  c->period_s        = get_u16(p);
  c->adv_interval_ms = get_u16(p + 2);
  c->filter_mode     = p[4];
  c->filter_n        = p[5];
  c->sensor_mask     = p[6];
  c->temp_unit       = p[7];
}

/* Tra ve 1 neu cau hinh hop le */
static inline int cfg_is_valid(const gtmt_cfg_t *c)
{
  return c->period_s >= CFG_PERIOD_MIN_S && c->period_s <= CFG_PERIOD_MAX_S
         && c->adv_interval_ms >= CFG_ADV_MIN_MS && c->adv_interval_ms <= CFG_ADV_MAX_MS
         && c->filter_mode <= FILTER_MEDIAN
         && c->filter_n >= 1 && c->filter_n <= FILTER_MAX_N
         && (c->sensor_mask & ~(SENSOR_MASK_SI7021 | SENSOR_MASK_DHT22)) == 0
         && c->temp_unit <= 1;
}

static inline void data_encode(const gtmt_data_t *d, uint8_t *p)
{
  put_u32(p, d->boot_count);
  put_u32(p + 4, d->meas_seq);
  put_u32(p + 8, d->uptime_ms);
  p[12] = d->si_status;
  put_u16(p + 13, (uint16_t)d->si_t);
  put_u16(p + 15, d->si_rh);
  p[17] = d->dht_status;
  put_u16(p + 18, (uint16_t)d->dht_t);
  put_u16(p + 20, d->dht_rh);
}

static inline void data_decode(const uint8_t *p, gtmt_data_t *d)
{
  d->boot_count = get_u32(p);
  d->meas_seq   = get_u32(p + 4);
  d->uptime_ms  = get_u32(p + 8);
  d->si_status  = p[12];
  d->si_t       = (int16_t)get_u16(p + 13);
  d->si_rh      = get_u16(p + 15);
  d->dht_status = p[17];
  d->dht_t      = (int16_t)get_u16(p + 18);
  d->dht_rh     = get_u16(p + 20);
}

static inline void raw_encode(const gtmt_raw_t *r, uint8_t *p)
{
  put_u32(p, r->meas_seq);
  put_u16(p + 4, (uint16_t)r->si_t);
  put_u16(p + 6, r->si_rh);
  put_u16(p + 8, (uint16_t)r->dht_t);
  put_u16(p + 10, r->dht_rh);
  p[12] = r->use;
  put_u16(p + 13, (uint16_t)r->use_t);
  put_u16(p + 15, (uint16_t)r->offset);
}

static inline void raw_decode(const uint8_t *p, gtmt_raw_t *r)
{
  r->meas_seq = get_u32(p);
  r->si_t     = (int16_t)get_u16(p + 4);
  r->si_rh    = get_u16(p + 6);
  r->dht_t    = (int16_t)get_u16(p + 8);
  r->dht_rh   = get_u16(p + 10);
  r->use      = p[12];
  r->use_t    = (int16_t)get_u16(p + 13);
  r->offset   = (int16_t)get_u16(p + 15);
}

/* Dong goi 1 khung. Tra ve so byte da ghi vao out (>= PROTO_MAX_FRAME), 0 neu loi. */
static inline size_t proto_build(uint8_t *out, uint8_t seq, uint8_t cmd,
                                 const uint8_t *payload, uint8_t len)
{
  if (len > PROTO_MAX_PAYLOAD) {
    return 0;
  }
  out[0] = PROTO_SOF;
  out[1] = (uint8_t)(len + 2);
  out[2] = seq;
  out[3] = cmd;
  for (uint8_t i = 0; i < len; i++) {
    out[4 + i] = payload[i];
  }
  uint16_t crc = crc16_ccitt(&out[1], (size_t)len + 3);
  put_u16(&out[4 + len], crc);
  return (size_t)len + 6;
}

/* ---- Bo tach khung (may trang thai, nap tung byte) ---- */
typedef enum { PS_SOF, PS_LEN, PS_BODY, PS_CRC_L, PS_CRC_H } proto_pstate_t;

typedef struct {
  proto_pstate_t state;
  uint8_t  buf[PROTO_MAX_FRAME]; /* buf[0]=LEN, buf[1]=SEQ, buf[2]=CMD, buf[3..]=payload */
  uint8_t  idx;
  uint16_t crc_rx;
  /* ket qua khi co khung hop le */
  uint8_t  seq;
  uint8_t  cmd;
  uint8_t  len;                  /* do dai payload */
  const uint8_t *payload;
} proto_parser_t;

static inline void proto_parser_reset(proto_parser_t *p) { p->state = PS_SOF; p->idx = 0; }

/* Tra ve: 1 = co khung hop le, 0 = chua xong, -1 = sai CRC, -2 = LEN khong hop le */
static inline int proto_parser_feed(proto_parser_t *p, uint8_t b)
{
  switch (p->state) {
    case PS_SOF:
      if (b == PROTO_SOF) {
        p->state = PS_LEN;
      }
      return 0;
    case PS_LEN:
      if (b < 2 || b > PROTO_MAX_PAYLOAD + 2) {
        p->state = (b == PROTO_SOF) ? PS_LEN : PS_SOF; /* thu dong bo lai */
        return -2;
      }
      p->buf[0] = b;
      p->idx = 1;
      p->state = PS_BODY;
      return 0;
    case PS_BODY:
      p->buf[p->idx++] = b;
      if (p->idx == (uint8_t)(p->buf[0] + 1)) {
        p->state = PS_CRC_L;
      }
      return 0;
    case PS_CRC_L:
      p->crc_rx = b;
      p->state = PS_CRC_H;
      return 0;
    case PS_CRC_H:
      p->crc_rx |= (uint16_t)b << 8;
      p->state = PS_SOF;
      if (crc16_ccitt(p->buf, p->idx) != p->crc_rx) {
        return -1;
      }
      p->seq = p->buf[1];
      p->cmd = p->buf[2];
      p->len = (uint8_t)(p->buf[0] - 2);
      p->payload = &p->buf[3];
      return 1;
  }
  p->state = PS_SOF;
  return 0;
}

#endif /* GTMT_PROTO_H */
