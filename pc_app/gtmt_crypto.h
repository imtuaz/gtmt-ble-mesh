/*
 * gtmt_crypto.h - Ma hoa xac thuc AES-128-CCM va khung bao mat cho he thong GTMT.
 *
 * AES-CCM (NIST SP 800-38C / RFC 3610) = CTR (bi mat) + CBC-MAC (toan ven, xac thuc).
 * Day cung la thuat toan BLE Mesh dung o tang mang va tang ung dung.
 *
 * Backend:
 *   mac dinh          : AES-128 phan mem (gtmt_crypto.c) - chay ca tren MCU lan PC, da test
 *   GTMT_CRYPTO_PSA   : dung PSA Crypto (mbedTLS) tren EFR32 de tan dung bo tang toc
 *                       phan cung cua Secure Element (them component "PSA Crypto" + "AES"
 *                       + "CCM" trong .slcp)
 *
 * Khung bao mat (frame):
 *   [hdr:1][src:2][ctr:4][ciphertext:n][tag:4]           (tong = n + 11 byte)
 *    hdr = (version << 4) | type      src = ID nguon      ctr = bo dem (khong lap lai)
 *   AAD   = 7 byte dau (hdr, src, ctr): khong ma hoa nhung duoc xac thuc -> sua la bi phat hien
 *   Nonce = hdr | src | ctr | "GTMT" | 00 00   (13 byte, duy nhat vi ctr khong bao gio lap lai)
 *
 * Chong phat lai: ben nhan chi chap nhan ctr LON HON ctr cuoi cung da nhan tu cung src.
 * Phia gui tao ctr = (boot_count << 20) | dem_trong_lan_khoi_dong -> tang deu ca sau khi
 * khoi dong lai ma khong phai ghi flash moi lan gui.
 */
#ifndef GTMT_CRYPTO_H
#define GTMT_CRYPTO_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GTMT_KEY_LEN            16
#define GTMT_NONCE_LEN          13
#define GTMT_TAG_LEN            4
#define GTMT_FRAME_HDR_LEN      7
#define GTMT_FRAME_OVERHEAD     (GTMT_FRAME_HDR_LEN + GTMT_TAG_LEN)
#define GTMT_FRAME_VERSION      1

/* Loai khung */
#define GTMT_FT_ADV_SAMPLE      1   /* goi quang ba cua board cam bien (lop L1)       */
#define GTMT_FT_MESH_BATCH      2   /* lo du lieu nen, Client -> PC qua Mesh (lop L3) */

/* Ma loi */
#define GTMT_CRYPTO_OK          0
#define GTMT_CRYPTO_ERR_PARAM  (-1)
#define GTMT_CRYPTO_ERR_LEN    (-2)
#define GTMT_CRYPTO_ERR_VER    (-3)
#define GTMT_CRYPTO_ERR_AUTH   (-4)  /* sai MIC: sai key hoac du lieu bi sua */
#define GTMT_CRYPTO_ERR_REPLAY (-5)  /* ctr cu: goi bi phat lai */

/* ---------------- AES-128 (1 khoi) va AES-CCM muc thap ---------------- */

/* Ma hoa 1 khoi 16 byte (chi dung noi bo va de test voi vector FIPS-197) */
void gtmt_aes128_encrypt_block(const uint8_t key[GTMT_KEY_LEN], const uint8_t in[16],
                               uint8_t out[16]);

/* tag_len: so chan 4..16. Nonce 13 byte (do dai du lieu toi da 65535). */
int gtmt_ccm_encrypt(const uint8_t key[GTMT_KEY_LEN], const uint8_t nonce[GTMT_NONCE_LEN],
                     const uint8_t *aad, size_t aad_len,
                     const uint8_t *pt, size_t len,
                     uint8_t *ct, uint8_t *tag, size_t tag_len);

/* Tra ve GTMT_CRYPTO_OK hoac GTMT_CRYPTO_ERR_AUTH (khi do pt bi xoa ve 0) */
int gtmt_ccm_decrypt(const uint8_t key[GTMT_KEY_LEN], const uint8_t nonce[GTMT_NONCE_LEN],
                     const uint8_t *aad, size_t aad_len,
                     const uint8_t *ct, size_t len,
                     const uint8_t *tag, size_t tag_len, uint8_t *pt);

/* ---------------- Khung bao mat ---------------- */

/* Dong goi + ma hoa. Tra ve tong so byte (len + 11), hoac so am neu loi. */
int gtmt_frame_seal(const uint8_t key[GTMT_KEY_LEN], uint8_t type, uint16_t src, uint32_t ctr,
                    const uint8_t *pt, size_t len, uint8_t *out, size_t cap);

typedef struct {
  uint8_t  type;
  uint16_t src;
  uint32_t ctr;
} gtmt_frame_info_t;

/* Giai ma + kiem tra. Tra ve so byte du lieu (>= 0) hoac ma loi am. */
int gtmt_frame_open(const uint8_t key[GTMT_KEY_LEN], const uint8_t *in, size_t len,
                    gtmt_frame_info_t *info, uint8_t *pt, size_t cap);

/* ---------------- Chong phat lai ---------------- */

#define GTMT_REPLAY_SLOTS 8

typedef struct {
  uint16_t src[GTMT_REPLAY_SLOTS];
  uint32_t last[GTMT_REPLAY_SLOTS];
  uint8_t  used;
  uint8_t  next;       /* o se bi thay khi bang day */
  uint32_t rejected;   /* so goi bi tu choi vi phat lai (de thong ke) */
} gtmt_replay_t;

void gtmt_replay_init(gtmt_replay_t *r);

/* Goi SAU KHI frame_open thanh cong. Tra ve GTMT_CRYPTO_OK (chap nhan, cap nhat ctr)
 * hoac GTMT_CRYPTO_ERR_REPLAY. Bang day -> thay nguon cu nhat theo vong. */
int gtmt_replay_check(gtmt_replay_t *r, uint16_t src, uint32_t ctr);

/* Bo dem phia gui: (boot_count << 20) | n. Moi lan khoi dong gui duoc ~1 trieu goi. */
static inline uint32_t gtmt_make_ctr(uint32_t boot_count, uint32_t n)
{
  return (boot_count << 20) | (n & 0xFFFFFu);
}

#ifdef __cplusplus
}
#endif

#endif /* GTMT_CRYPTO_H */
