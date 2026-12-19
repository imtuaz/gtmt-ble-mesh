/*
 * gtmt_mesh.h - Giao thuc Cau 3 (BLE Mesh) dung chung cho sensor_adv, mesh_node,
 * mesh_provisioner va app PC. Sua o day thi copy sang moi project (xem README Cau 3).
 *
 * Duong di du lieu:
 *   Sensor (adv v2, AES-CCM L1) --BLE adv--> CLIENT --Mesh 0xC010--> RELAY --0xC011--> SERVER
 *   --UART--> PC.  Khi khong co Relay: Client gui thang 0xC011.
 *   SERVER --ACK 0xC013--> CLIENT (do RTT).   PC --UART--> SERVER --CTRL 0xC012--> moi node.
 */
#ifndef GTMT_MESH_H
#define GTMT_MESH_H

#include <stdint.h>
#include "gtmt_codec.h"

/* ---------------- Vendor model (giu nhu Lab 6) ---------------- */
#define GTMT_VENDOR_ID        0x1221
#define GTMT_MODEL_ID         0x2222

/* ---------------- Opcode vendor ---------------- */
#define GTMT_OP_DATA          0x01   /* Client -> (Relay) -> Server : khung L3 da ma hoa  */
#define GTMT_OP_ACK           0x02   /* Server -> Client            : [ctr:4]             */
#define GTMT_OP_STATS         0x03   /* node -> (Relay) -> Server   : gtmt_stats_t        */
#define GTMT_OP_CTRL          0x04   /* Server -> moi node          : gtmt_ctrl_t         */

/* ---------------- Dia chi nhom (Provisioner dang ky ca 4 cho moi node) ---------------- */
#define GTMT_GRP_TO_RELAY     0xC010
#define GTMT_GRP_TO_SERVER    0xC011
#define GTMT_GRP_CTRL         0xC012
#define GTMT_GRP_ACK          0xC013

/* ---------------- Vai tro cua mesh_node (chon bang nut, luu NVM) ---------------- */
enum {
  GTMT_ROLE_NONE          = 0,
  GTMT_ROLE_CLIENT_DIRECT = 1,   /* Client gui thang Server (3 board)  */
  GTMT_ROLE_CLIENT_RELAY  = 2,   /* Client gui qua Relay   (4 board)   */
  GTMT_ROLE_RELAY         = 3,
  GTMT_ROLE_SERVER        = 4,
  GTMT_ROLE_COUNT         = 5
};

/* ---------------- Goi quang ba v2 (Sensor -> Client) ----------------
 * AD Manufacturer Specific (0xFF), company 0xFFFF:
 *   [ver = 2][ khung L1: hdr(1) src(2) ctr(4) | ciphertext(9) | MIC(4) ]
 * Ban ro 9 byte = 1 mau (gtmt_sample_t): T1 H1 T2 H2 (LE, x100) + status
 * ctr = (boot_count << 20) | so thu tu phep do  -> Client dung ctr lam seq cua mau. */
#define GTMT_COMPANY_ID       0xFFFF
#define GTMT_ADV_VER_PLAIN    1      /* Cau 1: ban ro */
#define GTMT_ADV_VER_SECURE   2      /* Cau 3: AES-CCM */
#define GTMT_SAMPLE_WIRE      9

static inline void gtmt_sample_pack(const gtmt_sample_t *s, uint8_t *p)
{
  p[0] = (uint8_t)s->t1; p[1] = (uint8_t)((uint16_t)s->t1 >> 8);
  p[2] = (uint8_t)s->h1; p[3] = (uint8_t)(s->h1 >> 8);
  p[4] = (uint8_t)s->t2; p[5] = (uint8_t)((uint16_t)s->t2 >> 8);
  p[6] = (uint8_t)s->h2; p[7] = (uint8_t)(s->h2 >> 8);
  p[8] = s->status;
}

static inline void gtmt_sample_unpack(const uint8_t *p, gtmt_sample_t *s)
{
  s->t1 = (int16_t)(p[0] | (p[1] << 8));
  s->h1 = (uint16_t)(p[2] | (p[3] << 8));
  s->t2 = (int16_t)(p[4] | (p[5] << 8));
  s->h2 = (uint16_t)(p[6] | (p[7] << 8));
  s->status = p[8];
}

/* ---------------- DATA (ban ro truoc khi ma hoa L3) ----------------
 *   [sensor_src:2][first_ctr:4][ codec: N mau nen ]
 * Cac mau trong 1 lo co ctr LIEN TIEP: mau i co ctr = first_ctr + i. */
#define GTMT_DATA_HDR         6
#define GTMT_DATA_PT_MAX      (GTMT_DATA_HDR + GTMT_CODEC_MAX_SIZE(GTMT_CODEC_MAX_SAMPLES))
#define GTMT_BATCH_MAX        GTMT_CODEC_MAX_SAMPLES

/* ---------------- STATS (ban ro, khong bi mat) ----------------
 *   [origin:2][role:1][batch_n:1][c0..c7: 8 x u32 LE]  = 36 byte
 *   CLIENT : c0 adv hop le, c1 adv sai MIC, c2 adv phat lai, c3 DATA da gui, c4 ACK nhan,
 *            c5 RTT min ms, c6 RTT TB ms, c7 RTT max ms
 *   RELAY  : c0 tin nhan, c1 da chuyen tiep, c2 chuyen tiep loi
 *   SERVER : c0 DATA nhan, c1 DATA trung, c2 ACK da gui, c3 STATS nhan */
#define GTMT_STATS_N          8
#define GTMT_STATS_WIRE       (4 + 4 * GTMT_STATS_N)

typedef struct {
  uint16_t origin;
  uint8_t  role;
  uint8_t  batch_n;
  uint32_t c[GTMT_STATS_N];
} gtmt_stats_t;

static inline void gtmt_u32_put(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static inline uint32_t gtmt_u32_get(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline void gtmt_stats_pack(const gtmt_stats_t *s, uint8_t *p)
{
  p[0] = (uint8_t)s->origin; p[1] = (uint8_t)(s->origin >> 8);
  p[2] = s->role; p[3] = s->batch_n;
  for (int i = 0; i < GTMT_STATS_N; i++) {
    gtmt_u32_put(&p[4 + 4 * i], s->c[i]);
  }
}
static inline void gtmt_stats_unpack(const uint8_t *p, gtmt_stats_t *s)
{
  s->origin = (uint16_t)(p[0] | (p[1] << 8));
  s->role = p[2]; s->batch_n = p[3];
  for (int i = 0; i < GTMT_STATS_N; i++) {
    s->c[i] = gtmt_u32_get(&p[4 + 4 * i]);
  }
}

/* ---------------- CTRL (PC -> Server -> moi node) ----------------
 *   [batch_n:1 (1..8, 0 = giu nguyen)][nettx:1 (0..7 so lan phat lai, 0xFF = giu nguyen)]
 *   [flags:1 bit0 = reset bo dem] */
#define GTMT_CTRL_WIRE        3
#define GTMT_CTRL_KEEP        0xFF
#define GTMT_CTRL_RESET_CNT   0x01

/* ---------------- Lenh UART moi (Server <-> PC), them vao gtmt_proto.h ----------------
 *   0x20 MESH_DATA  MCU->PC : [mesh_src:2][rssi:1][khung L3 nguyen ven]
 *   0x21 MESH_STATS MCU->PC : gtmt_stats_t da pack (36 byte)
 *   0x22 MESH_CTRL  PC->MCU : gtmt_ctrl (3 byte), MCU tra ACK
 *   0x23 MESH_INFO  MCU->PC : [role:1][addr:2][provisioned:1] (tra loi PING cua PC) */
#define CMD_MESH_DATA         0x20
#define CMD_MESH_STATS        0x21
#define CMD_MESH_CTRL         0x22
#define CMD_MESH_INFO         0x23

#endif /* GTMT_MESH_H */
