/*
 * filter.c - Bo loc.
 *  - AVG   : trung binh N mau gan nhat -> lam muot nhieu ngau nhien
 *  - MEDIAN: trung vi N mau gan nhat   -> loai bo gia tri dot bien (spike) tot hon AVG
 */
#include "filter.h"
#include "gtmt_proto.h"

void filter_reset(filter_t *f)
{
  f->count = 0;
  f->head = 0;
}

int32_t filter_push(filter_t *f, int32_t v, uint8_t mode, uint8_t n)
{
  if (n < 1) {
    n = 1;
  }
  if (n > FILTER_MAX_N) {
    n = FILTER_MAX_N;
  }

  /* Bo dem vong co kich thuoc n */
  if (f->head >= n) {
    f->head = 0;
  }
  f->buf[f->head] = v;
  f->head = (uint8_t)((f->head + 1) % n);
  if (f->count < n) {
    f->count++;
  }

  if (mode == FILTER_AVG) {
    int32_t sum = 0;
    for (uint8_t i = 0; i < f->count; i++) {
      sum += f->buf[i];
    }
    /* lam tron ve so gan nhat */
    return (sum >= 0) ? (sum + f->count / 2) / f->count
                      : (sum - f->count / 2) / f->count;
  }

  if (mode == FILTER_MEDIAN) {
    int32_t tmp[8];
    for (uint8_t i = 0; i < f->count; i++) {
      tmp[i] = f->buf[i];
    }
    /* sap xep chen (it phan tu nen nhanh) */
    for (uint8_t i = 1; i < f->count; i++) {
      int32_t key = tmp[i];
      int j = i - 1;
      while (j >= 0 && tmp[j] > key) {
        tmp[j + 1] = tmp[j];
        j--;
      }
      tmp[j + 1] = key;
    }
    if (f->count % 2) {
      return tmp[f->count / 2];
    }
    return (tmp[f->count / 2 - 1] + tmp[f->count / 2]) / 2;
  }

  return v; /* FILTER_NONE */
}
