/*
 * gtmt_codec.h - Nen du lieu cam bien cho truyen qua BLE Mesh.
 *
 * Dung chung cho MCU (EFR32) va PC (giai nen). Chi dung C99, khong cap phat dong.
 *
 * Y tuong:
 *  1. Luong tu hoa: nhiet do 0.1 do C (11 bit, -40.0..164.7), do am 0.1 % (10 bit, 0..100.0)
 *  2. Mau dau tien trong tin nhan ghi day du; cac mau sau ghi DELTA so voi mau truoc,
 *     ma zigzag 4 bit (-7..+7 = -0.7..+0.7). Vuot nguong -> ma thoat (15) + gia tri day du.
 *  3. Gop N mau lien tiep (seq tang 1) vao 1 tin nhan.
 *
 * Dinh dang (luong bit, MSB truoc):
 *   [ver:2][n-1:3][rsv:3] [first_seq:16]
 *   mau 0      : [st:2] + voi moi cam bien OK: [T:11][H:10]
 *   mau i >= 1 : [st:2] + voi moi cam bien OK:
 *                  neu mau truoc cung OK : [dT:4]( [T:11] neu dT==15 ) [dH:4]( [H:10] neu dH==15 )
 *                  nguoc lai             : [T:11][H:10]
 *   dem cho du byte bang bit 0.
 *   st: bit0 = cam bien 1 (HTU21/Si7021) OK, bit1 = cam bien 2 (DHT22) OK
 *
 * Luu y: nen co MAT MAT do luong tu hoa (sai so toi da 0.05 do C / 0.05 %RH), nho hon
 * nhieu so voi sai so cam bien (HTU21 +-0.3 do C, DHT22 +-0.5 do C).
 */
#ifndef GTMT_CODEC_H
#define GTMT_CODEC_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GTMT_CODEC_VERSION     1
#define GTMT_CODEC_MAX_SAMPLES 8

#define GTMT_ST_S1_OK          0x01
#define GTMT_ST_S2_OK          0x02

/* 1 mau do (don vi x100 giong goi Cau 1) */
typedef struct {
  int16_t  t1;      /* nhiet do cam bien 1, x100 do C */
  uint16_t h1;      /* do am cam bien 1, x100 %RH     */
  int16_t  t2;      /* cam bien 2 (DHT22)             */
  uint16_t h2;
  uint8_t  status;  /* GTMT_ST_*                      */
} gtmt_sample_t;

/* Kich thuoc neu gui tho (khong nen): seq 2 byte + moi mau 9 byte */
#define GTMT_RAW_SIZE(n)       (2u + 9u * (unsigned)(n))

/* Kich thuoc toi da sau nen. Xau nhat moi mau: 2 + 2 x (4+11+4+10) = 60 bit < 8 byte */
#define GTMT_CODEC_MAX_SIZE(n) (3u + (unsigned)(n) * 8u)

/* Nen n mau (1..8) co seq lien tiep bat dau tu first_seq.
 * Tra ve so byte da ghi, 0 neu loi (n sai, bo dem nho). */
size_t gtmt_codec_encode(const gtmt_sample_t *s, uint8_t n, uint16_t first_seq,
                         uint8_t *out, size_t cap);

/* Giai nen. Tra ve so mau (>=1) hoac so am neu loi:
 *   -1 sai phien ban, -2 du lieu bi cut, -3 bo dem dich qua nho, -4 gia tri ngoai mien */
int gtmt_codec_decode(const uint8_t *in, size_t len, gtmt_sample_t *s, uint8_t max,
                      uint16_t *first_seq);

/* Luong tu hoa 1 mau dung nhu khi nen -> de so sanh trong test */
void gtmt_codec_quantize(gtmt_sample_t *s);

#ifdef __cplusplus
}
#endif

#endif /* GTMT_CODEC_H */
