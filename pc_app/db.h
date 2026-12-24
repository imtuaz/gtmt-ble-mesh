/*
 * db.h - CSDL SQLite cuc bo: noi luu chinh tren may + bo dem khi mat mang.
 * Moi luong mo 1 ket noi rieng (db_open) de an toan da luong.
 */
#ifndef DB_H
#define DB_H

#include <stdint.h>
#include "gtmt_proto.h"

typedef struct sqlite3 sqlite3;

typedef struct {
  int64_t  id;
  char     device_id[20];
  uint32_t boot_count, meas_seq, uptime_ms;
  char     sensor[8];     /* "si7021" | "dht22" */
  double   temp_c, rh;
  int      status;        /* 0 = OK, khac 0 = loi (temp/rh = NULL) */
  char     ts_pc[32];
} meas_row_t;

typedef struct {
  int64_t  id;
  char     device_id[20];
  gtmt_cfg_t cfg;
  char     ts_pc[32];
} cfg_row_t;

sqlite3 *db_open(const char *path);
void     db_close(sqlite3 *db);

/* Luu 1 goi DATA thanh 2 ban ghi (moi cam bien 1 dong).
 * Tra ve so dong them moi; trung (cung device/boot/seq/sensor) thi bo qua. -1 neu loi */
int db_insert_data(sqlite3 *db, const char *device_id, const gtmt_data_t *d, const char *ts);
int db_insert_cfg(sqlite3 *db, const char *device_id, const gtmt_cfg_t *c, const char *ts);

int db_fetch_unsynced(sqlite3 *db, meas_row_t *rows, int max);
int db_fetch_unsynced_cfg(sqlite3 *db, cfg_row_t *rows, int max);
int db_mark_synced(sqlite3 *db, const char *table, const int64_t *ids, int n);

/* Truy van / thong ke, in thang ra man hinh */
void db_print_recent(sqlite3 *db, const char *sensor, int minutes, int limit);
void db_print_stats(sqlite3 *db, int minutes);
/* Chay lai bo loc + kiem tra cheo (crosscheck.c) tren so lieu da luu. minutes = 0: tat ca */
void db_replay_crosscheck(sqlite3 *db, int minutes);

/* So ban ghi cua 1 thiet bi: tong, da dong bo, bi trung da bo qua */
void db_counts(sqlite3 *db, const char *device_id, long *total, long *synced);
long db_duplicate_count(void);
/* Danh dau toan bo ban ghi cua thiet bi la chua dong bo -> uploader gui lai
 * (server bo qua ban ghi trung nho khoa UNIQUE nen an toan) */
int  db_mark_unsynced(sqlite3 *db, const char *device_id);

#endif
