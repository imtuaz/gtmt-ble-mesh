/*
 * test_common.c - Kiem thu thu vien nen (gtmt_codec) va ma hoa (gtmt_crypto) tren PC.
 *
 * Build va chay: tests\run_tests.bat   (MinGW gcc)
 *
 *  1. AES-128: vector FIPS-197 (phu luc C.1)
 *  2. AES-CCM: vector RFC 3610 (packet vector #1)
 *  3. AES-CCM: doi chieu 2000 truong hop ngau nhien voi Windows CNG (BCrypt) - thu vien
 *     ma hoa cua he dieu hanh, doc lap voi code cua minh
 *  4. Khung bao mat: sua 1 bit bat ky -> bi phat hien; sai key; phat lai
 *  5. Nen: nen -> giai nen dung (sau luong tu hoa), bien, loi dau vao
 *  6. Bang so sanh kich thuoc / so doan Mesh (de dua vao bao cao)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <windows.h>
#include <bcrypt.h>

#include "gtmt_codec.h"
#include "gtmt_crypto.h"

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

static uint32_t rng_state = 12345;
static uint32_t rnd(void)
{
  rng_state ^= rng_state << 13;
  rng_state ^= rng_state >> 17;
  rng_state ^= rng_state << 5;
  return rng_state;
}

static void fill(uint8_t *p, size_t n)
{
  for (size_t i = 0; i < n; i++) p[i] = (uint8_t)rnd();
}

/* ============================ 1. AES ============================ */
static void test_aes(void)
{
  printf("[1] AES-128 FIPS-197\n");
  const uint8_t key[16] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                            0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f };
  const uint8_t pt[16] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
                           0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff };
  const uint8_t exp[16] = { 0x69, 0xc4, 0xe0, 0xd8, 0x6a, 0x7b, 0x04, 0x30,
                            0xd8, 0xcd, 0xb7, 0x80, 0x70, 0xb4, 0xc5, 0x5a };
  uint8_t out[16];
  gtmt_aes128_encrypt_block(key, pt, out);
  CHECK(memcmp(out, exp, 16) == 0, "AES-128 sai so voi FIPS-197");
}

/* ============================ 2. RFC 3610 ============================ */
static void test_rfc3610(void)
{
  printf("[2] AES-CCM RFC 3610 packet vector #1\n");
  const uint8_t key[16] = { 0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7,
                            0xC8, 0xC9, 0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0xCF };
  const uint8_t nonce[13] = { 0x00, 0x00, 0x00, 0x03, 0x02, 0x01, 0x00,
                              0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5 };
  uint8_t aad[8], pt[23];
  for (int i = 0; i < 8; i++) aad[i] = (uint8_t)i;
  for (int i = 0; i < 23; i++) pt[i] = (uint8_t)(8 + i);
  const uint8_t exp_ct[23] = { 0x58, 0x8C, 0x97, 0x9A, 0x61, 0xC6, 0x63, 0xD2, 0xF0, 0x66, 0xD0, 0xC2,
                               0xC0, 0xF9, 0x89, 0x80, 0x6D, 0x5F, 0x6B, 0x61, 0xDA, 0xC3, 0x84 };
  const uint8_t exp_tag[8] = { 0x17, 0xE8, 0xD1, 0x2C, 0xFD, 0xF9, 0x26, 0xE0 };
  uint8_t ct[23], tag[8], back[23];
  CHECK(gtmt_ccm_encrypt(key, nonce, aad, 8, pt, 23, ct, tag, 8) == GTMT_CRYPTO_OK, "encrypt loi");
  CHECK(memcmp(ct, exp_ct, 23) == 0, "ciphertext sai so voi RFC 3610");
  CHECK(memcmp(tag, exp_tag, 8) == 0, "tag sai so voi RFC 3610");
  CHECK(gtmt_ccm_decrypt(key, nonce, aad, 8, ct, 23, tag, 8, back) == GTMT_CRYPTO_OK, "decrypt loi");
  CHECK(memcmp(back, pt, 23) == 0, "giai ma khong ra ban ro");
}

/* ============================ 3. Doi chieu Windows CNG ============================ */
static int cng_ccm_encrypt(const uint8_t *key, const uint8_t *nonce, const uint8_t *aad, ULONG aad_len,
                           const uint8_t *pt, ULONG len, uint8_t *ct, uint8_t *tag, ULONG tag_len)
{
  BCRYPT_ALG_HANDLE alg = NULL;
  BCRYPT_KEY_HANDLE hkey = NULL;
  NTSTATUS st;
  int ok = 0;
  if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, NULL, 0) != 0) return 0;
  st = BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_CCM,
                         sizeof(BCRYPT_CHAIN_MODE_CCM), 0);
  if (st == 0) st = BCryptGenerateSymmetricKey(alg, &hkey, NULL, 0, (PUCHAR)key, 16, 0);
  if (st == 0) {
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = (PUCHAR)nonce;
    info.cbNonce = 13;
    info.pbAuthData = (PUCHAR)aad;
    info.cbAuthData = aad_len;
    info.pbTag = tag;
    info.cbTag = tag_len;
    ULONG out = 0;
    st = BCryptEncrypt(hkey, (PUCHAR)pt, len, &info, NULL, 0, ct, len, &out, 0);
    ok = (st == 0 && out == len);
  }
  if (hkey) BCryptDestroyKey(hkey);
  BCryptCloseAlgorithmProvider(alg, 0);
  return ok;
}

static void test_vs_cng(void)
{
  printf("[3] AES-CCM doi chieu Windows CNG (2000 truong hop ngau nhien)\n");
  int compared = 0, skipped = 0;
  for (int t = 0; t < 2000; t++) {
    uint8_t key[16], nonce[13], aad[48], pt[80], ct1[80], ct2[80], tag1[16], tag2[16];
    size_t len = 1 + rnd() % 80, aad_len = rnd() % 48, tag_len = 4 + 2 * (rnd() % 7);
    fill(key, 16);
    fill(nonce, 13);
    fill(aad, aad_len);
    fill(pt, len);
    CHECK(gtmt_ccm_encrypt(key, nonce, aad, aad_len, pt, len, ct1, tag1, tag_len) == GTMT_CRYPTO_OK,
          "encrypt loi t=%d", t);
    if (!cng_ccm_encrypt(key, nonce, aad_len ? aad : NULL, (ULONG)aad_len, pt, (ULONG)len, ct2, tag2,
                         (ULONG)tag_len)) {
      skipped++;
      continue;
    }
    compared++;
    CHECK(memcmp(ct1, ct2, len) == 0 && memcmp(tag1, tag2, tag_len) == 0,
          "khac CNG: len=%u aad=%u tag=%u", (unsigned)len, (unsigned)aad_len, (unsigned)tag_len);
    uint8_t back[80];
    CHECK(gtmt_ccm_decrypt(key, nonce, aad, aad_len, ct1, len, tag1, tag_len, back) == GTMT_CRYPTO_OK
            && memcmp(back, pt, len) == 0,
          "giai ma lai loi t=%d", t);
  }
  printf("    so sanh %d, CNG bo qua %d\n", compared, skipped);
  CHECK(compared > 1900, "CNG khong chay duoc (%d)", compared);
}

/* ============================ 4. Khung bao mat ============================ */
static void test_frame(void)
{
  printf("[4] Khung bao mat: sua goi, sai key, phat lai\n");
  uint8_t key[16], key2[16], pt[20], frame[64], out[32];
  fill(key, 16);
  fill(key2, 16);
  fill(pt, sizeof(pt));
  int n = gtmt_frame_seal(key, GTMT_FT_ADV_SAMPLE, 0x1A2B, gtmt_make_ctr(3, 42), pt, sizeof(pt), frame,
                          sizeof(frame));
  CHECK(n == (int)sizeof(pt) + GTMT_FRAME_OVERHEAD, "do dai khung sai: %d", n);

  gtmt_frame_info_t info;
  int m = gtmt_frame_open(key, frame, (size_t)n, &info, out, sizeof(out));
  CHECK(m == (int)sizeof(pt) && memcmp(out, pt, sizeof(pt)) == 0, "mo khung loi: %d", m);
  CHECK(info.type == GTMT_FT_ADV_SAMPLE && info.src == 0x1A2B && info.ctr == ((3u << 20) | 42),
        "thong tin khung sai");

  /* ban ma khong de lo ban ro: khong con chuoi byte nao cua pt nam nguyen trong khung */
  CHECK(memcmp(frame + GTMT_FRAME_HDR_LEN, pt, sizeof(pt)) != 0, "ciphertext trung ban ro");

  /* Lat tung bit cua khung -> phai bi tu choi (header thuoc AAD nen cung duoc bao ve) */
  int detected = 0, total = 0;
  for (int i = 0; i < n; i++) {
    for (int b = 0; b < 8; b++) {
      uint8_t bad[64];
      memcpy(bad, frame, (size_t)n);
      bad[i] ^= (uint8_t)(1u << b);
      int r = gtmt_frame_open(key, bad, (size_t)n, &info, out, sizeof(out));
      total++;
      if (r == GTMT_CRYPTO_ERR_AUTH || r == GTMT_CRYPTO_ERR_VER) detected++;
    }
  }
  CHECK(detected == total, "chi phat hien %d/%d bit bi sua", detected, total);
  printf("    phat hien %d/%d lan sua 1 bit\n", detected, total);

  CHECK(gtmt_frame_open(key2, frame, (size_t)n, &info, out, sizeof(out)) == GTMT_CRYPTO_ERR_AUTH,
        "sai key ma van mo duoc");
  CHECK(gtmt_frame_open(key, frame, 5, &info, out, sizeof(out)) == GTMT_CRYPTO_ERR_LEN, "khung cut");
  CHECK(gtmt_frame_open(key, frame, (size_t)n, &info, out, 4) == GTMT_CRYPTO_ERR_LEN, "bo dem nho");

  /* Chong phat lai */
  gtmt_replay_t rp;
  gtmt_replay_init(&rp);
  CHECK(gtmt_replay_check(&rp, 1, 100) == GTMT_CRYPTO_OK, "goi dau bi tu choi");
  CHECK(gtmt_replay_check(&rp, 1, 101) == GTMT_CRYPTO_OK, "goi moi bi tu choi");
  CHECK(gtmt_replay_check(&rp, 1, 101) == GTMT_CRYPTO_ERR_REPLAY, "phat lai khong bi chan");
  CHECK(gtmt_replay_check(&rp, 1, 50) == GTMT_CRYPTO_ERR_REPLAY, "goi cu khong bi chan");
  CHECK(gtmt_replay_check(&rp, 2, 5) == GTMT_CRYPTO_OK, "nguon khac bi anh huong");
  CHECK(gtmt_replay_check(&rp, 1, gtmt_make_ctr(4, 0)) == GTMT_CRYPTO_OK, "sau khoi dong lai bi chan");
  CHECK(rp.rejected == 2, "dem tu choi sai: %u", (unsigned)rp.rejected);
}

/* ============================ 5. Nen ============================ */
static gtmt_sample_t walk(gtmt_sample_t prev, int big)
{
  gtmt_sample_t s = prev;
  int step = big ? 400 : 12;   /* x100: 0.12 do / 4 do */
  s.t1 = (int16_t)(s.t1 + (int)(rnd() % (2 * step + 1)) - step);
  s.t2 = (int16_t)(s.t2 + (int)(rnd() % (2 * step + 1)) - step);
  int h1 = (int)s.h1 + (int)(rnd() % (2 * step + 1)) - step;
  int h2 = (int)s.h2 + (int)(rnd() % (2 * step + 1)) - step;
  s.h1 = (uint16_t)(h1 < 0 ? 0 : h1 > 10000 ? 10000 : h1);
  s.h2 = (uint16_t)(h2 < 0 ? 0 : h2 > 10000 ? 10000 : h2);
  if (s.t1 < -4000) s.t1 = -4000;
  if (s.t2 < -4000) s.t2 = -4000;
  if (s.t1 > 12500) s.t1 = 12500;
  if (s.t2 > 12500) s.t2 = 12500;
  return s;
}

static int same(const gtmt_sample_t *a, const gtmt_sample_t *b)
{
  return a->status == b->status && a->t1 == b->t1 && a->h1 == b->h1 && a->t2 == b->t2 && a->h2 == b->h2;
}

static void test_codec(void)
{
  printf("[5] Nen du lieu\n");
  int rounds = 0;
  for (int t = 0; t < 5000; t++) {
    uint8_t n = (uint8_t)(1 + rnd() % 8);
    gtmt_sample_t s[8], q[8], d[8];
    s[0].t1 = (int16_t)(2000 + rnd() % 1500);
    s[0].h1 = (uint16_t)(4000 + rnd() % 4000);
    s[0].t2 = (int16_t)(s[0].t1 + 50);
    s[0].h2 = (uint16_t)(s[0].h1 + 100);
    s[0].status = (uint8_t)(rnd() % 4);
    for (int i = 1; i < n; i++) {
      s[i] = walk(s[i - 1], rnd() % 10 == 0);   /* 10% buoc nhay lon -> kiem tra ma thoat */
      if (rnd() % 8 == 0) s[i].status = (uint8_t)(rnd() % 4);
    }
    uint8_t buf[GTMT_CODEC_MAX_SIZE(8)];
    uint16_t seq0 = (uint16_t)rnd(), seq1 = 0;
    size_t len = gtmt_codec_encode(s, n, seq0, buf, sizeof(buf));
    CHECK(len > 0 && len <= GTMT_CODEC_MAX_SIZE(n), "nen loi len=%u n=%u", (unsigned)len, n);
    int m = gtmt_codec_decode(buf, len, d, 8, &seq1);
    CHECK(m == n && seq1 == seq0, "giai nen loi m=%d n=%u", m, n);
    for (int i = 0; i < n && m == n; i++) {
      q[i] = s[i];
      gtmt_codec_quantize(&q[i]);
      CHECK(same(&q[i], &d[i]), "mau %d khac: T1 %d/%d H1 %u/%u T2 %d/%d", i, q[i].t1, d[i].t1, q[i].h1,
            d[i].h1, q[i].t2, d[i].t2);
      if (s[i].status & GTMT_ST_S1_OK) {
        CHECK(abs(s[i].t1 - d[i].t1) <= 5 && abs((int)s[i].h1 - (int)d[i].h1) <= 5, "sai so luong tu > 0.05");
      }
    }
    rounds++;
  }
  printf("    %d lan nen/giai nen ngau nhien\n", rounds);

  /* Bien: -40 do, 125 do, 0 % va 100 % */
  gtmt_sample_t e[4] = {
    { -4000, 0, 12500, 10000, 3 },
    { 12500, 10000, -4000, 0, 3 },
    { -1234, 5555, 3333, 1, 3 },
    { -1235, 5556, 3334, 9999, 3 },
  };
  gtmt_sample_t d[4];
  uint8_t buf[64];
  size_t len = gtmt_codec_encode(e, 4, 65535, buf, sizeof(buf));
  CHECK(gtmt_codec_decode(buf, len, d, 4, NULL) == 4, "bien: giai nen loi");
  CHECK(d[0].t1 == -4000 && d[0].t2 == 12500 && d[0].h2 == 10000 && d[1].t1 == 12500, "bien: gia tri sai");
  CHECK(d[2].t1 == -1230 && d[3].t1 == -1240, "lam tron so am sai: %d %d", d[2].t1, d[3].t1);

  /* Loi dau vao */
  CHECK(gtmt_codec_encode(e, 0, 0, buf, sizeof(buf)) == 0, "n=0 phai loi");
  CHECK(gtmt_codec_encode(e, 9, 0, buf, sizeof(buf)) == 0, "n=9 phai loi");
  CHECK(gtmt_codec_encode(e, 4, 0, buf, 5) == 0, "bo dem nho phai loi");
  CHECK(gtmt_codec_decode(buf, 2, d, 4, NULL) == -2, "du lieu cut phai loi");
  CHECK(gtmt_codec_decode(buf, len - 2, d, 4, NULL) == -2, "du lieu cut (giua) phai loi");
  CHECK(gtmt_codec_decode(buf, len, d, 2, NULL) == -3, "bo dem dich nho phai loi");
  uint8_t badver = buf[0];
  buf[0] = (uint8_t)(buf[0] ^ 0xC0);
  CHECK(gtmt_codec_decode(buf, len, d, 4, NULL) == -1, "sai phien ban phai loi");
  buf[0] = badver;

  /* Du lieu rac ngau nhien: khong duoc treo / ghi tran */
  for (int t = 0; t < 20000; t++) {
    uint8_t junk[40];
    fill(junk, sizeof(junk));
    gtmt_sample_t out[8];
    int r = gtmt_codec_decode(junk, 1 + rnd() % 40, out, 8, NULL);
    CHECK(r >= -4 && r <= 8, "rac: ket qua la %d", r);
  }
}

/* ============================ 6. Bang so sanh ============================ */
/* So doan Mesh: tin nhan khong phan doan cho toi da 11 byte (opcode + tham so);
 * phan doan: moi doan 12 byte cua upper transport PDU (= tham so + opcode 3 + TransMIC 4). */
static unsigned mesh_segments(unsigned params)
{
  unsigned access = 3 + params;
  if (access <= 11) return 1;
  return (access + 4 + 11) / 12;
}

static void report_sizes(void)
{
  printf("[6] Kich thuoc va so doan Mesh moi mau (mo phong 200 lo, nhiet do trong nha)\n");
  printf("    N | tho B/mau | nen B/mau | ti le | +ma hoa B/tin | doan/tin | doan/mau (tho, 1 mau/tin = %u)\n",
         mesh_segments(GTMT_RAW_SIZE(1) + GTMT_FRAME_OVERHEAD));
  for (uint8_t n = 1; n <= 8; n++) {
    unsigned total = 0, frames = 0, segs = 0;
    gtmt_sample_t s = { 2650, 6500, 2700, 6300, 3 };
    for (int b = 0; b < 200; b++) {
      gtmt_sample_t batch[8];
      for (int i = 0; i < n; i++) {
        s = walk(s, 0);
        batch[i] = s;
      }
      uint8_t buf[GTMT_CODEC_MAX_SIZE(8)];
      size_t len = gtmt_codec_encode(batch, n, (uint16_t)b, buf, sizeof(buf));
      total += (unsigned)len;
      frames++;
      segs += mesh_segments((unsigned)len + GTMT_FRAME_OVERHEAD);
    }
    double per = (double)total / (frames * n);
    printf("    %u |    %5.2f  |   %5.2f   | %4.1fx |     %5.1f      |  %4.2f    |  %4.2f\n", n,
           GTMT_RAW_SIZE(n) / (double)n, per, (GTMT_RAW_SIZE(n) / (double)n) / per,
           (double)total / frames + GTMT_FRAME_OVERHEAD, (double)segs / frames, (double)segs / (frames * n));
  }
}

int main(void)
{
  test_aes();
  test_rfc3610();
  test_vs_cng();
  test_frame();
  test_codec();
  report_sizes();
  printf("\nKET QUA: %d dat, %d loi\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
