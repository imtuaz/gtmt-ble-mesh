/*
 * main.c - Ung dung PC (C, Windows) cho he thong do nhiet do / do am EFR32xG21.
 *
 * 3 luong:
 *   - Luong serial (link.c)  : nhan DATA/CFG tu MCU -> luu SQLite (ket noi db rieng)
 *   - Luong uploader         : lay ban ghi chua dong bo trong SQLite -> day len Supabase,
 *                              loi mang thi lui thoi gian thu lai 1, 2, 4 ... 60 s
 *   - Luong chinh            : menu dieu khien, truy van
 *
 * Build: xem build.bat
 */
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gtmt_proto.h"
#include "util.h"
#include "link.h"
#include "db.h"
#include "cloud.h"
#include "mesh.h"
#include "crosscheck.h"
#include "gtmt_mesh.h"

#define UPLOAD_BATCH 50

static app_ini_t      ini;
static sqlite3       *db_rx;       /* chi luong serial dung */
static volatile LONG  live_view = 1;
static volatile LONG  running = 1;

/* trang thai uploader (de hien thi) */
static volatile LONG  up_ok_total;
static volatile LONG  up_fail_streak;
static volatile LONG  up_backoff_s;

/* ================= Callback tu luong serial ================= */
static void print_sensor(const char *name, uint8_t st, int16_t t, uint16_t h)
{
  if (st == SENS_OK) {
    printf("  %-6s T=%6.2f C  RH=%6.2f %%", name, t / 100.0, h / 100.0);
  } else if (st == SENS_DISABLED) {
    printf("  %-6s (tat)                   ", name);
  } else {
    printf("  %-6s LOI ma %u                ", name, st);
  }
}

/* So goc cua lan do dang den (chi luong serial ghi) */
static gtmt_raw_t   last_raw;
static volatile int have_raw;

static void on_raw(const gtmt_raw_t *r)
{
  last_raw = *r;
  have_raw = 1;
}

static const char *sens_err(uint8_t st)
{
  static const char *n[] = { "", "da tat", "khong tra loi", "tra loi thieu", "sai CRC",
                             "ngoai dai do", "dang ban", "lech han con kia" };
  return st < 8 ? n[st] : "loi la";
}

/* "  28.71  40.1%   28.70" : so goc, roi so sau loc. Bi loai thi thay so sau loc bang LOAI */
static void print_pair(uint8_t st, int16_t raw_t, uint16_t raw_rh, int16_t t)
{
  if (st == SENS_OK) {
    printf(" %6.2f %5.1f%%  %6.2f", raw_t / 100.0, raw_rh / 100.0, t / 100.0);
  } else if (st == SENS_MISMATCH) {
    printf(" %6.2f %5.1f%%    LOAI", raw_t / 100.0, raw_rh / 100.0);
  } else {
    printf("     --     --     %s", st == SENS_DISABLED ? "TAT" : "LOI");
  }
}

/* 1 dong: so goc | so sau loc | con duoc dung. Dong co loi thi to mau vang cho de thay */
static void print_compare(const char *hhmmss, const gtmt_data_t *d, const gtmt_raw_t *r)
{
  static unsigned rows;
  static gtmt_cfg_t shown;
  gtmt_cfg_t c;
  if (link_get_cfg(&c) && (rows % 15 == 0 || c.filter_mode != shown.filter_mode
                           || c.filter_n != shown.filter_n)) {
    static const char *fm[] = { "khong loc", "trung binh", "trung vi" };
    shown = c;
    printf("\nBo loc: %s", fm[c.filter_mode <= 2 ? c.filter_mode : 0]);
    if (c.filter_mode) {
      printf(" %u mau", c.filter_n);
    }
    printf("\nGio       Lan  |  HTU21 goc     sau loc |  DHT22 goc     sau loc | DUNG\n");
    rows = 0;
  }
  rows++;

  HANDLE con = GetStdHandle(STD_OUTPUT_HANDLE);
  CONSOLE_SCREEN_BUFFER_INFO info;
  int mau = GetConsoleScreenBufferInfo(con, &info);
  int loi = (d->si_status > SENS_DISABLED) || (d->dht_status > SENS_DISABLED) || r->use == XC_NONE;
  if (mau && loi) {
    SetConsoleTextAttribute(con, FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_INTENSITY);
  }

  printf("%-8.8s %4lu  |", hhmmss, (unsigned long)d->meas_seq);
  print_pair(d->si_status, r->si_t, r->si_rh, d->si_t);
  printf(" |");
  print_pair(d->dht_status, r->dht_t, r->dht_rh, d->dht_t);
  if (r->use == XC_NONE) {
    printf(" |   --");
    if (d->si_status == SENS_OK && d->dht_status == SENS_OK) {
      printf("  hai con lech nhau, chua biet con nao sai");
    }
  } else {
    printf(" | %6.2f %s", r->use_t / 100.0, r->use == XC_HTU21 ? "HTU21" : "DHT22");
    if (r->use == XC_DHT22) {
      printf(" (bu %+.2f)", r->offset / 100.0);
    }
  }
  if (d->si_status > SENS_DISABLED) {
    printf("  HTU21 %s", sens_err(d->si_status));
  }
  if (d->dht_status > SENS_DISABLED) {
    printf("  DHT22 %s", sens_err(d->dht_status));
  }
  if (mau && loi) {
    SetConsoleTextAttribute(con, info.wAttributes);
  }
  printf("\n");
}

static void on_data(const char *dev, const gtmt_data_t *d)
{
  char ts[40];
  iso_utc_now(ts, sizeof(ts), 0);
  int r = db_insert_data(db_rx, dev, d, ts);
  if (r == 0) {
    log_msg("INFO", "Bo qua DATA trung boot=%lu seq=%lu", (unsigned long)d->boot_count,
            (unsigned long)d->meas_seq);
  }
  if (live_view) {
    char lt[40];
    local_time_str(lt, sizeof(lt));
    con_lock();
    if (have_raw && last_raw.meas_seq == d->meas_seq) {
      print_compare(lt + 11, d, &last_raw);     /* firmware moi: co ca so goc */
    } else {
      printf("[%s] #%lu", lt + 11, (unsigned long)d->meas_seq);
      print_sensor("HTU21", d->si_status, d->si_t, d->si_rh);
      print_sensor("DHT22", d->dht_status, d->dht_t, d->dht_rh);
      printf("\n");
    }
    fflush(stdout);
    con_unlock();
  }
}

static void on_cfg(const char *dev, const gtmt_cfg_t *c)
{
  static gtmt_cfg_t last;
  static int have;
  if (have && memcmp(&last, c, sizeof(*c)) == 0) {
    return;   /* khong doi thi khong ghi lai */
  }
  last = *c;
  have = 1;
  char ts[40];
  iso_utc_now(ts, sizeof(ts), 0);
  if (dev[0]) {
    db_insert_cfg(db_rx, dev, c, ts);
  }
  log_msg("INFO", "Cau hinh MCU: chu ky %us, adv %ums, loc %u x%u, mask %u, don vi %u",
          c->period_s, c->adv_interval_ms, c->filter_mode, c->filter_n, c->sensor_mask,
          c->temp_unit);
}

static void on_state(int connected)
{
  (void)connected;
}

/* ================= Luong uploader ================= */
static DWORD WINAPI uploader_thread(LPVOID arg)
{
  (void)arg;
  sqlite3 *db = db_open(ini.db_path);
  static meas_row_t rows[UPLOAD_BATCH];
  static cfg_row_t  crows[UPLOAD_BATCH];
  int64_t ids[UPLOAD_BATCH];
  int backoff = 1;

  while (running) {
    if (!cloud_enabled() || !db) {
      Sleep(1000);
      continue;
    }
    int ok = 1;

    int n = db_fetch_unsynced(db, rows, UPLOAD_BATCH);
    if (n > 0) {
      if (cloud_upload_measurements(rows, n) == 0) {
        for (int i = 0; i < n; i++) {
          ids[i] = rows[i].id;
        }
        db_mark_synced(db, "measurements", ids, n);
        InterlockedExchangeAdd(&up_ok_total, n);
        log_msg("INFO", "Da day %d ban ghi len cloud", n);
      } else {
        ok = 0;
      }
    }
    int m = ok ? db_fetch_unsynced_cfg(db, crows, UPLOAD_BATCH) : 0;
    if (m > 0) {
      if (cloud_upload_cfg(crows, m) == 0) {
        for (int i = 0; i < m; i++) {
          ids[i] = crows[i].id;
        }
        db_mark_synced(db, "config_events", ids, m);
      } else {
        ok = 0;
      }
    }

    if (ok) {
      if (up_fail_streak > 0) {
        log_msg("WARN", "Ket noi cloud da phuc hoi sau %ld lan loi", (long)up_fail_streak);
      }
      up_fail_streak = 0;
      backoff = 1;
      up_backoff_s = 0;
      /* con du lieu ton thi day tiep ngay, khong thi nghi 2 s */
      Sleep(n == UPLOAD_BATCH ? 50 : 2000);
    } else {
      InterlockedIncrement(&up_fail_streak);
      up_backoff_s = backoff;
      log_msg("WARN", "Khong day duoc len cloud, thu lai sau %d s (du lieu van an toan trong SQLite)",
              backoff);
      for (int i = 0; i < backoff * 10 && running; i++) {
        Sleep(100);
      }
      backoff = backoff * 2 > 60 ? 60 : backoff * 2;
    }
  }
  db_close(db);
  return 0;
}

/* ================= Menu ================= */
static int read_line(char *buf, size_t sz)
{
  if (!fgets(buf, (int)sz, stdin)) {
    return -1;
  }
  buf[strcspn(buf, "\r\n")] = 0;
  /* Bo dau BOM UTF-8 (EF BB BF) neu stdin bi chuong trinh khac ghi kem vao */
  if ((unsigned char)buf[0] == 0xEF && (unsigned char)buf[1] == 0xBB
      && (unsigned char)buf[2] == 0xBF) {
    memmove(buf, buf + 3, strlen(buf + 3) + 1);
  }
  return 0;
}

static long ask_num(const char *prompt, long lo, long hi)
{
  char b[64];
  for (;;) {
    con_printf("%s [%ld..%ld]: ", prompt, lo, hi);
    if (read_line(b, sizeof(b)) != 0) {
      return lo;
    }
    char *end;
    long v = strtol(b, &end, 10);
    if (end != b && *end == 0 && v >= lo && v <= hi) {
      return v;
    }
    con_printf("  Gia tri khong hop le.\n");
  }
}

static void ask_sensor(char *out, size_t sz)
{
  long s = ask_num("Cam bien (0=tat ca, 1=HTU21, 2=DHT22)", 0, 2);
  snprintf(out, sz, "%s", s == 1 ? "si7021" : s == 2 ? "dht22" : "");
}

static void print_cfg(const gtmt_cfg_t *c)
{
  static const char *fm[] = { "khong loc", "trung binh", "trung vi" };
  con_printf("  Chu ky do        : %u s\n"
             "  Chu ky quang ba  : %u ms\n"
             "  Bo loc           : %s, %u mau\n"
             "  Cam bien bat     : %s%s\n"
             "  Don vi LCD       : do %c\n",
             c->period_s, c->adv_interval_ms, fm[c->filter_mode <= 2 ? c->filter_mode : 0],
             c->filter_n, (c->sensor_mask & SENSOR_MASK_SI7021) ? "HTU21 " : "",
             (c->sensor_mask & SENSOR_MASK_DHT22) ? "DHT22" : "", c->temp_unit ? 'F' : 'C');
}

static void send_cfg(const gtmt_cfg_t *c)
{
  uint8_t p[CFG_WIRE_SIZE];
  cfg_encode(c, p);
  int r = link_command(CMD_SET_CFG, p, sizeof(p));
  static const char *err[] = { "OK", "sai CRC", "lenh la", "sai do dai", "tham so khong hop le",
                               "loi luu flash" };
  if (r == 0) {
    con_printf(">> MCU da xac nhan (ACK). Cau hinh da luu vao flash.\n");
  } else if (r == -2) {
    con_printf(">> Chua ket noi thiet bi.\n");
  } else if (r == -1) {
    con_printf(">> Khong nhan duoc ACK sau 3 lan gui.\n");
  } else {
    con_printf(">> MCU tu choi (NACK): %s\n", r < 6 ? err[r] : "?");
  }
  Sleep(200);   /* doi MCU gui lai CFG de dong bo */
}

static int get_cfg_or_warn(gtmt_cfg_t *c)
{
  if (!link_get_cfg(c)) {
    con_printf(">> Chua dong bo duoc cau hinh tu MCU (chua ket noi?).\n");
    return 0;
  }
  return 1;
}

static void show_status(void)
{
  char dev[20];
  link_device_id(dev, sizeof(dev));
  link_stats_t s;
  link_get_stats(&s);
  long total = 0, synced = 0;
  if (dev[0]) {
    db_counts(db_rx, dev, &total, &synced);
  }
  con_printf("\n  Ket noi UART  : %s (%s)\n"
             "  Thiet bi      : %s\n"
             "  Khung nhan    : %lu | sai CRC: %lu | NACK: %lu | gui lai: %lu | mo cong: %lu lan\n"
             "  SQLite        : %ld ban ghi, %ld da len cloud, %ld cho gui\n"
             "  Cloud         : %s | da day %ld | loi lien tiep %ld | cho %ld s\n",
             link_connected() ? "DA KET NOI" : "MAT KET NOI", ini.com_port,
             dev[0] ? dev : "(chua biet)",
             (unsigned long)s.frames_rx, (unsigned long)s.crc_err, (unsigned long)s.nack,
             (unsigned long)s.retries, (unsigned long)s.reconnects,
             total, synced, total - synced,
             cloud_enabled() ? "bat" : "TAT", (long)up_ok_total, (long)up_fail_streak,
             (long)up_backoff_s);
  if (have_raw) {
    gtmt_raw_t r = last_raw;
    if (r.use == XC_NONE) {
      con_printf("  Kiem tra cheo : chua co nhiet do tin duoc\n");
    } else {
      con_printf("  Kiem tra cheo : dang dung %s, %.2f C | HTU21 thuong lech DHT22 %+.2f C\n",
                 r.use == XC_HTU21 ? "HTU21" : "DHT22", r.use_t / 100.0, r.offset / 100.0);
    }
  }
}

static void check_consistency(void)
{
  char dev[20];
  link_device_id(dev, sizeof(dev));
  if (!dev[0]) {
    con_printf(">> Chua biet ma thiet bi.\n");
    return;
  }
  long total, synced;
  db_counts(db_rx, dev, &total, &synced);
  long remote = cloud_count(dev);
  con_printf("\n  Local : %ld ban ghi (%ld da dong bo)\n  Cloud : %ld ban ghi\n", total,
             synced, remote);
  if (remote < 0) {
    con_printf("  -> Khong truy van duoc cloud.\n");
  } else if (remote == synced) {
    con_printf("  -> NHAT QUAN: so ban ghi da dong bo trung khop voi cloud.\n");
  } else if (remote > synced) {
    con_printf("  -> Cloud nhieu hon local %ld ban ghi (co the do may khac / DB local bi xoa).\n",
               remote - synced);
  } else {
    int n = db_mark_unsynced(db_rx, dev);
    con_printf("  -> Cloud thieu %ld ban ghi so voi local -> da danh dau gui lai %d ban ghi.\n",
               synced - remote, n);
    log_msg("WARN", "Lech du lieu local/cloud (%ld/%ld), dong bo lai", synced, remote);
  }
}

/* Cau 3: gui lenh CTRL xuong board Server -> Server phat cho moi node Mesh */
static void mesh_ctrl(uint8_t batch_n, uint8_t nettx, uint8_t flags)
{
  uint8_t p[GTMT_CTRL_WIRE] = { batch_n, nettx, flags };
  int r = link_command(CMD_MESH_CTRL, p, sizeof(p));
  if (r == 0) {
    con_printf(">> Server da nhan lenh va phat cho cac node Mesh.\n");
  } else if (r == -2) {
    con_printf(">> Chua ket noi board Server.\n");
  } else {
    con_printf(">> Gui lenh that bai (%d). Board noi PC co dung vai tro SERVER khong?\n", r);
  }
}

static void menu(void)
{
  char b[64];
  for (;;) {
    con_printf("\n================ GTMT - EFR32xG21 ================\n"
               " 1. Trang thai he thong      2. Xem cau hinh MCU\n"
               " 3. Doi chu ky do            4. Doi chu ky quang ba BLE\n"
               " 5. Doi bo loc               6. Bat/tat cam bien\n"
               " 7. Doi don vi LCD (C/F)     8. Do ngay\n"
               " 9. [Local] Xem du lieu     10. [Local] Thong ke + doi chung\n"
               "11. [Cloud] Xem du lieu     12. [Cloud] Thong ke theo gio\n"
               "13. Kiem tra nhat quan local <-> cloud\n"
               "14. Bat/tat hien thi realtime (dang %s)\n"
               "--- Cau 3: BLE Mesh (PC noi board SERVER) ---\n"
               "15. [Mesh] Trang thai, PDR, do tre, nen\n"
               "16. [Mesh] Doi so mau gop N / so lan phat lai nettx\n"
               "17. [Mesh] Reset bo dem tren moi node\n"
               "--- Hai cam bien kiem tra lan nhau ---\n"
               "18. Chay lai tren so lieu da luu (khong can board)\n"
               " 0. Thoat\n"
               "Chon: ", live_view ? "BAT" : "TAT");
    if (read_line(b, sizeof(b)) != 0) {
      return;
    }
    int ch = atoi(b);
    gtmt_cfg_t c;
    char sensor[12];

    switch (ch) {
      case 0:
        return;
      case 1:
        show_status();
        break;
      case 2:
        if (get_cfg_or_warn(&c)) {
          print_cfg(&c);
        }
        break;
      case 3:
        if (get_cfg_or_warn(&c)) {
          c.period_s = (uint16_t)ask_num("Chu ky do (giay)", CFG_PERIOD_MIN_S, CFG_PERIOD_MAX_S);
          send_cfg(&c);
        }
        break;
      case 4:
        if (get_cfg_or_warn(&c)) {
          c.adv_interval_ms = (uint16_t)ask_num("Chu ky quang ba (ms)", CFG_ADV_MIN_MS,
                                                CFG_ADV_MAX_MS);
          send_cfg(&c);
        }
        break;
      case 5:
        if (get_cfg_or_warn(&c)) {
          c.filter_mode = (uint8_t)ask_num("Bo loc (0=khong, 1=trung binh, 2=trung vi)", 0, 2);
          if (c.filter_mode) {
            c.filter_n = (uint8_t)ask_num("So mau", 2, FILTER_MAX_N);
          }
          send_cfg(&c);
        }
        break;
      case 6:
        if (get_cfg_or_warn(&c)) {
          c.sensor_mask = (uint8_t)ask_num("Cam bien (1=HTU21, 2=DHT22, 3=ca hai)", 1, 3);
          send_cfg(&c);
        }
        break;
      case 7:
        if (get_cfg_or_warn(&c)) {
          c.temp_unit = c.temp_unit ? 0 : 1;
          send_cfg(&c);
        }
        break;
      case 8: {
        int r = link_command(CMD_MEASURE_NOW, NULL, 0);
        con_printf(r == 0 ? ">> MCU da nhan lenh do ngay.\n" : ">> Gui lenh that bai (%d).\n", r);
        break;
      }
      case 9: {
        ask_sensor(sensor, sizeof(sensor));
        long mins = ask_num("Trong bao nhieu phut gan nhat", 1, 60 * 24 * 30);
        long lim = ask_num("So ban ghi toi da", 1, 1000);
        db_print_recent(db_rx, sensor, (int)mins, (int)lim);
        break;
      }
      case 10:
        db_print_stats(db_rx, (int)ask_num("Trong bao nhieu phut gan nhat", 1, 60 * 24 * 30));
        break;
      case 11: {
        ask_sensor(sensor, sizeof(sensor));
        long mins = ask_num("Trong bao nhieu phut gan nhat", 1, 60 * 24 * 30);
        long lim = ask_num("So ban ghi toi da", 1, 1000);
        cloud_print_recent(sensor, (int)mins, (int)lim);
        break;
      }
      case 12:
        cloud_print_hourly((int)ask_num("So gio gan nhat", 1, 24 * 30));
        break;
      case 13:
        check_consistency();
        break;
      case 14:
        live_view = !live_view;
        mesh_set_live(live_view);
        break;
      case 15:
        mesh_print_status();
        break;
      case 16: {
        long n = ask_num("So mau gop moi tin nhan N (0 = giu nguyen)", 0, GTMT_BATCH_MAX);
        long t = ask_num("So lan phat lai tang mang nettx (0..7, 8 = giu nguyen)", 0, 8);
        mesh_ctrl((uint8_t)n, t == 8 ? GTMT_CTRL_KEEP : (uint8_t)t, 0);
        break;
      }
      case 17:
        mesh_ctrl(0, GTMT_CTRL_KEEP, GTMT_CTRL_RESET_CNT);
        mesh_reset_local();
        break;
      case 18:
        db_replay_crosscheck(db_rx, (int)ask_num("Trong bao nhieu phut gan nhat (0 = tat ca)",
                                                 0, 60 * 24 * 365));
        break;
      default:
        con_printf("Lua chon khong hop le.\n");
    }
  }
}

int main(int argc, char **argv)
{
  SetConsoleOutputCP(CP_UTF8);
  const char *cfg_path = argc > 1 ? argv[1] : "config.ini";
  if (ini_load(cfg_path, &ini) != 0) {
    printf("Khong doc duoc %s -> dung mac dinh (COM3, gtmt.db). Xem config.example.ini\n",
           cfg_path);
  }
  log_open(ini.log_path);
  log_msg("INFO", "===== Khoi dong app PC, cong %s =====", ini.com_port);

  db_rx = db_open(ini.db_path);
  if (!db_rx) {
    printf("Khong mo duoc CSDL %s\n", ini.db_path);
    return 1;
  }
  cloud_init(ini.supabase_url, ini.supabase_key, ini.supabase_email, ini.supabase_password);

  mesh_init(db_rx, ini.l3_key, ini.mesh_csv);
  link_callbacks_t cb = { on_data, on_cfg, on_state, mesh_on_data, mesh_on_stats, mesh_on_info,
                          on_raw };
  link_start(ini.com_port, ini.baud, &cb);
  HANDLE up = CreateThread(NULL, 0, uploader_thread, NULL, 0, NULL);

  menu();

  running = 0;
  link_stop();
  WaitForSingleObject(up, 3000);
  db_close(db_rx);
  log_msg("INFO", "===== Thoat =====");
  return 0;
}
