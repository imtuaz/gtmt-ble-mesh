/*
 * crosscheck.h - Hai cam bien kiem tra lan nhau, hong mot con thi dung con con lai.
 *
 * HTU21 va DHT22 dat canh nhau nen nhiet do phai gan bang nhau. Lech qua 5 do la co mot con
 * doc sai: con nao vua nhay khoi so tot gan nhat cua chinh no thi loai con do.
 * Chi so nhiet do. Do am hai con von lech nhau hon 20 % nen khong dung de so duoc.
 *
 * File nay khong goi ham nao cua hang -> chay giong nhau tren board, ESP32 va may tinh.
 */
#ifndef CROSSCHECK_H
#define CROSSCHECK_H

#include <stdint.h>

#define XC_MAX_DIFF   500      /* x100 do C: hai con lech qua 5,00 do -> co con sai      */
#define XC_MAX_JUMP   200      /* x100 do C: moi phut mot con khong the nhay qua 2,00 do */
#define XC_NO_TEMP    0x7FFF   /* chua co nhiet do nao tin duoc                          */

enum {
  XC_NONE  = 0,   /* ca hai deu loi, hoac lech nhau ma chua biet con nao sai */
  XC_HTU21 = 1,   /* binh thuong dung HTU21 vi sai so nho hon                */
  XC_DHT22 = 2    /* HTU21 hong -> dung DHT22                                */
};

typedef struct {
  int16_t  last;      /* so tot gan nhat, x100 do C */
  uint32_t last_ms;   /* do luc nao                 */
  uint8_t  have;      /* da co so tot nao chua      */
} xc_sensor_t;

typedef struct {
  xc_sensor_t si, dht;
  uint8_t     use;        /* con dang duoc dung: XC_NONE / XC_HTU21 / XC_DHT22       */
  uint8_t     bad;        /* con dang bi loai, chi tin lai khi hai con khop nhau     */
  uint8_t     have_off;
  int32_t     off16;      /* do lech quen thuoc HTU21 - DHT22, x100 x16 de giu so le */
  uint32_t    n_si, n_dht, n_unsure;   /* dem so lan loai tung con / chua ket luan   */
} xcheck_t;

void    xcheck_reset(xcheck_t *x);

/* Goi moi lan do, TRUOC bo loc. Con bi loai thi trang thai cua no doi thanh SENS_MISMATCH.
 * Tra ve con duoc dung. */
uint8_t xcheck_run(xcheck_t *x, uint32_t now_ms,
                   uint8_t *si_st, int16_t si_t, uint8_t *dht_st, int16_t dht_t);

/* Nhiet do chot lai, lay tu so da loc cua con duoc dung. XC_NO_TEMP neu khong co con nao */
int16_t xcheck_temp(const xcheck_t *x, int16_t si_t, int16_t dht_t);

/* Do lech quen thuoc HTU21 - DHT22, x100 do C */
int16_t xcheck_offset(const xcheck_t *x);

#endif
