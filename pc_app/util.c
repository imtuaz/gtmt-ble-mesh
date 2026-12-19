#define _CRT_SECURE_NO_WARNINGS
#include "util.h"

#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

static CRITICAL_SECTION con_cs;
static CRITICAL_SECTION log_cs;
static FILE *log_fp;
static int   cs_ready;

static void ensure_cs(void)
{
  if (!cs_ready) {
    InitializeCriticalSection(&con_cs);
    InitializeCriticalSection(&log_cs);
    cs_ready = 1;
  }
}

static char *trim(char *s)
{
  while (isspace((unsigned char)*s)) {
    s++;
  }
  char *e = s + strlen(s);
  while (e > s && isspace((unsigned char)e[-1])) {
    *--e = 0;
  }
  return s;
}

int ini_load(const char *path, app_ini_t *c)
{
  memset(c, 0, sizeof(*c));
  strcpy(c->com_port, "COM3");
  c->baud = 115200;
  strcpy(c->db_path, "gtmt.db");
  strcpy(c->log_path, "gtmt.log");
  strcpy(c->mesh_csv, "mesh_log.csv");

  FILE *f = fopen(path, "r");
  if (!f) {
    return -1;
  }
  char line[600];
  while (fgets(line, sizeof(line), f)) {
    char *s = trim(line);
    if (*s == 0 || *s == '#' || *s == ';' || *s == '[') {
      continue;
    }
    char *eq = strchr(s, '=');
    if (!eq) {
      continue;
    }
    *eq = 0;
    char *k = trim(s), *v = trim(eq + 1);
#define SETS(name) if (strcmp(k, #name) == 0) { snprintf(c->name, sizeof(c->name), "%s", v); continue; }
    SETS(com_port)
    SETS(db_path)
    SETS(log_path)
    SETS(supabase_url)
    SETS(supabase_key)
    SETS(supabase_email)
    SETS(supabase_password)
    SETS(l3_key)
    SETS(mesh_csv)
#undef SETS
    if (strcmp(k, "baud") == 0) {
      c->baud = atoi(v);
    }
  }
  fclose(f);
  /* bo dau '/' cuoi URL */
  size_t n = strlen(c->supabase_url);
  while (n > 0 && c->supabase_url[n - 1] == '/') {
    c->supabase_url[--n] = 0;
  }
  return 0;
}

void log_open(const char *path)
{
  ensure_cs();
  log_fp = fopen(path, "a");
}

void local_time_str(char *out, size_t sz)
{
  SYSTEMTIME t;
  GetLocalTime(&t);
  snprintf(out, sz, "%04d-%02d-%02d %02d:%02d:%02d.%03d", t.wYear, t.wMonth, t.wDay,
           t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
}

void log_msg(const char *level, const char *fmt, ...)
{
  ensure_cs();
  char msg[1024], ts[40];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(msg, sizeof(msg), fmt, ap);
  va_end(ap);
  local_time_str(ts, sizeof(ts));

  EnterCriticalSection(&log_cs);
  if (log_fp) {
    fprintf(log_fp, "%s [%s] %s\n", ts, level, msg);
    fflush(log_fp);
  }
  LeaveCriticalSection(&log_cs);

  if (strcmp(level, "INFO") != 0) {
    con_printf("[%s] %s\n", level, msg);
  }
}

void con_lock(void)   { ensure_cs(); EnterCriticalSection(&con_cs); }
void con_unlock(void) { LeaveCriticalSection(&con_cs); }

void con_printf(const char *fmt, ...)
{
  con_lock();
  va_list ap;
  va_start(ap, fmt);
  vprintf(fmt, ap);
  va_end(ap);
  fflush(stdout);
  con_unlock();
}

void iso_utc_now(char *out, size_t sz, int minutes_ago)
{
  FILETIME ft;
  GetSystemTimeAsFileTime(&ft);
  ULARGE_INTEGER u;
  u.LowPart = ft.dwLowDateTime;
  u.HighPart = ft.dwHighDateTime;
  u.QuadPart -= (ULONGLONG)minutes_ago * 60ULL * 10000000ULL;   /* don vi 100 ns */
  ft.dwLowDateTime = u.LowPart;
  ft.dwHighDateTime = u.HighPart;
  SYSTEMTIME t;
  FileTimeToSystemTime(&ft, &t);
  snprintf(out, sz, "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", t.wYear, t.wMonth, t.wDay,
           t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
}

uint64_t now_ms(void)
{
  return GetTickCount64();
}
