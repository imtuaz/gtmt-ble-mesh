/*
 * link.c - Luong serial.
 *
 *  - Mo cong COM; that bai -> thu lai moi 2 s (rut cap / cam lai deu tu phuc hoi)
 *  - Doc byte -> bo tach khung (gtmt_proto.h) -> kiem CRC16 -> xu ly
 *  - Heartbeat: gui PING moi 2 s; 6 s khong nhan duoc khung nao -> coi la mat ket noi,
 *    dong cong va mo lai
 *  - Vua ket noi (lai): gui PING + GET_CFG de dong bo cau hinh tu MCU
 *  - Lenh co ACK: cho 300 ms, gui lai toi da 3 lan
 */
#define _CRT_SECURE_NO_WARNINGS
#include "link.h"
#include "util.h"
#include "gtmt_mesh.h"

#include <windows.h>
#include <stdio.h>
#include <string.h>

#define HEARTBEAT_MS     2000
#define LINK_TIMEOUT_MS  6000
#define REOPEN_MS        2000
#define ACK_TIMEOUT_MS   300
#define ACK_RETRIES      3

static char              port_name[40];
static int               port_baud;
static link_callbacks_t  cbs;
static HANDLE            h_port = INVALID_HANDLE_VALUE;
static HANDLE            h_thread;
static volatile LONG     running;
static volatile LONG     connected;
static CRITICAL_SECTION  cs;        /* bao ve h_port, tx_seq, pending, device info */
static uint8_t           tx_seq;

static char              dev_id[20];
static gtmt_cfg_t        cur_cfg;
static int               have_cfg;

static HANDLE            ack_event;
static int               pending_seq = -1;
static int               pending_result;

static link_stats_t      stats;

/* ------------------------------------------------------------------ */
static HANDLE open_port(void)
{
  char path[64];
  snprintf(path, sizeof(path), "\\\\.\\%s", port_name);   /* can cho COM10 tro len */
  HANDLE h = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, NULL);
  if (h == INVALID_HANDLE_VALUE) {
    return h;
  }
  DCB dcb;
  memset(&dcb, 0, sizeof(dcb));
  dcb.DCBlength = sizeof(dcb);
  GetCommState(h, &dcb);
  dcb.BaudRate = (DWORD)port_baud;
  dcb.ByteSize = 8;
  dcb.Parity = NOPARITY;
  dcb.StopBits = ONESTOPBIT;
  dcb.fBinary = TRUE;
  dcb.fOutxCtsFlow = FALSE;
  dcb.fRtsControl = RTS_CONTROL_ENABLE;
  dcb.fDtrControl = DTR_CONTROL_ENABLE;
  dcb.fOutX = dcb.fInX = FALSE;
  if (!SetCommState(h, &dcb)) {
    CloseHandle(h);
    return INVALID_HANDLE_VALUE;
  }
  /* ReadFile tra ve ngay neu co byte, neu khong cho toi da 50 ms */
  COMMTIMEOUTS to = { MAXDWORD, MAXDWORD, 50, 0, 200 };
  SetCommTimeouts(h, &to);
  PurgeComm(h, PURGE_RXCLEAR | PURGE_TXCLEAR);
  return h;
}

static int write_frame(uint8_t cmd, const uint8_t *pl, uint8_t len, uint8_t *seq_out)
{
  uint8_t frame[PROTO_MAX_FRAME];
  int ok = 0;
  EnterCriticalSection(&cs);
  uint8_t seq = tx_seq++;
  size_t n = proto_build(frame, seq, cmd, pl, len);
  if (h_port != INVALID_HANDLE_VALUE && n > 0) {
    DWORD written = 0;
    ok = WriteFile(h_port, frame, (DWORD)n, &written, NULL) && written == n;
  }
  LeaveCriticalSection(&cs);
  if (seq_out) {
    *seq_out = seq;
  }
  return ok ? 0 : -1;
}

static void set_connected(int c)
{
  if (InterlockedExchange(&connected, c) != c) {
    log_msg(c ? "INFO" : "WARN", c ? "Da ket noi %s" : "Mat ket noi voi %s", port_name);
    if (c) {
      con_printf(">> Da ket noi thiet bi qua %s\n", port_name);
    }
    if (cbs.on_state) {
      cbs.on_state(c);
    }
  }
}

static void close_port(void)
{
  EnterCriticalSection(&cs);
  if (h_port != INVALID_HANDLE_VALUE) {
    CloseHandle(h_port);
    h_port = INVALID_HANDLE_VALUE;
  }
  LeaveCriticalSection(&cs);
  set_connected(0);
}

/* ------------------------------------------------------------------ */
static void handle_info(const uint8_t *p, uint8_t len)
{
  if (len < INFO_WIRE_SIZE) {
    return;
  }
  uint64_t uid = (uint64_t)get_u32(p) | ((uint64_t)get_u32(p + 4) << 32);
  EnterCriticalSection(&cs);
  snprintf(dev_id, sizeof(dev_id), "%016llX", (unsigned long long)uid);
  LeaveCriticalSection(&cs);
}

static void handle_frame(const proto_parser_t *p)
{
  stats.frames_rx++;
  switch (p->cmd) {
    case CMD_BOOT:
      handle_info(p->payload, p->len);
      log_msg("INFO", "Thiet bi vua khoi dong (boot_count=%lu)",
              (unsigned long)get_u32(p->payload + 8));
      con_printf(">> Thiet bi vua khoi dong lai, boot_count=%lu\n",
                 (unsigned long)get_u32(p->payload + 8));
      break;

    case CMD_PONG:
      handle_info(p->payload, p->len);
      break;

    case CMD_CFG:
      if (p->len == CFG_WIRE_SIZE) {
        gtmt_cfg_t c;
        cfg_decode(p->payload, &c);
        char id[20];
        EnterCriticalSection(&cs);
        cur_cfg = c;
        have_cfg = 1;
        snprintf(id, sizeof(id), "%s", dev_id);
        LeaveCriticalSection(&cs);
        if (cbs.on_cfg) {
          cbs.on_cfg(id, &c);
        }
      }
      break;

    case CMD_DATA:
      if (p->len == DATA_WIRE_SIZE) {
        gtmt_data_t d;
        data_decode(p->payload, &d);
        char id[20];
        EnterCriticalSection(&cs);
        snprintf(id, sizeof(id), "%s", dev_id);
        LeaveCriticalSection(&cs);
        if (id[0] == 0) {
          log_msg("WARN", "Nhan DATA seq=%lu nhung chua biet ma thiet bi -> hoi lai",
                  (unsigned long)d.meas_seq);
          write_frame(CMD_PING, NULL, 0, NULL);
        } else if (cbs.on_data) {
          cbs.on_data(id, &d);
        }
      }
      break;

    case CMD_RAW:
      if (p->len == RAW_WIRE_SIZE && cbs.on_raw) {
        gtmt_raw_t r;
        raw_decode(p->payload, &r);
        cbs.on_raw(&r);
      }
      break;

    case CMD_ACK:
    case CMD_NACK:
      if (p->len >= 2) {
        EnterCriticalSection(&cs);
        if (pending_seq == p->payload[0]) {
          pending_result = (p->cmd == CMD_ACK) ? 0 : (p->payload[1] ? p->payload[1] : 255);
          pending_seq = -1;
          SetEvent(ack_event);
        }
        LeaveCriticalSection(&cs);
        if (p->cmd == CMD_NACK) {
          stats.nack++;
          log_msg("WARN", "MCU tu choi lenh seq=%u, ma loi %u", p->payload[0], p->payload[1]);
        }
      }
      break;

    /* ---- Cau 3: board Server BLE Mesh ---- */
    case CMD_MESH_DATA:
      if (cbs.on_mesh_data) {
        cbs.on_mesh_data(p->payload, p->len);
      }
      break;
    case CMD_MESH_STATS:
      if (cbs.on_mesh_stats) {
        cbs.on_mesh_stats(p->payload, p->len);
      }
      break;
    case CMD_MESH_INFO:
      if (cbs.on_mesh_info) {
        cbs.on_mesh_info(p->payload, p->len);
      }
      break;

    default:
      log_msg("WARN", "Lenh la tu MCU: 0x%02X", p->cmd);
      break;
  }
}

static DWORD WINAPI serial_thread(LPVOID arg)
{
  (void)arg;
  proto_parser_t parser;
  uint64_t last_rx = 0, last_ping = 0, last_try = 0;
  int warned = 0;

  while (running) {
    if (h_port == INVALID_HANDLE_VALUE) {
      if (now_ms() - last_try < REOPEN_MS && last_try != 0) {
        Sleep(100);
        continue;
      }
      last_try = now_ms();
      HANDLE h = open_port();
      if (h == INVALID_HANDLE_VALUE) {
        if (!warned) {
          log_msg("WARN", "Khong mo duoc %s (loi %lu), se thu lai moi %d s", port_name,
                  GetLastError(), REOPEN_MS / 1000);
          warned = 1;
        }
        continue;
      }
      warned = 0;
      EnterCriticalSection(&cs);
      h_port = h;
      LeaveCriticalSection(&cs);
      proto_parser_reset(&parser);
      stats.reconnects++;
      last_rx = now_ms();
      last_ping = 0;
      log_msg("INFO", "Da mo %s, dang dong bo...", port_name);
      write_frame(CMD_PING, NULL, 0, NULL);
      write_frame(CMD_GET_CFG, NULL, 0, NULL);
    }

    uint8_t buf[256];
    DWORD n = 0;
    if (!ReadFile(h_port, buf, sizeof(buf), &n, NULL)) {
      log_msg("WARN", "Loi doc cong %s (loi %lu) - co the da rut cap", port_name, GetLastError());
      close_port();
      continue;
    }
    for (DWORD i = 0; i < n; i++) {
      int r = proto_parser_feed(&parser, buf[i]);
      if (r == 1) {
        last_rx = now_ms();
        set_connected(1);
        handle_frame(&parser);
      } else if (r == -1) {
        stats.crc_err++;
        log_msg("WARN", "Khung sai CRC16 - bo qua");
      }
    }

    uint64_t t = now_ms();
    if (t - last_ping >= HEARTBEAT_MS) {
      last_ping = t;
      if (write_frame(CMD_PING, NULL, 0, NULL) != 0) {
        log_msg("WARN", "Ghi cong that bai");
        close_port();
        continue;
      }
    }
    if (t - last_rx > LINK_TIMEOUT_MS) {
      log_msg("WARN", "Qua %d s khong nhan duoc phan hoi tu MCU", LINK_TIMEOUT_MS / 1000);
      close_port();
    }
  }
  close_port();
  return 0;
}

/* ------------------------------------------------------------------ */
void link_start(const char *com_port, int baud, const link_callbacks_t *cb)
{
  InitializeCriticalSection(&cs);
  ack_event = CreateEventA(NULL, FALSE, FALSE, NULL);
  snprintf(port_name, sizeof(port_name), "%s", com_port);
  port_baud = baud;
  cbs = *cb;
  running = 1;
  h_thread = CreateThread(NULL, 0, serial_thread, NULL, 0, NULL);
}

void link_stop(void)
{
  running = 0;
  if (h_thread) {
    WaitForSingleObject(h_thread, 2000);
    CloseHandle(h_thread);
    h_thread = NULL;
  }
}

int link_connected(void) { return connected; }

void link_device_id(char *out, size_t sz)
{
  EnterCriticalSection(&cs);
  snprintf(out, sz, "%s", dev_id);
  LeaveCriticalSection(&cs);
}

int link_get_cfg(gtmt_cfg_t *out)
{
  EnterCriticalSection(&cs);
  int ok = have_cfg;
  if (ok) {
    *out = cur_cfg;
  }
  LeaveCriticalSection(&cs);
  return ok;
}

int link_command(uint8_t cmd, const uint8_t *payload, uint8_t len)
{
  if (!connected) {
    return -2;
  }
  for (int attempt = 0; attempt < ACK_RETRIES; attempt++) {
    if (attempt > 0) {
      stats.retries++;
      log_msg("WARN", "Khong co ACK cho lenh 0x%02X, gui lai lan %d", cmd, attempt + 1);
    }
    uint8_t frame[PROTO_MAX_FRAME];
    EnterCriticalSection(&cs);
    uint8_t seq = tx_seq++;
    size_t n = proto_build(frame, seq, cmd, payload, len);
    pending_seq = seq;
    ResetEvent(ack_event);
    DWORD written = 0;
    int ok = h_port != INVALID_HANDLE_VALUE
             && WriteFile(h_port, frame, (DWORD)n, &written, NULL) && written == n;
    LeaveCriticalSection(&cs);
    if (!ok) {
      continue;
    }
    if (WaitForSingleObject(ack_event, ACK_TIMEOUT_MS) == WAIT_OBJECT_0) {
      return pending_result;
    }
  }
  EnterCriticalSection(&cs);
  pending_seq = -1;
  LeaveCriticalSection(&cs);
  log_msg("ERR", "Lenh 0x%02X that bai sau %d lan gui", cmd, ACK_RETRIES);
  return -1;
}

void link_get_stats(link_stats_t *s) { *s = stats; }
