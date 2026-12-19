/*
 * gtmt_crypto.c - AES-128 (phan mem), AES-CCM, khung bao mat, chong phat lai.
 * Xem mo ta trong gtmt_crypto.h.
 */
#include "gtmt_crypto.h"

#include <string.h>

#ifdef GTMT_CRYPTO_PSA
#include "psa/crypto.h"
#endif

/* =========================== AES-128 (FIPS-197) =========================== */

static const uint8_t sbox[256] = {
  0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
  0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
  0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
  0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
  0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
  0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
  0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
  0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
  0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
  0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
  0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
  0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
  0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
  0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
  0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
  0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16
};

static uint8_t xtime(uint8_t x)
{
  return (uint8_t)((x << 1) ^ ((x & 0x80) ? 0x1b : 0x00));
}

/* Mo rong khoa: 11 khoa vong x 16 byte */
static void aes_expand(const uint8_t key[16], uint8_t rk[176])
{
  static const uint8_t rcon[10] = { 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1b, 0x36 };
  memcpy(rk, key, 16);
  for (int i = 4; i < 44; i++) {
    uint8_t t[4];
    memcpy(t, &rk[(i - 1) * 4], 4);
    if (i % 4 == 0) {
      uint8_t u = t[0];          /* RotWord + SubWord + Rcon */
      t[0] = (uint8_t)(sbox[t[1]] ^ rcon[i / 4 - 1]);
      t[1] = sbox[t[2]];
      t[2] = sbox[t[3]];
      t[3] = sbox[u];
    }
    for (int j = 0; j < 4; j++) {
      rk[i * 4 + j] = (uint8_t)(rk[(i - 4) * 4 + j] ^ t[j]);
    }
  }
}

static void aes_encrypt_rk(const uint8_t rk[176], const uint8_t in[16], uint8_t out[16])
{
  uint8_t s[16];
  for (int i = 0; i < 16; i++) {
    s[i] = (uint8_t)(in[i] ^ rk[i]);
  }
  for (int round = 1; round <= 10; round++) {
    uint8_t t[16];
    /* SubBytes + ShiftRows (trang thai luu theo cot: s[c*4 + r]) */
    for (int c = 0; c < 4; c++) {
      for (int r = 0; r < 4; r++) {
        t[c * 4 + r] = sbox[s[((c + r) % 4) * 4 + r]];
      }
    }
    /* MixColumns (tru vong cuoi) */
    if (round != 10) {
      for (int c = 0; c < 4; c++) {
        uint8_t *a = &t[c * 4];
        uint8_t a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3];
        uint8_t all = (uint8_t)(a0 ^ a1 ^ a2 ^ a3);
        a[0] = (uint8_t)(a0 ^ all ^ xtime((uint8_t)(a0 ^ a1)));
        a[1] = (uint8_t)(a1 ^ all ^ xtime((uint8_t)(a1 ^ a2)));
        a[2] = (uint8_t)(a2 ^ all ^ xtime((uint8_t)(a2 ^ a3)));
        a[3] = (uint8_t)(a3 ^ all ^ xtime((uint8_t)(a3 ^ a0)));
      }
    }
    for (int i = 0; i < 16; i++) {
      s[i] = (uint8_t)(t[i] ^ rk[round * 16 + i]);
    }
  }
  memcpy(out, s, 16);
}

void gtmt_aes128_encrypt_block(const uint8_t key[16], const uint8_t in[16], uint8_t out[16])
{
  uint8_t rk[176];
  aes_expand(key, rk);
  aes_encrypt_rk(rk, in, out);
  memset(rk, 0, sizeof(rk));
}

/* =========================== AES-CCM (phan mem) =========================== */

#define CCM_L 2   /* 15 - 13 byte nonce: truong do dai 2 byte */

static int ccm_params_ok(size_t aad_len, size_t len, size_t tag_len)
{
  return tag_len >= 4 && tag_len <= 16 && (tag_len % 2) == 0 && len <= 0xFFFF && aad_len < 0xFF00;
}

#ifndef GTMT_CRYPTO_PSA

/* Tinh CBC-MAC (T) va khoi S0 de che tag */
static void ccm_mac(const uint8_t rk[176], const uint8_t nonce[13], const uint8_t *aad, size_t aad_len,
                    const uint8_t *pt, size_t len, size_t tag_len, uint8_t mac[16])
{
  uint8_t b[16], x[16];

  /* B0 = flags | nonce | do dai */
  b[0] = (uint8_t)((aad_len ? 0x40 : 0x00) | (((tag_len - 2) / 2) << 3) | (CCM_L - 1));
  memcpy(&b[1], nonce, 13);
  b[14] = (uint8_t)(len >> 8);
  b[15] = (uint8_t)len;
  aes_encrypt_rk(rk, b, x);

  /* Du lieu xac thuc kem theo (AAD), dau co 2 byte do dai */
  if (aad_len) {
    size_t pos = 0;
    memset(b, 0, 16);
    b[0] = (uint8_t)(aad_len >> 8);
    b[1] = (uint8_t)aad_len;
    size_t first = aad_len < 14 ? aad_len : 14;
    memcpy(&b[2], aad, first);
    pos = first;
    for (int i = 0; i < 16; i++) x[i] ^= b[i];
    aes_encrypt_rk(rk, x, x);
    while (pos < aad_len) {
      size_t n = aad_len - pos < 16 ? aad_len - pos : 16;
      for (size_t i = 0; i < n; i++) x[i] ^= aad[pos + i];
      aes_encrypt_rk(rk, x, x);
      pos += n;
    }
  }

  /* Du lieu (them 0 cho du khoi) */
  for (size_t pos = 0; pos < len; pos += 16) {
    size_t n = len - pos < 16 ? len - pos : 16;
    for (size_t i = 0; i < n; i++) x[i] ^= pt[pos + i];
    aes_encrypt_rk(rk, x, x);
  }
  memcpy(mac, x, 16);
}

/* Khoi bo dem A_i = flags | nonce | i */
static void ccm_ctr_block(const uint8_t rk[176], const uint8_t nonce[13], uint16_t i, uint8_t s[16])
{
  uint8_t a[16];
  a[0] = CCM_L - 1;
  memcpy(&a[1], nonce, 13);
  a[14] = (uint8_t)(i >> 8);
  a[15] = (uint8_t)i;
  aes_encrypt_rk(rk, a, s);
}

static void ccm_ctr_xor(const uint8_t rk[176], const uint8_t nonce[13], const uint8_t *in, size_t len,
                        uint8_t *out)
{
  uint8_t s[16];
  for (size_t pos = 0, blk = 1; pos < len; pos += 16, blk++) {
    ccm_ctr_block(rk, nonce, (uint16_t)blk, s);
    size_t n = len - pos < 16 ? len - pos : 16;
    for (size_t i = 0; i < n; i++) out[pos + i] = (uint8_t)(in[pos + i] ^ s[i]);
  }
}

int gtmt_ccm_encrypt(const uint8_t key[16], const uint8_t nonce[13], const uint8_t *aad, size_t aad_len,
                     const uint8_t *pt, size_t len, uint8_t *ct, uint8_t *tag, size_t tag_len)
{
  if (!ccm_params_ok(aad_len, len, tag_len) || (len && (!pt || !ct)) || !tag || (aad_len && !aad)) {
    return GTMT_CRYPTO_ERR_PARAM;
  }
  uint8_t rk[176], mac[16], s0[16];
  aes_expand(key, rk);
  ccm_mac(rk, nonce, aad, aad_len, pt, len, tag_len, mac);
  ccm_ctr_xor(rk, nonce, pt, len, ct);      /* tinh MAC truoc: cho phep ct trung pt */
  ccm_ctr_block(rk, nonce, 0, s0);
  for (size_t i = 0; i < tag_len; i++) tag[i] = (uint8_t)(mac[i] ^ s0[i]);
  memset(rk, 0, sizeof(rk));
  return GTMT_CRYPTO_OK;
}

int gtmt_ccm_decrypt(const uint8_t key[16], const uint8_t nonce[13], const uint8_t *aad, size_t aad_len,
                     const uint8_t *ct, size_t len, const uint8_t *tag, size_t tag_len, uint8_t *pt)
{
  if (!ccm_params_ok(aad_len, len, tag_len) || (len && (!pt || !ct)) || !tag || (aad_len && !aad)) {
    return GTMT_CRYPTO_ERR_PARAM;
  }
  uint8_t rk[176], mac[16], s0[16];
  aes_expand(key, rk);
  ccm_ctr_xor(rk, nonce, ct, len, pt);
  ccm_mac(rk, nonce, aad, aad_len, pt, len, tag_len, mac);
  ccm_ctr_block(rk, nonce, 0, s0);
  uint8_t diff = 0;                          /* so sanh hang thoi gian */
  for (size_t i = 0; i < tag_len; i++) diff |= (uint8_t)(tag[i] ^ mac[i] ^ s0[i]);
  memset(rk, 0, sizeof(rk));
  if (diff) {
    if (len) memset(pt, 0, len);             /* khong lo ban ro khi xac thuc that bai */
    return GTMT_CRYPTO_ERR_AUTH;
  }
  return GTMT_CRYPTO_OK;
}

#else /* =========================== backend PSA Crypto =========================== */

static int psa_ready;

static psa_status_t psa_key(const uint8_t key[16], size_t tag_len, psa_key_id_t *id)
{
  if (!psa_ready) {
    if (psa_crypto_init() != PSA_SUCCESS) return PSA_ERROR_GENERIC_ERROR;
    psa_ready = 1;
  }
  psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_type(&a, PSA_KEY_TYPE_AES);
  psa_set_key_bits(&a, 128);
  psa_set_key_usage_flags(&a, PSA_KEY_USAGE_ENCRYPT | PSA_KEY_USAGE_DECRYPT);
  psa_set_key_algorithm(&a, PSA_ALG_AEAD_WITH_SHORTENED_TAG(PSA_ALG_CCM, tag_len));
  return psa_import_key(&a, key, 16, id);
}

int gtmt_ccm_encrypt(const uint8_t key[16], const uint8_t nonce[13], const uint8_t *aad, size_t aad_len,
                     const uint8_t *pt, size_t len, uint8_t *ct, uint8_t *tag, size_t tag_len)
{
  if (!ccm_params_ok(aad_len, len, tag_len) || len > 64) {
    return GTMT_CRYPTO_ERR_PARAM;     /* khung GTMT luon nho: dung bo dem tren stack */
  }
  psa_key_id_t id;
  if (psa_key(key, tag_len, &id) != PSA_SUCCESS) return GTMT_CRYPTO_ERR_PARAM;
  uint8_t buf[64 + 16];
  size_t out_len = 0;
  psa_status_t st = psa_aead_encrypt(id, PSA_ALG_AEAD_WITH_SHORTENED_TAG(PSA_ALG_CCM, tag_len),
                                     nonce, 13, aad, aad_len, pt, len, buf, sizeof(buf), &out_len);
  psa_destroy_key(id);
  if (st != PSA_SUCCESS || out_len != len + tag_len) return GTMT_CRYPTO_ERR_PARAM;
  memcpy(ct, buf, len);
  memcpy(tag, buf + len, tag_len);
  return GTMT_CRYPTO_OK;
}

int gtmt_ccm_decrypt(const uint8_t key[16], const uint8_t nonce[13], const uint8_t *aad, size_t aad_len,
                     const uint8_t *ct, size_t len, const uint8_t *tag, size_t tag_len, uint8_t *pt)
{
  if (!ccm_params_ok(aad_len, len, tag_len) || len > 64) {
    return GTMT_CRYPTO_ERR_PARAM;
  }
  psa_key_id_t id;
  if (psa_key(key, tag_len, &id) != PSA_SUCCESS) return GTMT_CRYPTO_ERR_PARAM;
  uint8_t buf[64 + 16];
  memcpy(buf, ct, len);
  memcpy(buf + len, tag, tag_len);
  size_t out_len = 0;
  psa_status_t st = psa_aead_decrypt(id, PSA_ALG_AEAD_WITH_SHORTENED_TAG(PSA_ALG_CCM, tag_len),
                                     nonce, 13, aad, aad_len, buf, len + tag_len, pt, len, &out_len);
  psa_destroy_key(id);
  if (st == PSA_ERROR_INVALID_SIGNATURE) {
    memset(pt, 0, len);
    return GTMT_CRYPTO_ERR_AUTH;
  }
  return st == PSA_SUCCESS ? GTMT_CRYPTO_OK : GTMT_CRYPTO_ERR_PARAM;
}

#endif /* GTMT_CRYPTO_PSA */

/* =========================== Khung bao mat =========================== */

static void put_be16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put_be32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}
static uint16_t get_be16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t get_be32(const uint8_t *p)
{
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static void make_nonce(const uint8_t hdr[GTMT_FRAME_HDR_LEN], uint8_t nonce[13])
{
  memcpy(nonce, hdr, GTMT_FRAME_HDR_LEN);   /* hdr | src | ctr */
  memcpy(nonce + 7, "GTMT", 4);
  nonce[11] = 0;
  nonce[12] = 0;
}

int gtmt_frame_seal(const uint8_t key[16], uint8_t type, uint16_t src, uint32_t ctr,
                    const uint8_t *pt, size_t len, uint8_t *out, size_t cap)
{
  if (!key || !out || (len && !pt) || type > 0x0F) return GTMT_CRYPTO_ERR_PARAM;
  if (cap < len + GTMT_FRAME_OVERHEAD) return GTMT_CRYPTO_ERR_LEN;
  uint8_t nonce[13];
  out[0] = (uint8_t)((GTMT_FRAME_VERSION << 4) | type);
  put_be16(&out[1], src);
  put_be32(&out[3], ctr);
  make_nonce(out, nonce);
  int r = gtmt_ccm_encrypt(key, nonce, out, GTMT_FRAME_HDR_LEN, pt, len,
                           out + GTMT_FRAME_HDR_LEN, out + GTMT_FRAME_HDR_LEN + len, GTMT_TAG_LEN);
  return r == GTMT_CRYPTO_OK ? (int)(len + GTMT_FRAME_OVERHEAD) : r;
}

int gtmt_frame_open(const uint8_t key[16], const uint8_t *in, size_t len,
                    gtmt_frame_info_t *info, uint8_t *pt, size_t cap)
{
  if (!key || !in || !info) return GTMT_CRYPTO_ERR_PARAM;
  if (len < GTMT_FRAME_OVERHEAD) return GTMT_CRYPTO_ERR_LEN;
  if ((in[0] >> 4) != GTMT_FRAME_VERSION) return GTMT_CRYPTO_ERR_VER;
  size_t n = len - GTMT_FRAME_OVERHEAD;
  if (cap < n || (n && !pt)) return GTMT_CRYPTO_ERR_LEN;
  uint8_t nonce[13];
  make_nonce(in, nonce);
  int r = gtmt_ccm_decrypt(key, nonce, in, GTMT_FRAME_HDR_LEN, in + GTMT_FRAME_HDR_LEN, n,
                           in + GTMT_FRAME_HDR_LEN + n, GTMT_TAG_LEN, pt);
  if (r != GTMT_CRYPTO_OK) return r;
  info->type = (uint8_t)(in[0] & 0x0F);
  info->src = get_be16(&in[1]);
  info->ctr = get_be32(&in[3]);
  return (int)n;
}

/* =========================== Chong phat lai =========================== */

void gtmt_replay_init(gtmt_replay_t *r)
{
  memset(r, 0, sizeof(*r));
}

int gtmt_replay_check(gtmt_replay_t *r, uint16_t src, uint32_t ctr)
{
  for (uint8_t i = 0; i < r->used; i++) {
    if (r->src[i] == src) {
      if (ctr <= r->last[i]) {
        r->rejected++;
        return GTMT_CRYPTO_ERR_REPLAY;
      }
      r->last[i] = ctr;
      return GTMT_CRYPTO_OK;
    }
  }
  uint8_t slot;
  if (r->used < GTMT_REPLAY_SLOTS) {
    slot = r->used++;
  } else {
    slot = r->next;                       /* bang day: thay lan luot (mang nho, hiem xay ra) */
    r->next = (uint8_t)((r->next + 1) % GTMT_REPLAY_SLOTS);
  }
  r->src[slot] = src;
  r->last[slot] = ctr;
  return GTMT_CRYPTO_OK;
}
