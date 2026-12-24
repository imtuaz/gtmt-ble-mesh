/*
 * dht22_drv.c - Driver DHT22 / DHT11 tu viet (tu nhan dien loai cam bien).
 *
 * Giao thuc (AM2302 datasheet):
 *   MCU keo DATA xuong muc 0 >= 1 ms (start), roi nha ra (pull-up keo len 1)
 *   DHT tra loi: 0 trong ~80 us, 1 trong ~80 us
 *   40 bit du lieu, moi bit: 0 trong ~50 us, roi 1 trong 26-28 us (bit 0) hoac ~70 us (bit 1)
 *   Du lieu: RH_H RH_L T_H T_L CHECKSUM ; checksum = (tong 4 byte dau) & 0xFF
 *   RH, T don vi 0.1 ; bit 15 cua T la dau am.
 *
 * Do do rong xung bang bo dem chu ky DWT->CYCCNT cua loi Cortex-M33 (chinh xac ~12 ns o 80 MHz).
 * Trong luc doc 40 bit dung CORE_ATOMIC: chan cac ngat uu tien thap nhung VAN cho ngat
 * radio BLE (uu tien cao) chay -> stack BLE khong bi anh huong. Neu ngat radio lam xung bi
 * do sai thi checksum se bat duoc va lan do sau se doc lai.
 */
#include "dht22_drv.h"
#include "gtmt_proto.h"

#include "sl_clock_manager.h"
#include "em_core.h"
#include "sl_udelay.h"
#include "sl_sleeptimer.h"

#define START_LOW_US       19000  /* DHT11 can >= 18 ms, DHT22 chap nhan 0.8..20 ms -> 19 ms hop ca 2 */
#define RESP_TIMEOUT_US    120
#define BIT_LOW_TIMEOUT_US 90
#define BIT_HIGH_TIMEOUT_US 110
#define BIT_ONE_THRESH_US  45     /* > 45 us muc 1 -> bit 1 */
#define MIN_INTERVAL_MS    2000

static uint32_t cyc_per_us;
static uint32_t err_count;
static uint64_t last_read_tick;
static int      has_read;
static uint8_t  dht_model = 22;   /* 11 hoac 22, nhan dien tu du lieu */

static inline unsigned pin_level(void)
{
  return GPIO_PinInGet(DHT22_PORT, DHT22_PIN);
}

/* Cho chan roi khoi muc 'level'. Tra ve so chu ky da cho, hoac 0xFFFFFFFF neu qua thoi gian */
static uint32_t wait_while(unsigned level, uint32_t timeout_us)
{
  uint32_t start = DWT->CYCCNT;
  uint32_t limit = timeout_us * cyc_per_us;
  while (pin_level() == level) {
    if ((DWT->CYCCNT - start) > limit) {
      return 0xFFFFFFFFu;
    }
  }
  return DWT->CYCCNT - start;
}

void dht22_init(void)
{
  sl_clock_manager_enable_bus_clock(SL_BUS_CLOCK_GPIO);

  /* Wired-AND + pull-up: ghi 0 -> keo xuong, ghi 1 -> nha day (open-drain) */
  GPIO_PinModeSet(DHT22_PORT, DHT22_PIN, gpioModeWiredAndPullUp, 1);

  /* Bat bo dem chu ky DWT */
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

  cyc_per_us = SystemCoreClockGet() / 1000000u;
  if (cyc_per_us == 0) {
    cyc_per_us = 1;
  }
  has_read = 0;
}

static int fail(int code)
{
  err_count++;
  GPIO_PinOutSet(DHT22_PORT, DHT22_PIN);
  return code;
}

int dht22_read(int16_t *t100, uint16_t *rh100)
{
  uint64_t now = sl_sleeptimer_get_tick_count64();
  if (has_read && (now - last_read_tick) < sl_sleeptimer_ms_to_tick(MIN_INTERVAL_MS)) {
    return SENS_BUSY;
  }
  last_read_tick = now;
  has_read = 1;

  uint8_t data[5] = { 0 };
  uint32_t thresh = BIT_ONE_THRESH_US * cyc_per_us;

  /* 1. Tin hieu start: keo xuong >= 1 ms */
  GPIO_PinOutClear(DHT22_PORT, DHT22_PIN);
  sl_udelay_wait(START_LOW_US);

  CORE_DECLARE_IRQ_STATE;
  CORE_ENTER_ATOMIC();

  /* 2. Nha day, doi DHT tra loi */
  GPIO_PinOutSet(DHT22_PORT, DHT22_PIN);
  if (wait_while(1, RESP_TIMEOUT_US) == 0xFFFFFFFFu) {   /* doi DHT keo xuong */
    CORE_EXIT_ATOMIC();
    return fail(SENS_NO_RESPONSE);
  }
  if (wait_while(0, RESP_TIMEOUT_US) == 0xFFFFFFFFu      /* ~80 us muc 0 */
      || wait_while(1, RESP_TIMEOUT_US) == 0xFFFFFFFFu) { /* ~80 us muc 1 */
    CORE_EXIT_ATOMIC();
    return fail(SENS_TIMEOUT);
  }

  /* 3. Doc 40 bit */
  for (int i = 0; i < 40; i++) {
    if (wait_while(0, BIT_LOW_TIMEOUT_US) == 0xFFFFFFFFu) {
      CORE_EXIT_ATOMIC();
      return fail(SENS_TIMEOUT);
    }
    uint32_t high = wait_while(1, BIT_HIGH_TIMEOUT_US);
    if (high == 0xFFFFFFFFu) {
      CORE_EXIT_ATOMIC();
      return fail(SENS_TIMEOUT);
    }
    data[i / 8] = (uint8_t)(data[i / 8] << 1);
    if (high > thresh) {
      data[i / 8] |= 1;
    }
  }
  CORE_EXIT_ATOMIC();

  /* 4. Kiem tra checksum */
  uint8_t sum = (uint8_t)(data[0] + data[1] + data[2] + data[3]);
  if (sum != data[4]) {
    return fail(SENS_CRC);
  }
  /* Khung toan bit 0 van dung checksum (0 = 0) nhung khong phai so do that -> coi la loi */
  if ((data[0] | data[1] | data[2] | data[3]) == 0) {
    return fail(SENS_RANGE);
  }

  /* 5. Giai ma: tu nhan dien DHT11 / DHT22, don vi 0.1 -> x100
   *   DHT22: RH = (b0<<8|b1)/10 <= 100.0 -> b0 luon <= 3
   *   DHT11: b0 = phan nguyen %RH (20..90) , b2 = phan nguyen do C, b1/b3 = phan thap phan
   *   -> b0 >= 4 chac chan la DHT11 */
  int32_t rh, t;
  if (data[0] >= 4) {
    dht_model = 11;
    rh = (int32_t)data[0] * 10 + (data[1] % 10);
    t  = (int32_t)data[2] * 10 + ((data[3] & 0x7F) % 10);
    if (data[3] & 0x80) {
      t = -t;
    }
  } else {
    dht_model = 22;
    rh = (int32_t)((data[0] << 8) | data[1]);
    t  = (int32_t)(((data[2] & 0x7F) << 8) | data[3]);
    if (data[2] & 0x80) {
      t = -t;
    }
  }
  if (rh > 1000 || t < -400 || t > 800) {   /* 0-100 %RH, -40..80 do C */
    return fail(SENS_RANGE);
  }
  *rh100 = (uint16_t)(rh * 10);
  *t100  = (int16_t)(t * 10);
  return SENS_OK;
}

uint32_t dht22_error_count(void) { return err_count; }
uint8_t  dht22_model(void) { return dht_model; }
