/*
 * link.h - Ket noi UART voi EFR32: tu mo cong, heartbeat, tu ket noi lai, gui lenh co ACK.
 * Chay trong 1 luong rieng.
 */
#ifndef LINK_H
#define LINK_H

#include <stdint.h>
#include <stddef.h>
#include "gtmt_proto.h"

typedef struct {
  /* goi tu luong serial */
  void (*on_data)(const char *device_id, const gtmt_data_t *d);
  void (*on_cfg)(const char *device_id, const gtmt_cfg_t *c);
  void (*on_state)(int connected);
  /* Cau 3 (board Server Mesh) */
  void (*on_mesh_data)(const uint8_t *p, size_t len);
  void (*on_mesh_stats)(const uint8_t *p, size_t len);
  void (*on_mesh_info)(const uint8_t *p, size_t len);
  /* So goc truoc khi loc, den ngay truoc on_data cua cung lan do */
  void (*on_raw)(const gtmt_raw_t *r);
} link_callbacks_t;

void link_start(const char *com_port, int baud, const link_callbacks_t *cb);
void link_stop(void);

int  link_connected(void);
/* Ma thiet bi (16 ky tu hex) hoac "" neu chua biet */
void link_device_id(char *out, size_t sz);
/* Lay cau hinh dong bo gan nhat. Tra ve 0 neu chua co */
int  link_get_cfg(gtmt_cfg_t *out);

/* Gui lenh va doi ACK: thu lai toi da 3 lan, moi lan cho 300 ms.
 * Tra ve 0 = ACK, >0 = ma loi NACK, -1 = het thoi gian, -2 = chua ket noi */
int  link_command(uint8_t cmd, const uint8_t *payload, uint8_t len);

typedef struct {
  uint32_t frames_rx, crc_err, nack, retries, reconnects;
} link_stats_t;
void link_get_stats(link_stats_t *s);

#endif
