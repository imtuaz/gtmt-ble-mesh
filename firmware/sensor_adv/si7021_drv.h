/*
 * si7021_drv.h - Driver Si7021 (I2C) tu viet, KHONG dung component "Si70xx" cua SDK.
 *
 *  - Giao tiep bang I2CSPM (chi dung ham truyen byte, logic lenh tu viet)
 *  - Doc va kiem tra CRC-8 cua chip (poly 0x31, init 0x00)
 *  - Cau hinh thanh ghi User Register 1 (do phan giai RH12/T14, tat heater)
 *  - Do kieu "No Hold Master" + may trang thai -> KHONG chan CPU trong luc chip dang do
 */
#ifndef SI7021_DRV_H
#define SI7021_DRV_H

#include <stdint.h>

/* Tra ve SENS_OK neu tim thay chip va cau hinh thanh cong */
int si7021_init(void);

/* Bat dau 1 phep do (do am truoc, nhiet do sau). Tra ve SENS_OK hoac ma loi. */
int si7021_start(void);

/* Goi lien tuc tu vong lap chinh.
 * Tra ve SENS_BUSY khi dang do; khi xong tra ve SENS_OK (gia tri trong t100/rh100) hoac ma loi. */
int si7021_poll(int16_t *t100, uint16_t *rh100);

/* Ma dinh danh doc duoc luc init (0x15 = Si7021) */
uint8_t si7021_device_id(void);

/* Dem loi tich luy (hien thi len LCD / bao cao) */
uint32_t si7021_error_count(void);

#endif
