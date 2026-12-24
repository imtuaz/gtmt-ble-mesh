/*
 * test_crosscheck.c - Kiem thu phan hai cam bien kiem tra lan nhau (crosscheck.c) tren PC.
 *
 * Build va chay: tests\run_tests.bat   (MinGW gcc)
 *
 * Dung dung file crosscheck.c cua firmware, chi thay so do bang so cho truoc.
 */
#include <stdio.h>

#include "crosscheck.h"
#include "gtmt_proto.h"

static int g_fail, g_pass;

#define CHECK(cond, ...)                                    \
  do {                                                      \
    if (cond) {                                             \
      g_pass++;                                             \
    } else {                                                \
      g_fail++;                                             \
      printf("  [FAIL] %s:%d: ", __FILE__, __LINE__);       \
      printf(__VA_ARGS__);                                  \
      printf("\n");                                         \
    }                                                       \
  } while (0)

static xcheck_t x;
static uint32_t now;
static uint8_t  si, dht;   /* trang thai 2 con sau khi kiem tra */
static uint8_t  use;       /* con duoc dung                     */
static int16_t  temp;      /* nhiet do chot lai, x100           */

/* 1 lan do, cach lan truoc 5 giay */
static void measure(uint8_t si_st, int16_t si_t, uint8_t dht_st, int16_t dht_t)
{
  si = si_st;
  dht = dht_st;
  now += 5000;
  use = xcheck_run(&x, now, &si, si_t, &dht, dht_t);
  temp = xcheck_temp(&x, si_t, dht_t);
}

/* Bat dau lai voi 2 con dang tot: HTU21 30,70 do ; DHT22 29,70 do */
static void start(void)
{
  xcheck_reset(&x);
  for (int i = 0; i < 10; i++) {
    measure(SENS_OK, 3070, SENS_OK, 2970);
  }
}

static void test_normal(void)
{
  printf("[1] Hai con khop nhau\n");
  start();
  CHECK(use == XC_HTU21 && temp == 3070, "phai dung HTU21: con %d, %d", use, temp);
  CHECK(xcheck_offset(&x) == 100, "do lech hoc duoc sai: %d", xcheck_offset(&x));
  measure(SENS_OK, 3870, SENS_OK, 3770);
  CHECK(si == SENS_OK && dht == SENS_OK && temp == 3870, "ca hai cung nong len 8 do ma bi loai");
}

static void test_lost(void)
{
  printf("[2] Mat HTU21, roi mat ca hai\n");
  start();
  measure(SENS_NO_RESPONSE, 0, SENS_OK, 2970);
  CHECK(use == XC_DHT22 && temp == 3070, "chua bu do lech: con %d, %d", use, temp);
  measure(SENS_NO_RESPONSE, 0, SENS_NO_RESPONSE, 0);
  CHECK(use == XC_NONE && temp == XC_NO_TEMP, "mat ca hai ma van co so: con %d, %d", use, temp);
  measure(SENS_OK, 3071, SENS_OK, 2970);
  CHECK(use == XC_HTU21 && temp == 3071, "co lai ma khong dung HTU21: con %d, %d", use, temp);
}

static void test_zero(void)
{
  printf("[3] DHT22 gui so 0 ma van bao tot\n");
  start();
  for (int i = 0; i < 30; i++) {
    measure(SENS_OK, 3070, SENS_OK, 0);
    CHECK(dht == SENS_MISMATCH && si == SENS_OK && use == XC_HTU21 && temp == 3070,
          "lan %d: trang thai %d/%d, con %d, %d", i, si, dht, use, temp);
  }
  CHECK(xcheck_offset(&x) == 100, "so sai lam hong do lech: %d", xcheck_offset(&x));
  measure(SENS_OK, 3070, SENS_OK, 2970);
  CHECK(dht == SENS_OK, "da tot lai ma van bi loai");
}

static void test_jump(void)
{
  printf("[4] HTU21 nhay so\n");
  start();
  measure(SENS_OK, 12500, SENS_OK, 2970);
  CHECK(si == SENS_MISMATCH && dht == SENS_OK && use == XC_DHT22 && temp == 3070,
        "trang thai %d/%d, con %d, %d", si, dht, use, temp);
  measure(SENS_OK, 12500, SENS_NO_RESPONSE, 0);
  CHECK(use == XC_NONE, "mat con tot thi quay lai dung con dang sai");
  measure(SENS_OK, 3060, SENS_NO_RESPONSE, 0);
  CHECK(use == XC_HTU21 && temp == 3060, "da ve gan so tot cu ma chua duoc dung");
}

static void test_unsure(void)
{
  printf("[5] Lech nhau ngay tu dau: khong doan con nao sai\n");
  xcheck_reset(&x);
  measure(SENS_OK, 3000, SENS_OK, 1000);
  CHECK(use == XC_NONE && si == SENS_OK && dht == SENS_OK && temp == XC_NO_TEMP,
        "trang thai %d/%d, con %d, %d", si, dht, use, temp);
}

int main(void)
{
  test_normal();
  test_lost();
  test_zero();
  test_jump();
  test_unsure();
  printf("\nKET QUA: %d dat, %d loi\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
