/*
 * crosscheck.c - Hai cam bien kiem tra lan nhau.
 *
 * Bo loc trung binh / trung vi chi cuu duoc vai mau sai le. Cam bien gui so sai lien tuc
 * (vd DHT22 tra ve toan so 0 ma van dung checksum) thi phai nho con kia moi biet.
 */
#include "crosscheck.h"
#include "gtmt_proto.h"

#include <string.h>

static int32_t iabs(int32_t v) { return v < 0 ? -v : v; }

/* Con nay co vua nhay khoi so tot gan nhat cua no khong? Tra ve do nhay, 0 = binh thuong.
 * Cho phep 2 do moi phut: chu ky do dai thi nhiet do that cung co the doi nhieu. */
static int32_t jump_of(const xc_sensor_t *s, int16_t t, uint32_t now_ms)
{
  if (!s->have) {
    return 0;
  }
  int32_t jump  = iabs((int32_t)t - s->last);
  int32_t limit = XC_MAX_JUMP * (int32_t)(1 + (now_ms - s->last_ms) / 60000u);
  return jump > limit ? jump : 0;
}

static void remember(xc_sensor_t *s, int16_t t, uint32_t now_ms)
{
  s->last = t;
  s->last_ms = now_ms;
  s->have = 1;
}

void xcheck_reset(xcheck_t *x)
{
  memset(x, 0, sizeof(*x));
}

uint8_t xcheck_run(xcheck_t *x, uint32_t now_ms,
                   uint8_t *si_st, int16_t si_t, uint8_t *dht_st, int16_t dht_t)
{
  int si_ok  = (*si_st == SENS_OK);
  int dht_ok = (*dht_st == SENS_OK);

  if (si_ok && dht_ok) {
    if (iabs((int32_t)si_t - dht_t) <= XC_MAX_DIFF) {
      x->bad = XC_NONE;                      /* hai con khop nhau -> tin ca hai */
    } else {
      if (x->bad == XC_NONE) {               /* vua moi lech: tim con vua nhay so */
        int32_t js = jump_of(&x->si, si_t, now_ms);
        int32_t jd = jump_of(&x->dht, dht_t, now_ms);
        x->bad = (jd > js) ? XC_DHT22 : (js > jd) ? XC_HTU21 : XC_NONE;
      }
      if (x->bad == XC_NONE) {               /* khong con nao nhay -> khong doan bua */
        x->n_unsure++;
        x->use = XC_NONE;
        return x->use;
      }
    }
  } else if (si_ok != dht_ok && x->bad == (si_ok ? XC_HTU21 : XC_DHT22)) {
    /* Con con song lai chinh la con dang bi loai: chi tin khi so cua no da ve gan so tot cu */
    int32_t d = si_ok ? iabs((int32_t)si_t - x->si.last) : iabs((int32_t)dht_t - x->dht.last);
    if (d <= XC_MAX_DIFF) {
      x->bad = XC_NONE;
    }
  }

  if (si_ok && x->bad == XC_HTU21) {
    *si_st = SENS_MISMATCH;
    si_ok = 0;
    x->n_si++;
  }
  if (dht_ok && x->bad == XC_DHT22) {
    *dht_st = SENS_MISMATCH;
    dht_ok = 0;
    x->n_dht++;
  }

  if (si_ok) {
    remember(&x->si, si_t, now_ms);
  }
  if (dht_ok) {
    remember(&x->dht, dht_t, now_ms);
  }
  if (si_ok && dht_ok) {                     /* hoc do lech quen thuoc, moi lan nhich 1/8 */
    int32_t d16 = ((int32_t)si_t - dht_t) * 16;
    x->off16 = x->have_off ? x->off16 + (d16 - x->off16) / 8 : d16;
    x->have_off = 1;
  }

  x->use = si_ok ? XC_HTU21 : dht_ok ? XC_DHT22 : XC_NONE;
  return x->use;
}

int16_t xcheck_offset(const xcheck_t *x)
{
  return (int16_t)((x->off16 >= 0 ? x->off16 + 8 : x->off16 - 8) / 16);
}

int16_t xcheck_temp(const xcheck_t *x, int16_t si_t, int16_t dht_t)
{
  switch (x->use) {
    case XC_HTU21: return si_t;
    case XC_DHT22: return (int16_t)(dht_t + xcheck_offset(x));  /* bu lech -> so khong bi giat */
    default:       return XC_NO_TEMP;
  }
}
