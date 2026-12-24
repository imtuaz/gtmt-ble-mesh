/*
 * db.c - SQLite.
 *
 * Bang measurements:
 *   UNIQUE(device_id, boot_count, meas_seq, sensor)
 *     -> PC nhan lai cung 1 khung (gui lai) hay upload lai deu khong tao ban ghi trung.
 *     -> boot_count tang moi lan MCU khoi dong nen meas_seq bat dau lai tu 1 van khong trung.
 *   status != 0: ban ghi loi, van luu (de thong ke ti le loi) nhung temp_c/rh = NULL
 *   synced = 0/1: da day len cloud chua
 */
#define _CRT_SECURE_NO_WARNINGS
#include "db.h"
#include "crosscheck.h"
#include "filter.h"
#include "util.h"
#include "sqlite3.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static volatile LONG dup_count;

static const char *SCHEMA =
  "PRAGMA journal_mode=WAL;"
  "CREATE TABLE IF NOT EXISTS measurements("
  "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
  "  device_id TEXT NOT NULL,"
  "  boot_count INTEGER NOT NULL,"
  "  meas_seq INTEGER NOT NULL,"
  "  sensor TEXT NOT NULL CHECK(sensor IN ('si7021','dht22')),"
  "  temp_c REAL, rh REAL,"
  "  status INTEGER NOT NULL,"
  "  uptime_ms INTEGER,"
  "  ts_pc TEXT NOT NULL,"
  "  synced INTEGER NOT NULL DEFAULT 0,"
  "  UNIQUE(device_id, boot_count, meas_seq, sensor));"
  "CREATE INDEX IF NOT EXISTS idx_meas_ts ON measurements(ts_pc);"
  "CREATE INDEX IF NOT EXISTS idx_meas_sync ON measurements(synced);"
  "CREATE TABLE IF NOT EXISTS config_events("
  "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
  "  device_id TEXT NOT NULL,"
  "  period_s INTEGER, adv_interval_ms INTEGER, filter_mode INTEGER, filter_n INTEGER,"
  "  sensor_mask INTEGER, temp_unit INTEGER,"
  "  ts_pc TEXT NOT NULL,"
  "  synced INTEGER NOT NULL DEFAULT 0);";

sqlite3 *db_open(const char *path)
{
  sqlite3 *db = NULL;
  if (sqlite3_open(path, &db) != SQLITE_OK) {
    log_msg("ERR", "Khong mo duoc CSDL %s: %s", path, db ? sqlite3_errmsg(db) : "?");
    if (db) {
      sqlite3_close(db);
    }
    return NULL;
  }
  sqlite3_busy_timeout(db, 3000);
  char *err = NULL;
  if (sqlite3_exec(db, SCHEMA, NULL, NULL, &err) != SQLITE_OK) {
    log_msg("ERR", "Tao bang that bai: %s", err ? err : "?");
    sqlite3_free(err);
  }
  return db;
}

void db_close(sqlite3 *db)
{
  if (db) {
    sqlite3_close(db);
  }
}

static int insert_one(sqlite3_stmt *st, const char *dev, const gtmt_data_t *d,
                      const char *sensor, uint8_t status, int16_t t, uint16_t h, const char *ts)
{
  sqlite3_reset(st);
  sqlite3_bind_text(st, 1, dev, -1, SQLITE_TRANSIENT);
  sqlite3_bind_int64(st, 2, d->boot_count);
  sqlite3_bind_int64(st, 3, d->meas_seq);
  sqlite3_bind_text(st, 4, sensor, -1, SQLITE_STATIC);
  if (status == SENS_OK) {
    sqlite3_bind_double(st, 5, t / 100.0);
    sqlite3_bind_double(st, 6, h / 100.0);
  } else {
    sqlite3_bind_null(st, 5);
    sqlite3_bind_null(st, 6);
  }
  sqlite3_bind_int(st, 7, status);
  sqlite3_bind_int64(st, 8, d->uptime_ms);
  sqlite3_bind_text(st, 9, ts, -1, SQLITE_TRANSIENT);
  if (sqlite3_step(st) != SQLITE_DONE) {
    return -1;
  }
  return sqlite3_changes(sqlite3_db_handle(st));
}

int db_insert_data(sqlite3 *db, const char *dev, const gtmt_data_t *d, const char *ts)
{
  static const char *sql =
    "INSERT OR IGNORE INTO measurements(device_id,boot_count,meas_seq,sensor,temp_c,rh,"
    "status,uptime_ms,ts_pc) VALUES(?,?,?,?,?,?,?,?,?)";
  sqlite3_stmt *st;
  if (sqlite3_prepare_v2(db, sql, -1, &st, NULL) != SQLITE_OK) {
    log_msg("ERR", "SQL: %s", sqlite3_errmsg(db));
    return -1;
  }
  int added = 0, r;
  sqlite3_exec(db, "BEGIN", NULL, NULL, NULL);
  /* Cam bien bi tat thi khong luu (khong phai loi) */
  if (d->si_status != SENS_DISABLED) {
    r = insert_one(st, dev, d, "si7021", d->si_status, d->si_t, d->si_rh, ts);
    if (r < 0) goto fail;
    if (r == 0) InterlockedIncrement(&dup_count);
    added += r;
  }
  if (d->dht_status != SENS_DISABLED) {
    r = insert_one(st, dev, d, "dht22", d->dht_status, d->dht_t, d->dht_rh, ts);
    if (r < 0) goto fail;
    if (r == 0) InterlockedIncrement(&dup_count);
    added += r;
  }
  sqlite3_exec(db, "COMMIT", NULL, NULL, NULL);
  sqlite3_finalize(st);
  return added;

fail:
  log_msg("ERR", "Ghi CSDL that bai: %s", sqlite3_errmsg(db));
  sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
  sqlite3_finalize(st);
  return -1;
}

int db_insert_cfg(sqlite3 *db, const char *dev, const gtmt_cfg_t *c, const char *ts)
{
  static const char *sql =
    "INSERT INTO config_events(device_id,period_s,adv_interval_ms,filter_mode,filter_n,"
    "sensor_mask,temp_unit,ts_pc) VALUES(?,?,?,?,?,?,?,?)";
  sqlite3_stmt *st;
  if (sqlite3_prepare_v2(db, sql, -1, &st, NULL) != SQLITE_OK) {
    return -1;
  }
  sqlite3_bind_text(st, 1, dev, -1, SQLITE_TRANSIENT);
  sqlite3_bind_int(st, 2, c->period_s);
  sqlite3_bind_int(st, 3, c->adv_interval_ms);
  sqlite3_bind_int(st, 4, c->filter_mode);
  sqlite3_bind_int(st, 5, c->filter_n);
  sqlite3_bind_int(st, 6, c->sensor_mask);
  sqlite3_bind_int(st, 7, c->temp_unit);
  sqlite3_bind_text(st, 8, ts, -1, SQLITE_TRANSIENT);
  int ok = sqlite3_step(st) == SQLITE_DONE;
  sqlite3_finalize(st);
  return ok ? 0 : -1;
}

static void col_text(sqlite3_stmt *st, int i, char *out, size_t sz)
{
  const unsigned char *s = sqlite3_column_text(st, i);
  snprintf(out, sz, "%s", s ? (const char *)s : "");
}

int db_fetch_unsynced(sqlite3 *db, meas_row_t *rows, int max)
{
  sqlite3_stmt *st;
  const char *sql = "SELECT id,device_id,boot_count,meas_seq,sensor,temp_c,rh,status,uptime_ms,"
                    "ts_pc FROM measurements WHERE synced=0 ORDER BY id LIMIT ?";
  if (sqlite3_prepare_v2(db, sql, -1, &st, NULL) != SQLITE_OK) {
    return -1;
  }
  sqlite3_bind_int(st, 1, max);
  int n = 0;
  while (n < max && sqlite3_step(st) == SQLITE_ROW) {
    meas_row_t *r = &rows[n++];
    r->id = sqlite3_column_int64(st, 0);
    col_text(st, 1, r->device_id, sizeof(r->device_id));
    r->boot_count = (uint32_t)sqlite3_column_int64(st, 2);
    r->meas_seq = (uint32_t)sqlite3_column_int64(st, 3);
    col_text(st, 4, r->sensor, sizeof(r->sensor));
    r->temp_c = sqlite3_column_double(st, 5);
    r->rh = sqlite3_column_double(st, 6);
    r->status = sqlite3_column_int(st, 7);
    r->uptime_ms = (uint32_t)sqlite3_column_int64(st, 8);
    col_text(st, 9, r->ts_pc, sizeof(r->ts_pc));
  }
  sqlite3_finalize(st);
  return n;
}

int db_fetch_unsynced_cfg(sqlite3 *db, cfg_row_t *rows, int max)
{
  sqlite3_stmt *st;
  const char *sql = "SELECT id,device_id,period_s,adv_interval_ms,filter_mode,filter_n,"
                    "sensor_mask,temp_unit,ts_pc FROM config_events WHERE synced=0 "
                    "ORDER BY id LIMIT ?";
  if (sqlite3_prepare_v2(db, sql, -1, &st, NULL) != SQLITE_OK) {
    return -1;
  }
  sqlite3_bind_int(st, 1, max);
  int n = 0;
  while (n < max && sqlite3_step(st) == SQLITE_ROW) {
    cfg_row_t *r = &rows[n++];
    r->id = sqlite3_column_int64(st, 0);
    col_text(st, 1, r->device_id, sizeof(r->device_id));
    r->cfg.period_s = (uint16_t)sqlite3_column_int(st, 2);
    r->cfg.adv_interval_ms = (uint16_t)sqlite3_column_int(st, 3);
    r->cfg.filter_mode = (uint8_t)sqlite3_column_int(st, 4);
    r->cfg.filter_n = (uint8_t)sqlite3_column_int(st, 5);
    r->cfg.sensor_mask = (uint8_t)sqlite3_column_int(st, 6);
    r->cfg.temp_unit = (uint8_t)sqlite3_column_int(st, 7);
    col_text(st, 8, r->ts_pc, sizeof(r->ts_pc));
  }
  sqlite3_finalize(st);
  return n;
}

int db_mark_synced(sqlite3 *db, const char *table, const int64_t *ids, int n)
{
  char sql[128];
  snprintf(sql, sizeof(sql), "UPDATE %s SET synced=1 WHERE id=?",
           strcmp(table, "config_events") == 0 ? "config_events" : "measurements");
  sqlite3_stmt *st;
  if (sqlite3_prepare_v2(db, sql, -1, &st, NULL) != SQLITE_OK) {
    return -1;
  }
  sqlite3_exec(db, "BEGIN", NULL, NULL, NULL);
  for (int i = 0; i < n; i++) {
    sqlite3_reset(st);
    sqlite3_bind_int64(st, 1, ids[i]);
    sqlite3_step(st);
  }
  sqlite3_exec(db, "COMMIT", NULL, NULL, NULL);
  sqlite3_finalize(st);
  return 0;
}

static const char *status_name(int s)
{
  static const char *names[] = { "OK", "TAT", "KHONG_TRA_LOI", "TIMEOUT", "SAI_CRC",
                                 "NGOAI_DAI", "BAN", "LECH_CON_KIA" };
  return (s >= 0 && s < 8) ? names[s] : "?";
}

void db_print_recent(sqlite3 *db, const char *sensor, int minutes, int limit)
{
  char since[40];
  iso_utc_now(since, sizeof(since), minutes);
  const char *sql =
    "SELECT ts_pc,sensor,boot_count,meas_seq,temp_c,rh,status,synced FROM measurements "
    "WHERE ts_pc >= ? AND (?='' OR sensor=?) ORDER BY ts_pc DESC, sensor LIMIT ?";
  sqlite3_stmt *st;
  if (sqlite3_prepare_v2(db, sql, -1, &st, NULL) != SQLITE_OK) {
    con_printf("Loi SQL: %s\n", sqlite3_errmsg(db));
    return;
  }
  sqlite3_bind_text(st, 1, since, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(st, 2, sensor, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(st, 3, sensor, -1, SQLITE_TRANSIENT);
  sqlite3_bind_int(st, 4, limit);

  con_lock();
  printf("\n%-24s %-7s %5s %6s %8s %8s %-13s %s\n", "Thoi gian (UTC)", "CB", "Boot", "Seq",
         "T (C)", "RH (%)", "Trang thai", "Cloud");
  int n = 0;
  while (sqlite3_step(st) == SQLITE_ROW) {
    char t[16] = "-", h[16] = "-";
    if (sqlite3_column_type(st, 4) != SQLITE_NULL) {
      snprintf(t, sizeof(t), "%.2f", sqlite3_column_double(st, 4));
      snprintf(h, sizeof(h), "%.2f", sqlite3_column_double(st, 5));
    }
    printf("%-24s %-7s %5lld %6lld %8s %8s %-13s %s\n", sqlite3_column_text(st, 0),
           sqlite3_column_text(st, 1), sqlite3_column_int64(st, 2), sqlite3_column_int64(st, 3),
           t, h, status_name(sqlite3_column_int(st, 6)),
           sqlite3_column_int(st, 7) ? "da gui" : "cho gui");
    n++;
  }
  printf("(%d ban ghi)\n", n);
  con_unlock();
  sqlite3_finalize(st);
}

void db_print_stats(sqlite3 *db, int minutes)
{
  char since[40];
  iso_utc_now(since, sizeof(since), minutes);
  sqlite3_stmt *st;

  /* 1. Thong ke tung cam bien: chi tinh ban ghi hop le (status=0) */
  const char *sql1 =
    "SELECT sensor, COUNT(*), SUM(status<>0),"
    " MIN(temp_c), MAX(temp_c), AVG(temp_c), MIN(rh), MAX(rh), AVG(rh)"
    " FROM measurements WHERE ts_pc >= ? GROUP BY sensor";
  if (sqlite3_prepare_v2(db, sql1, -1, &st, NULL) != SQLITE_OK) {
    con_printf("Loi SQL: %s\n", sqlite3_errmsg(db));
    return;
  }
  sqlite3_bind_text(st, 1, since, -1, SQLITE_TRANSIENT);
  con_lock();
  printf("\nThong ke %d phut gan nhat\n", minutes);
  printf("%-7s %6s %6s %8s | %7s %7s %7s | %7s %7s %7s\n", "CB", "Tong", "Loi", "Ti le loi",
         "Tmin", "Tmax", "Ttb", "RHmin", "RHmax", "RHtb");
  while (sqlite3_step(st) == SQLITE_ROW) {
    long total = (long)sqlite3_column_int64(st, 1), err = (long)sqlite3_column_int64(st, 2);
    printf("%-7s %6ld %6ld %7.1f%% | %7.2f %7.2f %7.2f | %7.2f %7.2f %7.2f\n",
           sqlite3_column_text(st, 0), total, err, total ? 100.0 * err / total : 0.0,
           sqlite3_column_double(st, 3), sqlite3_column_double(st, 4),
           sqlite3_column_double(st, 5), sqlite3_column_double(st, 6),
           sqlite3_column_double(st, 7), sqlite3_column_double(st, 8));
  }
  sqlite3_finalize(st);

  /* 2. Doi chung 2 cam bien: ghep cap cung (device, boot, seq) */
  const char *sql2 =
    "SELECT COUNT(*), AVG(a.temp_c-b.temp_c), AVG(ABS(a.temp_c-b.temp_c)),"
    " AVG(a.rh-b.rh), AVG(ABS(a.rh-b.rh))"
    " FROM measurements a JOIN measurements b"
    " ON a.device_id=b.device_id AND a.boot_count=b.boot_count AND a.meas_seq=b.meas_seq"
    " WHERE a.sensor='si7021' AND b.sensor='dht22' AND a.status=0 AND b.status=0"
    " AND a.ts_pc >= ?";
  if (sqlite3_prepare_v2(db, sql2, -1, &st, NULL) == SQLITE_OK) {
    sqlite3_bind_text(st, 1, since, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st) == SQLITE_ROW && sqlite3_column_int64(st, 0) > 0) {
      printf("\nDoi chung HTU21 - DHT22 (%lld cap):\n", sqlite3_column_int64(st, 0));
      printf("  Nhiet do: lech TB %+.2f C, lech tuyet doi TB %.2f C\n",
             sqlite3_column_double(st, 1), sqlite3_column_double(st, 2));
      printf("  Do am   : lech TB %+.2f %%, lech tuyet doi TB %.2f %%\n",
             sqlite3_column_double(st, 3), sqlite3_column_double(st, 4));
    } else {
      printf("\n(Chua co cap du lieu hop le de doi chung 2 cam bien)\n");
    }
    sqlite3_finalize(st);
  }
  printf("Ban ghi trung da bo qua (phien nay): %ld\n", (long)dup_count);
  con_unlock();
}

void db_counts(sqlite3 *db, const char *device_id, long *total, long *synced)
{
  *total = *synced = 0;
  sqlite3_stmt *st;
  if (sqlite3_prepare_v2(db, "SELECT COUNT(*), COALESCE(SUM(synced),0) FROM measurements "
                         "WHERE device_id=?", -1, &st, NULL) != SQLITE_OK) {
    return;
  }
  sqlite3_bind_text(st, 1, device_id, -1, SQLITE_TRANSIENT);
  if (sqlite3_step(st) == SQLITE_ROW) {
    *total = (long)sqlite3_column_int64(st, 0);
    *synced = (long)sqlite3_column_int64(st, 1);
  }
  sqlite3_finalize(st);
}

int db_mark_unsynced(sqlite3 *db, const char *device_id)
{
  sqlite3_stmt *st;
  if (sqlite3_prepare_v2(db, "UPDATE measurements SET synced=0 WHERE device_id=?", -1, &st,
                         NULL) != SQLITE_OK) {
    return -1;
  }
  sqlite3_bind_text(st, 1, device_id, -1, SQLITE_TRANSIENT);
  int ok = sqlite3_step(st) == SQLITE_DONE;
  int n = sqlite3_changes(db);
  sqlite3_finalize(st);
  return ok ? n : -1;
}

long db_duplicate_count(void) { return dup_count; }

/* ---- Chay lai bo loc + kiem tra cheo tren so lieu da luu ---- */
typedef struct {
  char    when[16];            /* "20/12 14:36:20" */
  long    seq;                 /* lan do thu may */
  int     run;                 /* lan khoi dong thu may cua board */
  int     si_st, dht_st;       /* trang thai truoc khi kiem tra */
  int16_t si_t, dht_t;
  int16_t avg, med;            /* DHT22 qua bo loc trung binh / trung vi 8 mau */
  int16_t use_t;
  uint8_t use, dropped;        /* dropped: con bi loai (XC_...) */
} replay_t;

static const char *t_str(char *b, size_t sz, int16_t t)
{
  if (t == XC_NO_TEMP) {
    snprintf(b, sz, "-");
  } else {
    snprintf(b, sz, "%.2f", t / 100.0);
  }
  return b;
}

static void print_replay_row(const replay_t *r)
{
  char a[10], b[10], c[10], d[10], e[10];
  printf("%-14s #%-5ld %7s %7s | %8s %8s | %7s %s\n", r->when, r->seq,
         t_str(a, sizeof(a), r->si_st == SENS_OK ? r->si_t : XC_NO_TEMP),
         t_str(b, sizeof(b), r->dht_st == SENS_OK ? r->dht_t : XC_NO_TEMP),
         t_str(c, sizeof(c), r->avg), t_str(d, sizeof(d), r->med),
         t_str(e, sizeof(e), r->use_t),
         r->use == XC_HTU21 ? "HTU21" : r->use == XC_DHT22 ? "DHT22" : "");
}

void db_replay_crosscheck(sqlite3 *db, int minutes)
{
  char since[40] = "";
  if (minutes > 0) {
    iso_utc_now(since, sizeof(since), minutes);
  }
  /* Ghep 2 dong (2 cam bien) cua cung 1 lan do thanh 1 dong */
  const char *sql =
    "SELECT device_id, boot_count, MIN(uptime_ms),"
    " strftime('%d/%m %H:%M:%S', MIN(ts_pc), 'localtime'),"
    " MAX(CASE WHEN sensor='si7021' THEN status END), MAX(CASE WHEN sensor='si7021' THEN temp_c END),"
    " MAX(CASE WHEN sensor='dht22' THEN status END), MAX(CASE WHEN sensor='dht22' THEN temp_c END),"
    " meas_seq, CAST(strftime('%s', MIN(ts_pc)) AS INTEGER)"
    " FROM measurements WHERE ts_pc >= ? GROUP BY device_id, boot_count, meas_seq"
    " ORDER BY device_id, boot_count, meas_seq";
  sqlite3_stmt *st;
  if (sqlite3_prepare_v2(db, sql, -1, &st, NULL) != SQLITE_OK) {
    con_printf("Loi SQL: %s\n", sqlite3_errmsg(db));
    return;
  }
  sqlite3_bind_text(st, 1, since, -1, SQLITE_TRANSIENT);

  replay_t *v = NULL;
  size_t n = 0, cap = 0;
  int    run = 0;
  int64_t last_ts = 0;
  char   key[48], last_key[48] = "";
  xcheck_t xc;
  filter_t fa, fm;
  int16_t  avg = XC_NO_TEMP, med = XC_NO_TEMP;
  long both = 0, drop_si = 0, drop_dht = 0, use_dht = 0, use_si = 0, unsure = 0, none = 0;

  while (sqlite3_step(st) == SQLITE_ROW) {
    if (n == cap) {
      cap = cap ? cap * 2 : 1024;
      replay_t *w = (replay_t *)realloc(v, cap * sizeof(*v));
      if (!w) {
        break;
      }
      v = w;
    }
    /* Board khoi dong lai (hoac hai buoi do khac nhau) thi bat dau lai tu dau, giong tren board */
    int64_t ts = sqlite3_column_int64(st, 9);
    snprintf(key, sizeof(key), "%s/%d", sqlite3_column_text(st, 0), sqlite3_column_int(st, 1));
    if (strcmp(key, last_key) != 0 || ts - last_ts > 3600 || last_ts - ts > 3600) {
      strcpy(last_key, key);
      run++;
      xcheck_reset(&xc);
      filter_reset(&fa);
      filter_reset(&fm);
      avg = med = XC_NO_TEMP;
    }
    last_ts = ts;
    replay_t *r = &v[n++];
    memset(r, 0, sizeof(*r));
    col_text(st, 3, r->when, sizeof(r->when));
    r->seq = (long)sqlite3_column_int64(st, 8);
    r->run = run;
    r->si_st  = sqlite3_column_type(st, 4) == SQLITE_NULL ? SENS_DISABLED : sqlite3_column_int(st, 4);
    r->dht_st = sqlite3_column_type(st, 6) == SQLITE_NULL ? SENS_DISABLED : sqlite3_column_int(st, 6);
    double a = sqlite3_column_double(st, 5) * 100.0, b = sqlite3_column_double(st, 7) * 100.0;
    r->si_t  = (int16_t)(a < 0 ? a - 0.5 : a + 0.5);
    r->dht_t = (int16_t)(b < 0 ? b - 0.5 : b + 0.5);

    if (r->dht_st == SENS_OK) {
      avg = (int16_t)filter_push(&fa, r->dht_t, FILTER_AVG, FILTER_MAX_N);
      med = (int16_t)filter_push(&fm, r->dht_t, FILTER_MEDIAN, FILTER_MAX_N);
    }
    r->avg = avg;
    r->med = med;

    uint8_t s1 = (uint8_t)r->si_st, s2 = (uint8_t)r->dht_st;
    r->use = xcheck_run(&xc, (uint32_t)sqlite3_column_int64(st, 2), &s1, r->si_t, &s2, r->dht_t);
    r->use_t = xcheck_temp(&xc, r->si_t, r->dht_t);
    r->dropped = s1 == SENS_MISMATCH ? XC_HTU21 : s2 == SENS_MISMATCH ? XC_DHT22 : XC_NONE;

    if (r->dropped == XC_HTU21) drop_si++;
    else if (r->dropped == XC_DHT22) drop_dht++;
    else if (r->use == XC_HTU21 && s2 != SENS_OK) use_si++;
    else if (r->use == XC_DHT22) use_dht++;
    else if (r->use == XC_HTU21) both++;
    else if (s1 == SENS_OK && s2 == SENS_OK) unsure++;
    else none++;
  }
  sqlite3_finalize(st);

  con_lock();
  if (n == 0) {
    printf("\n(Khong co so lieu trong khoang nay)\n");
  } else {
    long good = (long)n - unsure - none;
    printf("\nChay lai kiem tra cheo tren %lu lan do da luu\n", (unsigned long)n);
    printf("  Hai con khop nhau, dung HTU21       : %ld\n", both);
    printf("  Loai vi lech han con kia            : HTU21 %ld | DHT22 %ld\n", drop_si, drop_dht);
    printf("  Mot con loi hoac tat, dung con kia  : dung HTU21 %ld | dung DHT22 %ld\n", use_si, use_dht);
    printf("  Lech nhau, chua biet con nao sai    : %ld\n", unsure);
    printf("  Ca hai cung loi hoac tat            : %ld\n", none);
    printf("  => Co nhiet do dung duoc            : %ld / %lu (%.1f %%)\n", good, (unsigned long)n,
           100.0 * good / n);

    /* Dot loi dai nhat: thay ro bo loc khong cuu duoc, kiem tra cheo cuu duoc */
    size_t best = 0, len = 0;
    for (size_t i = 0; i < n; ) {
      size_t j = i;
      while (j < n && v[j].dropped != XC_NONE && v[j].run == v[i].run) {
        j++;
      }
      if (j - i > len) {
        best = i;
        len = j - i;
      }
      i = j > i ? j : i + 1;
    }
    if (len > 0) {
      printf("\nDot loi dai nhat: %lu lan do lien tiep (DHT22 bao OK nhung so sai)\n", (unsigned long)len);
      printf("%-14s %-6s %7s %7s | %8s %8s | %s\n", "Luc PC nhan", "Lan do", "HTU21", "DHT22",
             "TB 8", "Tr.vi 8", "Kiem tra cheo");
      size_t from = best >= 2 ? best - 2 : 0, to = best + len + 2 < n ? best + len + 2 : n;
      for (size_t i = from; i < to; i++) {
        if (v[i].run != v[best].run) {
          continue;                          /* board da khoi dong lai -> khong con lien quan */
        }
        if (len > 10 && i == best + 9) {
          printf("      ... (%lu dong giong vay)\n", (unsigned long)(len - 10));
          i = best + len - 1;
        }
        print_replay_row(&v[i]);
      }
    }
  }
  con_unlock();
  free(v);
}
