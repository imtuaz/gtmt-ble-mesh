/*
 * mesh.c - Xu ly du lieu Cau 3 tren PC.
 *
 * CMD_MESH_DATA = [mesh_src:2][flags:1][khung L3]
 *   khung L3 (gtmt_crypto) giai ma bang khoa l3_key -> [sensor_src:2][first_ctr:4][codec]
 *   -> N mau, mau i co ctr = first_ctr + i  (boot = ctr >> 20, seq = ctr & 0xFFFFF)
 *   -> moi mau luu thanh 1 ban ghi Cau 1 voi device_id "MESH-xxxx" (xxxx = ma cam bien)
 *      => uploader + Supabase + dashboard dung lai nguyen ven.
 *
 * Thong ke:
 *   - Mat goi Mesh (PDR): theo ctr cua khung L3 cua tung Client (tang 1 moi lo).
 *   - Mat mau dau cuoi : theo ctr cua mau (lo ho giua cac lo, tinh ca goi quang ba bi mat).
 *   - Do tre (RTT)    : Client do tu ACK cua Server, gui len qua STATS.
 *   - Nen             : byte that su gui / byte neu gui tho (GTMT_RAW_SIZE + khung).
 */
#define _CRT_SECURE_NO_WARNINGS
#include "mesh.h"
#include "db.h"
#include "util.h"
#include "gtmt_proto.h"
#include "gtmt_mesh.h"
#include "gtmt_codec.h"
#include "gtmt_crypto.h"

#include <windows.h>
#include <stdio.h>
#include <string.h>

#define MAX_NODES 8

typedef struct {
  int          used;
  gtmt_stats_t s;
  uint64_t     at_ms;
} node_stats_t;

static CRITICAL_SECTION cs;
static int       ready, have_key, live = 1;
static uint8_t   key[16];
static sqlite3  *db;
static FILE     *csv;
static gtmt_replay_t replay;

/* bo dem phia PC */
static uint32_t  frames, auth_fail, replays, decode_err, samples;
static uint32_t  mesh_lost, sample_lost, via_relay, direct;
static uint64_t  bytes_sent, bytes_raw;
static uint16_t  last_client;
static uint32_t  last_frame_ctr;
static int       have_frame_ctr;
static uint32_t  last_sample_ctr;
static int       have_sample_ctr;
static node_stats_t nodes[MAX_NODES];
static uint8_t   srv_role;
static uint16_t  srv_addr;
static uint8_t   srv_prov;

static int hexval(char c)
{
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

int mesh_init(sqlite3 *d, const char *key_hex, const char *csv_path)
{
  InitializeCriticalSection(&cs);
  db = d;
  gtmt_replay_init(&replay);
  ready = 1;
  have_key = 0;
  if (key_hex && strlen(key_hex) == 32) {
    have_key = 1;
    for (int i = 0; i < 16; i++) {
      int h = hexval(key_hex[2 * i]), l = hexval(key_hex[2 * i + 1]);
      if (h < 0 || l < 0) {
        have_key = 0;
        break;
      }
      key[i] = (uint8_t)(h * 16 + l);
    }
  }
  if (!have_key) {
    log_msg("WARN", "Chua co l3_key hop le trong config.ini -> khong giai ma duoc du lieu Mesh");
  }
  if (csv_path && csv_path[0]) {
    csv = fopen(csv_path, "a");
    if (csv) {
      fseek(csv, 0, SEEK_END);
      if (ftell(csv) == 0) {
        fprintf(csv, "ts_utc,client,frame_ctr,sensor,first_seq,n,frame_bytes,raw_bytes,"
                     "via_relay,mesh_lost,sample_lost\n");
      }
    }
  }
  return have_key ? 0 : -1;
}

void mesh_set_live(int on) { live = on; }

static uint8_t to_status(uint8_t st, uint8_t bit) { return (st & bit) ? SENS_OK : SENS_NO_RESPONSE; }

void mesh_on_data(const uint8_t *p, size_t len)
{
  if (!ready || len < 3 + GTMT_FRAME_OVERHEAD) {
    return;
  }
  uint16_t mesh_src = (uint16_t)(p[0] | (p[1] << 8));
  uint8_t  flags = p[2];
  const uint8_t *f = p + 3;
  size_t flen = len - 3;

  EnterCriticalSection(&cs);
  frames++;
  if (!have_key) {
    LeaveCriticalSection(&cs);
    return;
  }
  gtmt_frame_info_t info;
  uint8_t pt[GTMT_DATA_PT_MAX];
  int n = gtmt_frame_open(key, f, flen, &info, pt, sizeof(pt));
  if (n < 0) {
    auth_fail++;
    LeaveCriticalSection(&cs);
    log_msg("WARN", "Khung Mesh sai MIC / sai khoa (loi %d) - bo qua", n);
    return;
  }
  if (gtmt_replay_check(&replay, info.src, info.ctr) != GTMT_CRYPTO_OK) {
    replays++;
    LeaveCriticalSection(&cs);
    log_msg("WARN", "Khung Mesh phat lai (client %04X ctr %08lX) - bo qua", info.src,
            (unsigned long)info.ctr);
    return;
  }
  if (info.type != GTMT_FT_MESH_BATCH || n < GTMT_DATA_HDR + 3) {
    decode_err++;
    LeaveCriticalSection(&cs);
    return;
  }

  /* Mat goi Mesh: ctr khung cua cung client trong cung lan khoi dong tang 1 moi lo */
  uint32_t lost_now = 0;
  if (have_frame_ctr && info.src == last_client && (info.ctr >> 20) == (last_frame_ctr >> 20)
      && info.ctr > last_frame_ctr + 1) {
    lost_now = info.ctr - last_frame_ctr - 1;
    mesh_lost += lost_now;
  }
  have_frame_ctr = 1;
  last_client = info.src;
  last_frame_ctr = info.ctr;
  if (flags & 1) {
    direct++;
  } else {
    via_relay++;
  }

  uint16_t sensor = (uint16_t)(pt[0] | (pt[1] << 8));
  uint32_t first = gtmt_u32_get(&pt[2]);
  gtmt_sample_t s[GTMT_CODEC_MAX_SAMPLES];
  uint16_t fseq = 0;
  int k = gtmt_codec_decode(&pt[GTMT_DATA_HDR], (size_t)n - GTMT_DATA_HDR, s,
                            GTMT_CODEC_MAX_SAMPLES, &fseq);
  if (k <= 0) {
    decode_err++;
    LeaveCriticalSection(&cs);
    log_msg("WARN", "Giai nen loi %d", k);
    return;
  }

  /* Mat mau dau cuoi (goi quang ba bi mat hoac lo bi mat) */
  uint32_t slost_now = 0;
  if (have_sample_ctr && (first >> 20) == (last_sample_ctr >> 20) && first > last_sample_ctr + 1) {
    slost_now = first - last_sample_ctr - 1;
    sample_lost += slost_now;
  }
  have_sample_ctr = 1;
  last_sample_ctr = first + (uint32_t)k - 1;
  samples += (uint32_t)k;
  bytes_sent += flen;
  bytes_raw += GTMT_RAW_SIZE(k) + 6 + GTMT_FRAME_OVERHEAD;   /* neu gui tho cung khung */
  LeaveCriticalSection(&cs);

  char dev[20];
  snprintf(dev, sizeof(dev), "MESH-%04X", sensor);
  char ts[40];
  iso_utc_now(ts, sizeof(ts), 0);
  for (int i = 0; i < k; i++) {
    gtmt_data_t d;
    memset(&d, 0, sizeof(d));
    uint32_t c = first + (uint32_t)i;
    d.boot_count = c >> 20;
    d.meas_seq = c & 0xFFFFF;
    d.si_status = to_status(s[i].status, GTMT_ST_S1_OK);
    d.si_t = s[i].t1;
    d.si_rh = s[i].h1;
    d.dht_status = to_status(s[i].status, GTMT_ST_S2_OK);
    d.dht_t = s[i].t2;
    d.dht_rh = s[i].h2;
    db_insert_data(db, dev, &d, ts);
  }
  if (csv) {
    fprintf(csv, "%s,%04X,%lu,%04X,%lu,%d,%u,%u,%d,%lu,%lu\n", ts, info.src,
            (unsigned long)(info.ctr & 0xFFFFF), sensor, (unsigned long)(first & 0xFFFFF), k,
            (unsigned)flen, (unsigned)(GTMT_RAW_SIZE(k) + 6 + GTMT_FRAME_OVERHEAD),
            (flags & 1) ? 0 : 1, (unsigned long)lost_now, (unsigned long)slost_now);
    fflush(csv);
  }
  if (live) {
    char lt[40];
    local_time_str(lt, sizeof(lt));
    con_lock();
    printf("[%s] MESH lo %d mau tu cam bien %04X qua client %04X (%u byte%s)\n", lt + 11, k,
           sensor, info.src, (unsigned)flen, (flags & 1) ? ", truc tiep" : "");
    const gtmt_sample_t *L = &s[k - 1];
    printf("      moi nhat #%lu  HTU21 ", (unsigned long)(last_sample_ctr & 0xFFFFF));
    if (L->status & GTMT_ST_S1_OK) {
      printf("T=%6.2f C RH=%6.2f %%", L->t1 / 100.0, L->h1 / 100.0);
    } else {
      printf("LOI                    ");
    }
    printf("  DHT22 ");
    if (L->status & GTMT_ST_S2_OK) {
      printf("T=%6.2f C RH=%6.2f %%\n", L->t2 / 100.0, L->h2 / 100.0);
    } else {
      printf("LOI\n");
    }
    if (lost_now || slost_now) {
      printf("      !! mat %lu lo Mesh, %lu mau\n", (unsigned long)lost_now, (unsigned long)slost_now);
    }
    fflush(stdout);
    con_unlock();
  }
  (void)mesh_src;
}

void mesh_on_stats(const uint8_t *p, size_t len)
{
  if (!ready || len != GTMT_STATS_WIRE) {
    return;
  }
  gtmt_stats_t s;
  gtmt_stats_unpack(p, &s);
  EnterCriticalSection(&cs);
  int slot = -1;
  for (int i = 0; i < MAX_NODES; i++) {
    if (nodes[i].used && nodes[i].s.origin == s.origin) {
      slot = i;
      break;
    }
    if (!nodes[i].used && slot < 0) {
      slot = i;
    }
  }
  if (slot >= 0) {
    nodes[slot].used = 1;
    nodes[slot].s = s;
    nodes[slot].at_ms = now_ms();
  }
  LeaveCriticalSection(&cs);
}

void mesh_on_info(const uint8_t *p, size_t len)
{
  if (len >= 4) {
    srv_role = p[0];
    srv_addr = (uint16_t)(p[1] | (p[2] << 8));
    srv_prov = p[3];
  }
}

void mesh_reset_local(void)
{
  EnterCriticalSection(&cs);
  frames = auth_fail = replays = decode_err = samples = 0;
  mesh_lost = sample_lost = via_relay = direct = 0;
  bytes_sent = bytes_raw = 0;
  have_frame_ctr = have_sample_ctr = 0;
  memset(nodes, 0, sizeof(nodes));
  LeaveCriticalSection(&cs);
}

static const char *role_name(uint8_t r)
{
  switch (r) {
    case GTMT_ROLE_CLIENT_DIRECT: return "CLIENT (truc tiep)";
    case GTMT_ROLE_CLIENT_RELAY:  return "CLIENT (qua Relay)";
    case GTMT_ROLE_RELAY:         return "RELAY";
    case GTMT_ROLE_SERVER:        return "SERVER";
    default:                      return "?";
  }
}

void mesh_print_status(void)
{
  EnterCriticalSection(&cs);
  /* Duong di lay theo vai tro Client tu bao (co nonrelayed cua Mesh chi = 1 khi TTL = 0,
   * khong cho biet du lieu co qua node Relay hay khong) */
  const char *path = "(chua co STATS tu Client)";
  for (int i = 0; i < MAX_NODES; i++) {
    if (nodes[i].used && nodes[i].s.role == GTMT_ROLE_CLIENT_DIRECT) {
      path = "Client -> Server (truc tiep, 1 chang Mesh)";
    } else if (nodes[i].used && nodes[i].s.role == GTMT_ROLE_CLIENT_RELAY) {
      path = "Client -> Relay -> Server (2 chang Mesh)";
    }
  }
  uint32_t lo_ok = frames - auth_fail - replays - decode_err;
  double pdr = (lo_ok + mesh_lost) ? 100.0 * lo_ok / (lo_ok + mesh_lost) : 0;
  double spdr = (samples + sample_lost) ? 100.0 * samples / (samples + sample_lost) : 0;
  con_printf("\n====== BLE MESH (Cau 3) ======\n"
             "  Board noi PC  : %s, dia chi 0x%04X, %s\n"
             "  Khung nhan    : %lu (sai MIC %lu, phat lai %lu, loi giai nen %lu)\n"
             "  Duong di      : %s\n"
             "  PDR Mesh      : %.1f %%  (mat %lu lo)\n"
             "  PDR mau       : %.1f %%  (nhan %lu mau, mat %lu)\n"
             "  Nen           : %.2f byte/mau that su gui, %.2f neu gui tho -> ti le %.2fx\n",
             role_name(srv_role), srv_addr, srv_prov ? "da provision" : "CHUA provision",
             (unsigned long)frames, (unsigned long)auth_fail, (unsigned long)replays,
             (unsigned long)decode_err, path,
             pdr, (unsigned long)mesh_lost, spdr, (unsigned long)samples,
             (unsigned long)sample_lost, samples ? (double)bytes_sent / samples : 0.0,
             samples ? (double)bytes_raw / samples : 0.0,
             bytes_sent ? (double)bytes_raw / bytes_sent : 0.0);
  for (int i = 0; i < MAX_NODES; i++) {
    if (!nodes[i].used) {
      continue;
    }
    const gtmt_stats_t *s = &nodes[i].s;
    unsigned long age = (unsigned long)((now_ms() - nodes[i].at_ms) / 1000);
    con_printf("  -- Node 0x%04X  %s  (cap nhat %lu s truoc)\n", s->origin, role_name(s->role), age);
    if (s->role == GTMT_ROLE_CLIENT_DIRECT || s->role == GTMT_ROLE_CLIENT_RELAY) {
      con_printf("     Quang ba: hop le %lu | sai MIC %lu | phat lai %lu\n"
                 "     Mesh    : gui %lu lo, ACK %lu (%.1f %%), gop N=%u\n"
                 "     RTT     : min %lu / TB %lu / max %lu ms  (mot chieu ~ RTT/2)\n",
                 (unsigned long)s->c[0], (unsigned long)s->c[1], (unsigned long)s->c[2],
                 (unsigned long)s->c[3], (unsigned long)s->c[4],
                 s->c[3] ? 100.0 * s->c[4] / s->c[3] : 0.0, s->batch_n,
                 (unsigned long)s->c[5], (unsigned long)s->c[6], (unsigned long)s->c[7]);
    } else if (s->role == GTMT_ROLE_RELAY) {
      con_printf("     Nhan %lu, chuyen tiep %lu, loi %lu\n", (unsigned long)s->c[0],
                 (unsigned long)s->c[1], (unsigned long)s->c[2]);
    } else if (s->role == GTMT_ROLE_SERVER) {
      con_printf("     DATA nhan %lu, trung %lu, ACK gui %lu, STATS nhan %lu\n",
                 (unsigned long)s->c[0], (unsigned long)s->c[1], (unsigned long)s->c[2],
                 (unsigned long)s->c[3]);
    }
  }
  LeaveCriticalSection(&cs);
}
