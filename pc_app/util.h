/*
 * util.h - Tien ich chung: doc config.ini, ghi log, thoi gian, in ra console an toan da luong.
 */
#ifndef UTIL_H
#define UTIL_H

#include <stdint.h>
#include <stddef.h>

typedef struct {
  char com_port[32];
  int  baud;
  char db_path[260];
  char log_path[260];
  char supabase_url[200];      /* vd https://abcd.supabase.co */
  char supabase_key[400];      /* anon (publishable) key       */
  char supabase_email[120];
  char supabase_password[120];
  char l3_key[40];             /* Cau 3: khoa AES-128 dau cuoi (32 ky tu hex) */
  char mesh_csv[260];          /* Cau 3: file CSV ghi tung lo du lieu Mesh   */
} app_ini_t;

int  ini_load(const char *path, app_ini_t *out);

void log_open(const char *path);
void log_msg(const char *level, const char *fmt, ...);   /* ghi file + (WARN/ERR) ra man hinh */

void con_lock(void);
void con_unlock(void);
void con_printf(const char *fmt, ...);                    /* printf co khoa */

/* Thoi gian UTC dang ISO-8601 "2026-11-26T10:00:00.123Z", lui lai minutes_ago phut */
void iso_utc_now(char *out, size_t sz, int minutes_ago);
/* Thoi gian dia phuong de in log */
void local_time_str(char *out, size_t sz);

uint64_t now_ms(void);

#endif
