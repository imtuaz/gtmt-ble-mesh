/*
 * gtmt_codec.c - Nen du lieu cam bien (xem dinh dang trong gtmt_codec.h).
 */
#include "gtmt_codec.h"

#include <string.h>

#define T_BITS      11
#define H_BITS      10
#define D_BITS      4
#define D_ESCAPE    15          /* ma thoat: theo sau la gia tri day du */
#define D_MAX       7           /* |delta| <= 7 (0.7 don vi) moi ma hoa bang 4 bit */
#define T_OFFSET    400         /* q = T(0.1 do) + 400  ->  -40.0 do = 0 */
#define T_QMAX      ((1 << T_BITS) - 1)
#define H_QMAX      1000

/* ------------------------- doc / ghi luong bit ------------------------- */
typedef struct {
  uint8_t *buf;
  size_t   cap;     /* byte */
  size_t   pos;     /* bit */
  int      err;
} bitw_t;

typedef struct {
  const uint8_t *buf;
  size_t         len; /* byte */
  size_t         pos; /* bit */
  int            err;
} bitr_t;

static void put_bits(bitw_t *w, uint32_t v, unsigned n)
{
  while (n--) {
    size_t byte = w->pos >> 3;
    if (byte >= w->cap) {
      w->err = 1;
      return;
    }
    if ((w->pos & 7) == 0) {
      w->buf[byte] = 0;
    }
    if ((v >> n) & 1u) {
      w->buf[byte] |= (uint8_t)(0x80u >> (w->pos & 7));
    }
    w->pos++;
  }
}

static uint32_t get_bits(bitr_t *r, unsigned n)
{
  uint32_t v = 0;
  while (n--) {
    size_t byte = r->pos >> 3;
    if (byte >= r->len) {
      r->err = 1;
      return 0;
    }
    v = (v << 1) | ((r->buf[byte] >> (7 - (r->pos & 7))) & 1u);
    r->pos++;
  }
  return v;
}

/* ------------------------- luong tu hoa ------------------------- */
static int32_t div10_round(int32_t x)
{
  return x >= 0 ? (x + 5) / 10 : (x - 5) / 10;
}

static uint32_t q_temp(int16_t t100)
{
  int32_t q = div10_round(t100) + T_OFFSET;
  if (q < 0) q = 0;
  if (q > T_QMAX) q = T_QMAX;
  return (uint32_t)q;
}

static uint32_t q_hum(uint16_t h100)
{
  int32_t q = div10_round((int32_t)h100);
  if (q > H_QMAX) q = H_QMAX;
  return (uint32_t)q;
}

static int16_t dq_temp(uint32_t q) { return (int16_t)(((int32_t)q - T_OFFSET) * 10); }
static uint16_t dq_hum(uint32_t q) { return (uint16_t)(q * 10u); }

void gtmt_codec_quantize(gtmt_sample_t *s)
{
  if (s->status & GTMT_ST_S1_OK) {
    s->t1 = dq_temp(q_temp(s->t1));
    s->h1 = dq_hum(q_hum(s->h1));
  } else {
    s->t1 = 0;
    s->h1 = 0;
  }
  if (s->status & GTMT_ST_S2_OK) {
    s->t2 = dq_temp(q_temp(s->t2));
    s->h2 = dq_hum(q_hum(s->h2));
  } else {
    s->t2 = 0;
    s->h2 = 0;
  }
  s->status &= (GTMT_ST_S1_OK | GTMT_ST_S2_OK);
}

/* zigzag: 0,-1,1,-2,2,... -> 0,1,2,3,4,... */
static uint32_t zz(int32_t d) { return d >= 0 ? (uint32_t)(d * 2) : (uint32_t)(-d * 2 - 1); }
static int32_t unzz(uint32_t z) { return (z & 1u) ? -(int32_t)((z + 1) / 2) : (int32_t)(z / 2); }

/* Ghi 1 gia tri: delta neu co mau truoc va |delta| nho, nguoc lai ghi day du */
static void put_value(bitw_t *w, uint32_t q, const uint32_t *prev, unsigned bits)
{
  if (prev != NULL) {
    int32_t d = (int32_t)q - (int32_t)*prev;
    if (d >= -D_MAX && d <= D_MAX) {
      put_bits(w, zz(d), D_BITS);
      return;
    }
    put_bits(w, D_ESCAPE, D_BITS);
  }
  put_bits(w, q, bits);
}

static uint32_t get_value(bitr_t *r, const uint32_t *prev, unsigned bits)
{
  if (prev != NULL) {
    uint32_t z = get_bits(r, D_BITS);
    if (z != D_ESCAPE) {
      return (uint32_t)((int32_t)*prev + unzz(z));
    }
  }
  return get_bits(r, bits);
}

/* ------------------------- nen ------------------------- */
size_t gtmt_codec_encode(const gtmt_sample_t *s, uint8_t n, uint16_t first_seq,
                         uint8_t *out, size_t cap)
{
  if (s == NULL || out == NULL || n < 1 || n > GTMT_CODEC_MAX_SAMPLES) {
    return 0;
  }
  bitw_t w = { out, cap, 0, 0 };
  put_bits(&w, GTMT_CODEC_VERSION, 2);
  put_bits(&w, (uint32_t)(n - 1), 3);
  put_bits(&w, 0, 3);
  put_bits(&w, first_seq, 16);

  uint32_t pt[2] = { 0, 0 }, ph[2] = { 0, 0 };  /* gia tri luong tu hoa cua mau truoc */
  uint8_t  pst = 0;

  for (uint8_t i = 0; i < n; i++) {
    uint8_t st = s[i].status & (GTMT_ST_S1_OK | GTMT_ST_S2_OK);
    put_bits(&w, st, 2);
    for (int k = 0; k < 2; k++) {
      uint8_t ok = (uint8_t)(1u << k);
      if (!(st & ok)) {
        continue;
      }
      uint32_t qt = q_temp(k == 0 ? s[i].t1 : s[i].t2);
      uint32_t qh = q_hum(k == 0 ? s[i].h1 : s[i].h2);
      int delta = (i > 0) && (pst & ok);
      put_value(&w, qt, delta ? &pt[k] : NULL, T_BITS);
      put_value(&w, qh, delta ? &ph[k] : NULL, H_BITS);
      pt[k] = qt;
      ph[k] = qh;
    }
    pst = st;
  }
  if (w.err) {
    return 0;
  }
  return (w.pos + 7) / 8;
}

/* ------------------------- giai nen ------------------------- */
int gtmt_codec_decode(const uint8_t *in, size_t len, gtmt_sample_t *s, uint8_t max,
                      uint16_t *first_seq)
{
  if (in == NULL || s == NULL) {
    return -2;
  }
  bitr_t r = { in, len, 0, 0 };
  uint32_t ver = get_bits(&r, 2);
  uint32_t n = get_bits(&r, 3) + 1;
  (void)get_bits(&r, 3);
  uint32_t seq = get_bits(&r, 16);
  if (r.err) {
    return -2;
  }
  if (ver != GTMT_CODEC_VERSION) {
    return -1;
  }
  if (n > max) {
    return -3;
  }

  uint32_t pt[2] = { 0, 0 }, ph[2] = { 0, 0 };
  uint8_t  pst = 0;
  for (uint32_t i = 0; i < n; i++) {
    gtmt_sample_t *o = &s[i];
    memset(o, 0, sizeof(*o));
    uint8_t st = (uint8_t)get_bits(&r, 2);
    o->status = st;
    for (int k = 0; k < 2; k++) {
      uint8_t ok = (uint8_t)(1u << k);
      if (!(st & ok)) {
        continue;
      }
      int delta = (i > 0) && (pst & ok);
      uint32_t qt = get_value(&r, delta ? &pt[k] : NULL, T_BITS);
      uint32_t qh = get_value(&r, delta ? &ph[k] : NULL, H_BITS);
      if (qt > T_QMAX || qh > H_QMAX) {   /* delta lam tran -> du lieu hong */
        return -4;
      }
      if (k == 0) {
        o->t1 = dq_temp(qt);
        o->h1 = dq_hum(qh);
      } else {
        o->t2 = dq_temp(qt);
        o->h2 = dq_hum(qh);
      }
      pt[k] = qt;
      ph[k] = qh;
    }
    pst = st;
    if (r.err) {
      return -2;
    }
  }
  if (first_seq != NULL) {
    *first_seq = (uint16_t)seq;
  }
  return (int)n;
}
