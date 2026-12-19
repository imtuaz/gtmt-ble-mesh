/*
 * cloud.c - Client REST cho Supabase bang WinHTTP.
 *
 *   POST /auth/v1/token?grant_type=password       dang nhap -> access_token (JWT)
 *   POST /auth/v1/token?grant_type=refresh_token  lam moi token
 *   POST /rest/v1/measurements?on_conflict=...    ghi theo lo, bo qua ban ghi trung
 *   GET  /rest/v1/measurements?...                truy van / loc
 *   GET  /rest/v1/stats_hourly?...                thong ke theo gio (VIEW tren server)
 *
 * Moi request deu co header apikey + Authorization: Bearer <JWT>.
 * Bang tren server bat Row Level Security: chi tai khoan da dang nhap moi doc/ghi duoc.
 */
#define _CRT_SECURE_NO_WARNINGS
#include "cloud.h"
#include "util.h"

#include <windows.h>
#include <winhttp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TOKEN_MAX 4096

static char  host[200];
static char  apikey[400];
static char  email[120];
static char  password[120];
static int   enabled;

static HINTERNET session;
static CRITICAL_SECTION cs;

static char     access_token[TOKEN_MAX];
static char     refresh_token[512];
static uint64_t token_expire_ms;

/* ------------------------------------------------------------------ */
static wchar_t *to_wide(const char *s)
{
  int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
  wchar_t *w = (wchar_t *)malloc((size_t)n * sizeof(wchar_t));
  MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
  return w;
}

/* Gui 1 request HTTPS. Tra ve ma HTTP (vd 200, 201, 401) hoac -1 neu loi mang */
static int http_req(const char *method, const char *path, const char *headers,
                    const char *body, char *resp, size_t resp_sz,
                    char *content_range, size_t cr_sz)
{
  int status = -1;
  if (resp && resp_sz) {
    resp[0] = 0;
  }
  if (content_range && cr_sz) {
    content_range[0] = 0;
  }

  wchar_t *whost = to_wide(host), *wpath = to_wide(path), *wmethod = to_wide(method);
  wchar_t *wheaders = to_wide(headers);
  HINTERNET conn = WinHttpConnect(session, whost, INTERNET_DEFAULT_HTTPS_PORT, 0);
  HINTERNET req = NULL;
  if (!conn) {
    goto done;
  }
  req = WinHttpOpenRequest(conn, wmethod, wpath, NULL, WINHTTP_NO_REFERER,
                           WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
  if (!req) {
    goto done;
  }
  DWORD blen = body ? (DWORD)strlen(body) : 0;
  if (!WinHttpSendRequest(req, wheaders, (DWORD)-1L, (LPVOID)body, blen, blen, 0)
      || !WinHttpReceiveResponse(req, NULL)) {
    goto done;
  }

  DWORD code = 0, sz = sizeof(code);
  WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                      WINHTTP_HEADER_NAME_BY_INDEX, &code, &sz, WINHTTP_NO_HEADER_INDEX);
  status = (int)code;

  if (content_range && cr_sz) {
    wchar_t wcr[128];
    DWORD csz = sizeof(wcr);
    if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CUSTOM, L"Content-Range", wcr, &csz,
                            WINHTTP_NO_HEADER_INDEX)) {
      WideCharToMultiByte(CP_UTF8, 0, wcr, -1, content_range, (int)cr_sz, NULL, NULL);
    }
  }

  size_t used = 0;
  for (;;) {
    DWORD avail = 0, got = 0;
    if (!WinHttpQueryDataAvailable(req, &avail) || avail == 0) {
      break;
    }
    char tmp[4096];
    if (avail > sizeof(tmp)) {
      avail = sizeof(tmp);
    }
    if (!WinHttpReadData(req, tmp, avail, &got) || got == 0) {
      break;
    }
    if (resp && used + 1 < resp_sz) {
      size_t c = got;
      if (used + c + 1 > resp_sz) {
        c = resp_sz - used - 1;
      }
      memcpy(resp + used, tmp, c);
      used += c;
      resp[used] = 0;
    }
  }

done:
  if (req) WinHttpCloseHandle(req);
  if (conn) WinHttpCloseHandle(conn);
  free(whost);
  free(wpath);
  free(wmethod);
  free(wheaders);
  return status;
}

/* Lay gia tri "key": trong doan JSON [s, end). Chuoi -> bo ngoac kep. */
static int json_get(const char *s, const char *end, const char *key, char *out, size_t sz)
{
  char pat[64];
  snprintf(pat, sizeof(pat), "\"%s\":", key);
  size_t pl = strlen(pat);
  for (const char *p = s; p + pl <= end; p++) {
    if (memcmp(p, pat, pl) != 0) {
      continue;
    }
    p += pl;
    while (p < end && *p == ' ') {
      p++;
    }
    size_t n = 0;
    if (*p == '"') {
      p++;
      while (p < end && *p != '"' && n + 1 < sz) {
        out[n++] = *p++;
      }
    } else {
      while (p < end && *p != ',' && *p != '}' && n + 1 < sz) {
        out[n++] = *p++;
      }
    }
    out[n] = 0;
    return 1;
  }
  out[0] = 0;
  return 0;
}

static void json_escape(const char *in, char *out, size_t sz)
{
  size_t n = 0;
  for (; *in && n + 2 < sz; in++) {
    if (*in == '"' || *in == '\\') {
      out[n++] = '\\';
    }
    out[n++] = *in;
  }
  out[n] = 0;
}

/* ------------------------------------------------------------------ */
static int auth_request(const char *grant, const char *body)
{
  char path[96], headers[600];
  static char resp[8192];
  snprintf(path, sizeof(path), "/auth/v1/token?grant_type=%s", grant);
  snprintf(headers, sizeof(headers), "apikey: %s\r\nContent-Type: application/json\r\n", apikey);
  int st = http_req("POST", path, headers, body, resp, sizeof(resp), NULL, 0);
  if (st != 200) {
    log_msg("WARN", "Dang nhap Supabase that bai (HTTP %d) %.200s", st, resp);
    return -1;
  }
  const char *end = resp + strlen(resp);
  char exp[16];
  json_get(resp, end, "access_token", access_token, sizeof(access_token));
  json_get(resp, end, "refresh_token", refresh_token, sizeof(refresh_token));
  json_get(resp, end, "expires_in", exp, sizeof(exp));
  int secs = atoi(exp);
  if (secs <= 0) {
    secs = 3600;
  }
  token_expire_ms = now_ms() + (uint64_t)(secs - 60) * 1000u;  /* lam moi som 60 s */
  return access_token[0] ? 0 : -1;
}

static int login(void)
{
  char e[200], p[200], body[500];
  json_escape(email, e, sizeof(e));
  json_escape(password, p, sizeof(p));
  snprintf(body, sizeof(body), "{\"email\":\"%s\",\"password\":\"%s\"}", e, p);
  int r = auth_request("password", body);
  if (r == 0) {
    log_msg("INFO", "Da dang nhap Supabase");
  }
  return r;
}

static int ensure_token(void)
{
  if (access_token[0] && now_ms() < token_expire_ms) {
    return 0;
  }
  if (refresh_token[0]) {
    char body[700];
    snprintf(body, sizeof(body), "{\"refresh_token\":\"%s\"}", refresh_token);
    if (auth_request("refresh_token", body) == 0) {
      log_msg("INFO", "Da lam moi token");
      return 0;
    }
  }
  access_token[0] = 0;
  return login();
}

/* Request toi REST API co xac thuc; tu dang nhap lai 1 lan neu bi 401 */
static int rest_req(const char *method, const char *path, const char *extra_headers,
                    const char *body, char *resp, size_t resp_sz, char *cr, size_t cr_sz)
{
  int st = -1;
  EnterCriticalSection(&cs);
  for (int attempt = 0; attempt < 2; attempt++) {
    if (ensure_token() != 0) {
      st = -1;
      break;
    }
    size_t hsz = strlen(access_token) + strlen(apikey) + 512;
    char *headers = (char *)malloc(hsz);
    snprintf(headers, hsz, "apikey: %s\r\nAuthorization: Bearer %s\r\n"
             "Content-Type: application/json\r\n%s", apikey, access_token,
             extra_headers ? extra_headers : "");
    st = http_req(method, path, headers, body, resp, resp_sz, cr, cr_sz);
    free(headers);
    if (st != 401) {
      break;
    }
    log_msg("WARN", "Token bi tu choi (401), dang nhap lai");
    access_token[0] = 0;
    refresh_token[0] = 0;
  }
  LeaveCriticalSection(&cs);
  return st;
}

/* ------------------------------------------------------------------ */
int cloud_init(const char *url, const char *key, const char *em, const char *pw)
{
  InitializeCriticalSection(&cs);
  enabled = 0;
  if (!url[0] || !key[0] || !em[0]) {
    log_msg("WARN", "Chua cau hinh Supabase trong config.ini -> chi luu SQLite cuc bo");
    return -1;
  }
  const char *h = strstr(url, "://");
  h = h ? h + 3 : url;
  snprintf(host, sizeof(host), "%s", h);
  char *slash = strchr(host, '/');
  if (slash) {
    *slash = 0;
  }
  snprintf(apikey, sizeof(apikey), "%s", key);
  snprintf(email, sizeof(email), "%s", em);
  snprintf(password, sizeof(password), "%s", pw);

  session = WinHttpOpen(L"gtmt-pc/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session) {
    return -1;
  }
  WinHttpSetTimeouts(session, 5000, 5000, 10000, 10000);
  enabled = 1;
  return 0;
}

int cloud_enabled(void) { return enabled; }

int cloud_upload_measurements(const meas_row_t *rows, int n)
{
  if (!enabled || n <= 0) {
    return enabled ? 0 : -1;
  }
  size_t cap = (size_t)n * 320 + 16;
  char *body = (char *)malloc(cap);
  size_t len = 0;
  len += (size_t)snprintf(body + len, cap - len, "[");
  for (int i = 0; i < n; i++) {
    const meas_row_t *r = &rows[i];
    char t[24] = "null", h[24] = "null";
    if (r->status == 0) {
      snprintf(t, sizeof(t), "%.2f", r->temp_c);
      snprintf(h, sizeof(h), "%.2f", r->rh);
    }
    len += (size_t)snprintf(body + len, cap - len,
      "%s{\"device_id\":\"%s\",\"boot_count\":%lu,\"meas_seq\":%lu,\"sensor\":\"%s\","
      "\"temp_c\":%s,\"rh\":%s,\"status\":%d,\"uptime_ms\":%lu,\"ts_pc\":\"%s\"}",
      i ? "," : "", r->device_id, (unsigned long)r->boot_count, (unsigned long)r->meas_seq,
      r->sensor, t, h, r->status, (unsigned long)r->uptime_ms, r->ts_pc);
  }
  snprintf(body + len, cap - len, "]");

  char resp[1024] = "(chua dang nhap duoc, khong gui)";
  int st = rest_req("POST",
                    "/rest/v1/measurements?on_conflict=device_id,boot_count,meas_seq,sensor",
                    "Prefer: resolution=ignore-duplicates,return=minimal\r\n",
                    body, resp, sizeof(resp), NULL, 0);
  free(body);
  if (st == 201 || st == 200 || st == 204) {
    return 0;
  }
  log_msg("WARN", "Upload that bai (HTTP %d) %.200s", st, resp);
  return -1;
}

int cloud_upload_cfg(const cfg_row_t *rows, int n)
{
  if (!enabled || n <= 0) {
    return enabled ? 0 : -1;
  }
  size_t cap = (size_t)n * 260 + 16;
  char *body = (char *)malloc(cap);
  size_t len = (size_t)snprintf(body, cap, "[");
  for (int i = 0; i < n; i++) {
    const cfg_row_t *r = &rows[i];
    len += (size_t)snprintf(body + len, cap - len,
      "%s{\"device_id\":\"%s\",\"period_s\":%u,\"adv_interval_ms\":%u,\"filter_mode\":%u,"
      "\"filter_n\":%u,\"sensor_mask\":%u,\"temp_unit\":%u,\"ts_pc\":\"%s\"}",
      i ? "," : "", r->device_id, r->cfg.period_s, r->cfg.adv_interval_ms, r->cfg.filter_mode,
      r->cfg.filter_n, r->cfg.sensor_mask, r->cfg.temp_unit, r->ts_pc);
  }
  snprintf(body + len, cap - len, "]");
  char resp[1024];
  int st = rest_req("POST", "/rest/v1/config_events", "Prefer: return=minimal\r\n",
                    body, resp, sizeof(resp), NULL, 0);
  free(body);
  if (st == 201 || st == 200 || st == 204) {
    return 0;
  }
  log_msg("WARN", "Upload cau hinh that bai (HTTP %d) %.200s", st, resp);
  return -1;
}

/* Duyet tung object {...} trong mang JSON */
#define FOR_EACH_OBJ(buf, o, e) \
  for (const char *o = strchr(buf, '{'), *e = o ? strchr(o, '}') : NULL; \
       o && e; o = strchr(e, '{'), e = o ? strchr(o, '}') : NULL)

void cloud_print_recent(const char *sensor, int minutes, int limit)
{
  if (!enabled) {
    con_printf("Cloud chua duoc cau hinh.\n");
    return;
  }
  char since[40], path[400];
  iso_utc_now(since, sizeof(since), minutes);
  snprintf(path, sizeof(path),
           "/rest/v1/measurements?select=ts_pc,sensor,boot_count,meas_seq,temp_c,rh,status"
           "&ts_pc=gte.%s&order=ts_pc.desc&limit=%d%s%s",
           since, limit, sensor[0] ? "&sensor=eq." : "", sensor);
  static char resp[256 * 1024];
  int st = rest_req("GET", path, NULL, NULL, resp, sizeof(resp), NULL, 0);
  if (st != 200) {
    con_printf("Truy van cloud that bai (HTTP %d)\n", st);
    return;
  }
  con_lock();
  printf("\n[CLOUD] %-24s %-7s %5s %6s %8s %8s %s\n", "Thoi gian (UTC)", "CB", "Boot", "Seq",
         "T (C)", "RH (%)", "TT");
  int n = 0;
  FOR_EACH_OBJ(resp, o, e) {
    char ts[40], sn[12], b[12], q[12], t[16], h[16], s[8];
    json_get(o, e, "ts_pc", ts, sizeof(ts));
    json_get(o, e, "sensor", sn, sizeof(sn));
    json_get(o, e, "boot_count", b, sizeof(b));
    json_get(o, e, "meas_seq", q, sizeof(q));
    json_get(o, e, "temp_c", t, sizeof(t));
    json_get(o, e, "rh", h, sizeof(h));
    json_get(o, e, "status", s, sizeof(s));
    printf("[CLOUD] %-24.24s %-7s %5s %6s %8s %8s %s\n", ts, sn, b, q, t, h, s);
    n++;
  }
  printf("(%d ban ghi tu cloud)\n", n);
  con_unlock();
}

void cloud_print_hourly(int hours)
{
  if (!enabled) {
    con_printf("Cloud chua duoc cau hinh.\n");
    return;
  }
  char since[40], path[300];
  iso_utc_now(since, sizeof(since), hours * 60);
  snprintf(path, sizeof(path),
           "/rest/v1/stats_hourly?select=*&hour=gte.%s&order=hour.desc,sensor.asc", since);
  static char resp[128 * 1024];
  int st = rest_req("GET", path, NULL, NULL, resp, sizeof(resp), NULL, 0);
  if (st != 200) {
    con_printf("Truy van thong ke cloud that bai (HTTP %d)\n", st);
    return;
  }
  con_lock();
  printf("\n[CLOUD] Thong ke theo gio (%d gio gan nhat)\n", hours);
  printf("%-22s %-7s %5s %4s %7s %7s %7s %7s\n", "Gio (UTC)", "CB", "N", "Loi", "Tmin",
         "Tmax", "Ttb", "RHtb");
  FOR_EACH_OBJ(resp, o, e) {
    char hr[40], sn[12], n[12], ne[12], a[16], b[16], c[16], d[16];
    json_get(o, e, "hour", hr, sizeof(hr));
    json_get(o, e, "sensor", sn, sizeof(sn));
    json_get(o, e, "n", n, sizeof(n));
    json_get(o, e, "n_err", ne, sizeof(ne));
    json_get(o, e, "t_min", a, sizeof(a));
    json_get(o, e, "t_max", b, sizeof(b));
    json_get(o, e, "t_avg", c, sizeof(c));
    json_get(o, e, "rh_avg", d, sizeof(d));
    printf("%-22.19s %-7s %5s %4s %7.7s %7.7s %7.7s %7.7s\n", hr, sn, n, ne, a, b, c, d);
  }
  con_unlock();
}

long cloud_count(const char *device_id)
{
  if (!enabled) {
    return -1;
  }
  char path[200], cr[128];
  snprintf(path, sizeof(path), "/rest/v1/measurements?select=id&device_id=eq.%s", device_id);
  char resp[512];
  int st = rest_req("GET", path, "Prefer: count=exact\r\nRange: 0-0\r\n", NULL,
                    resp, sizeof(resp), cr, sizeof(cr));
  if (st != 200 && st != 206) {
    return -1;
  }
  const char *slash = strchr(cr, '/');   /* "0-0/1234" hoac "* /0" */
  return slash ? atol(slash + 1) : -1;
}
