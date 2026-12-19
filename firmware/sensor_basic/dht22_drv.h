/*
 * dht22_drv.h - Driver DHT22 (AM2302) tu viet, giao thuc 1 day (single-wire).
 *
 * Chan DATA noi vao PC01 = chan EXP6 tren Expansion Header (vi tri SPI MISO, LCD khong dung).
 * Cac chan da bi chiem tren BRD4180B + BRD4001A (theo board config cua SDK 2024.6):
 *   PC00/PC02/PC03/PA00 : Memory LCD      PA05/PA06/PD04 : VCOM + bat LCD
 *   PB00/PB01           : I2C (Si7021)    PD02/PD03      : LED
 */
#ifndef DHT22_DRV_H
#define DHT22_DRV_H

#include <stdint.h>
#include "em_gpio.h"

#ifndef DHT22_PORT
#define DHT22_PORT   gpioPortC
#endif
#ifndef DHT22_PIN
#define DHT22_PIN    1
#endif

void dht22_init(void);

/* Doc 1 lan (chan CPU khoang 5-6 ms).
 * Tra ve SENS_OK / SENS_NO_RESPONSE / SENS_TIMEOUT / SENS_CRC / SENS_RANGE,
 * hoac SENS_BUSY neu goi lai trong vong 2 s (DHT22 chua san sang). */
int dht22_read(int16_t *t100, uint16_t *rh100);

uint32_t dht22_error_count(void);

/* Loai cam bien phat hien o lan doc thanh cong gan nhat: 11 hoac 22 */
uint8_t dht22_model(void);

#endif
