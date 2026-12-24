/*
 * si7021_drv.c - Driver Si7021 tu viet.
 *
 * Tai lieu: Si7021-A20 datasheet, muc 5 (I2C Interface) va bang lenh (Table 11).
 *
 * Quy trinh 1 phep do (khong chan CPU):
 *   START  : gui lenh 0xF5 (Measure RH, No Hold Master)
 *   RH_WAIT: cho >= 23 ms (RH 12-bit 12 ms + temperature 10.8 ms), roi doc 3 byte
 *            [MSB][LSB][CRC]. Neu chip con dang do no se NACK -> thu lai sau 5 ms.
 *   gui 0xF3 (Measure Temperature, No Hold Master)
 *   T_WAIT : cho >= 11 ms, doc 3 byte [MSB][LSB][CRC]
 */
#include "si7021_drv.h"
#include "gtmt_proto.h"

#include "sl_i2cspm.h"
#include "sl_i2cspm_instances.h"
#include "sl_sleeptimer.h"
#include "sl_udelay.h"
#include "em_gpio.h"
#include "em_i2c.h"

/* Ten instance I2CSPM tao trong .slcp. Mac dinh "sensor" -> sl_i2cspm_sensor */
#ifndef SI7021_I2C
#define SI7021_I2C            sl_i2cspm_sensor
#endif

#define SI7021_ADDR           0x40

#define CMD_MEAS_RH_NOHOLD    0xF5
#define CMD_MEAS_T_NOHOLD     0xF3
#define CMD_RESET             0xFE
#define CMD_WRITE_USER_REG1   0xE6
#define CMD_READ_USER_REG1    0xE7
#define CMD_READ_ID2_1        0xFC
#define CMD_READ_ID2_2        0xC9

#define USER_REG1_RES1        0x80  /* bit7 */
#define USER_REG1_HTRE        0x04  /* bit2 heater */
#define USER_REG1_RES0        0x01  /* bit0 */

#define RH_CONV_MS            25
#define T_CONV_MS             12
#define RETRY_STEP_MS         5
#define MAX_READ_RETRY        10   /* HTU21 do nhiet do 14 bit mat toi 50 ms: 12 + 10 x 5 = 62 ms */

typedef enum { ST_IDLE, ST_RH_WAIT, ST_T_WAIT } si_state_t;

static si_state_t state = ST_IDLE;
static uint64_t   deadline_tick;
static uint8_t    retry;
static uint16_t   rh_code;
static uint8_t    dev_id;
static uint32_t   err_count;

/* ------------------------------------------------------------------ */
/* CRC-8 cua Si7021: x^8 + x^5 + x^4 + 1 (0x31), gia tri dau 0x00     */
static uint8_t si_crc8(const uint8_t *d, int n)
{
  uint8_t crc = 0x00;
  for (int i = 0; i < n; i++) {
    crc ^= d[i];
    for (int b = 0; b < 8; b++) {
      crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
    }
  }
  return crc;
}

static I2C_TransferReturn_TypeDef i2c_xfer(uint16_t flags,
                                           uint8_t *wr, uint16_t wlen,
                                           uint8_t *rd, uint16_t rlen)
{
  I2C_TransferSeq_TypeDef seq;
  seq.addr        = SI7021_ADDR << 1;
  seq.flags       = flags;
  seq.buf[0].data = wr;
  seq.buf[0].len  = wlen;
  seq.buf[1].data = rd;
  seq.buf[1].len  = rlen;
  if (flags == I2C_FLAG_READ) {   /* voi READ, buf[0] la bo dem nhan */
    seq.buf[0].data = rd;
    seq.buf[0].len  = rlen;
  }
  return I2CSPM_Transfer(SI7021_I2C, &seq);
}

static int write_cmd(uint8_t cmd)
{
  return i2c_xfer(I2C_FLAG_WRITE, &cmd, 1, NULL, 0) == i2cTransferDone ? 0 : -1;
}

/* ------------------------------------------------------------------ */
/* Go ket bus I2C (I2C-bus spec UM10204, muc 3.1.16 "Bus clear").
 * Neu MCU bi reset dung luc cam bien dang gui 1 bit '0', cam bien se giu SDA o muc thap
 * mai mai (no van cho xung SCL tiep theo) -> moi giao dich sau deu that bai, chi rut nguon
 * moi het. Cach go: tam ngat I2C0 khoi chan, tu phat toi da 9 xung SCL bang GPIO cho den
 * khi SDA nha len, roi tao dieu kien STOP; sau do tra chan lai cho I2C0. */
#ifndef SI7021_SCL_PORT
#define SI7021_SCL_PORT  gpioPortB
#define SI7021_SCL_PIN   0
#define SI7021_SDA_PORT  gpioPortB
#define SI7021_SDA_PIN   1
#endif
#define BUS_CLEAR_HALF_US 5   /* nua chu ky ~100 kHz */

static void i2c_bus_clear(void)
{
  uint32_t route = GPIO->I2CROUTE[0].ROUTEEN;
  GPIO->I2CROUTE[0].ROUTEEN = 0;                     /* chan ve GPIO thuong */

  GPIO_PinModeSet(SI7021_SDA_PORT, SI7021_SDA_PIN, gpioModeWiredAndPullUp, 1);
  GPIO_PinModeSet(SI7021_SCL_PORT, SI7021_SCL_PIN, gpioModeWiredAndPullUp, 1);
  sl_udelay_wait(BUS_CLEAR_HALF_US);

  for (int i = 0; i < 9 && !GPIO_PinInGet(SI7021_SDA_PORT, SI7021_SDA_PIN); i++) {
    GPIO_PinOutClear(SI7021_SCL_PORT, SI7021_SCL_PIN);
    sl_udelay_wait(BUS_CLEAR_HALF_US);
    GPIO_PinOutSet(SI7021_SCL_PORT, SI7021_SCL_PIN);
    sl_udelay_wait(BUS_CLEAR_HALF_US);
  }
  /* STOP: SDA 0 -> 1 trong khi SCL = 1 */
  GPIO_PinOutClear(SI7021_SCL_PORT, SI7021_SCL_PIN);
  sl_udelay_wait(BUS_CLEAR_HALF_US);
  GPIO_PinOutClear(SI7021_SDA_PORT, SI7021_SDA_PIN);
  sl_udelay_wait(BUS_CLEAR_HALF_US);
  GPIO_PinOutSet(SI7021_SCL_PORT, SI7021_SCL_PIN);
  sl_udelay_wait(BUS_CLEAR_HALF_US);
  GPIO_PinOutSet(SI7021_SDA_PORT, SI7021_SDA_PIN);
  sl_udelay_wait(BUS_CLEAR_HALF_US);

  GPIO->I2CROUTE[0].ROUTEEN = route;                 /* tra chan lai cho I2C0 */
  SI7021_I2C->CMD = I2C_CMD_ABORT | I2C_CMD_CLEARTX | I2C_CMD_CLEARPC;
}

static uint64_t now_tick(void) { return sl_sleeptimer_get_tick_count64(); }
static uint64_t ms_tick(uint32_t ms) { return sl_sleeptimer_ms_to_tick(ms); }

static int fail(int code)
{
  err_count++;
  state = ST_IDLE;
  return code;
}

/* ------------------------------------------------------------------ */
int si7021_init(void)
{
  uint8_t buf[6];

  /* 0. Go ket bus phong truong hop MCU vua bi reset giua chung 1 giao dich */
  i2c_bus_clear();

  /* 1. Soft reset, chip can toi da 15 ms de khoi dong lai (chi chan luc init) */
  if (write_cmd(CMD_RESET) != 0) {
    return fail(SENS_NO_RESPONSE);
  }
  sl_sleeptimer_delay_millisecond(20);

  /* 2. Doc Electronic ID byte 2: [SNB3][SNB2][CRC][SNB1][SNB0][CRC]
   *    SNB3 = 0x15 -> Si7021, 0x14 -> Si7020, 0x0D -> Si7013 */
  /*    Module clone (HTU21D/SHT21) co the khong ho tro lenh nay -> khong coi la loi */
  uint8_t id_cmd[2] = { CMD_READ_ID2_1, CMD_READ_ID2_2 };
  dev_id = 0;
  if (i2c_xfer(I2C_FLAG_WRITE_READ, id_cmd, 2, buf, 6) == i2cTransferDone
      && si_crc8(buf, 2) == buf[2]) {
    dev_id = buf[0];
  }

  /* 3. Cau hinh User Register 1 (doc - sua - ghi, giu nguyen bit du phong):
   *    RES1=0, RES0=0 -> RH 12 bit / T 14 bit ; HTRE=0 -> tat heater */
  uint8_t reg_cmd = CMD_READ_USER_REG1;
  uint8_t reg;
  if (i2c_xfer(I2C_FLAG_WRITE_READ, &reg_cmd, 1, &reg, 1) != i2cTransferDone) {
    return fail(SENS_NO_RESPONSE);
  }
  reg &= (uint8_t)~(USER_REG1_RES1 | USER_REG1_RES0 | USER_REG1_HTRE);
  uint8_t wr[2] = { CMD_WRITE_USER_REG1, reg };
  if (i2c_xfer(I2C_FLAG_WRITE, wr, 2, NULL, 0) != i2cTransferDone) {
    return fail(SENS_NO_RESPONSE);
  }

  /* 4. Doc lai de xac nhan da ghi dung */
  uint8_t check;
  if (i2c_xfer(I2C_FLAG_WRITE_READ, &reg_cmd, 1, &check, 1) != i2cTransferDone
      || check != reg) {
    return fail(SENS_NO_RESPONSE);
  }

  state = ST_IDLE;
  return SENS_OK;
}

int si7021_start(void)
{
  if (write_cmd(CMD_MEAS_RH_NOHOLD) != 0) {
    return fail(SENS_NO_RESPONSE);
  }
  state = ST_RH_WAIT;
  retry = 0;
  deadline_tick = now_tick() + ms_tick(RH_CONV_MS);
  return SENS_OK;
}

/* Doc 3 byte ket qua va kiem tra CRC. 0 = ok, 1 = chip con ban (NACK), <0 = loi */
static int read_result(uint16_t *code)
{
  uint8_t b[3];
  I2C_TransferReturn_TypeDef r = i2c_xfer(I2C_FLAG_READ, NULL, 0, b, 3);
  if (r == i2cTransferNack) {
    return 1;
  }
  if (r != i2cTransferDone) {
    return -SENS_NO_RESPONSE;
  }
  if (si_crc8(b, 2) != b[2]) {
    return -SENS_CRC;
  }
  *code = (uint16_t)((b[0] << 8) | b[1]);
  return 0;
}

int si7021_poll(int16_t *t100, uint16_t *rh100)
{
  if (state == ST_IDLE) {
    return SENS_OK;
  }
  if (now_tick() < deadline_tick) {
    return SENS_BUSY;
  }

  uint16_t code;
  int r = read_result(&code);
  if (r == 1) {                       /* chua do xong -> doi them */
    if (++retry > MAX_READ_RETRY) {
      return fail(SENS_TIMEOUT);
    }
    deadline_tick = now_tick() + ms_tick(RETRY_STEP_MS);
    return SENS_BUSY;
  }
  if (r < 0) {
    return fail(-r);
  }

  if (state == ST_RH_WAIT) {
    rh_code = code;
    if (write_cmd(CMD_MEAS_T_NOHOLD) != 0) {
      return fail(SENS_NO_RESPONSE);
    }
    state = ST_T_WAIT;
    retry = 0;
    deadline_tick = now_tick() + ms_tick(T_CONV_MS);
    return SENS_BUSY;
  }

  /* ST_T_WAIT: tinh ket qua (so nguyen, x100)
   *   RH = 125 * code / 65536 - 6
   *   T  = 175.72 * code / 65536 - 46.85 */
  int32_t rh = (int32_t)(((uint32_t)12500 * rh_code) >> 16) - 600;
  int32_t t  = (int32_t)(((uint32_t)17572 * code) >> 16) - 4685;
  if (rh < 0) {
    rh = 0;                           /* datasheet: co the ra am nho, ep ve 0..100 */
  }
  if (rh > 10000) {
    rh = 10000;
  }
  state = ST_IDLE;
  if (t < -4000 || t > 12500) {
    err_count++;
    return SENS_RANGE;
  }
  *t100  = (int16_t)t;
  *rh100 = (uint16_t)rh;
  return SENS_OK;
}

uint8_t si7021_device_id(void) { return dev_id; }
uint32_t si7021_error_count(void) { return err_count; }
