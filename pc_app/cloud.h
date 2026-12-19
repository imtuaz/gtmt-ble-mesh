/*
 * cloud.h - Day/doc du lieu len Supabase (PostgreSQL tren cloud) qua REST API (HTTPS).
 * Dung WinHTTP co san trong Windows -> khong can cai them thu vien.
 *
 * Xac thuc: dang nhap Supabase Auth bang email/mat khau -> nhan access token (JWT)
 * -> gui kem moi request. Token sap het han thi tu lam moi (refresh token).
 */
#ifndef CLOUD_H
#define CLOUD_H

#include "db.h"

int  cloud_init(const char *url, const char *anon_key, const char *email, const char *password);
int  cloud_enabled(void);

/* Upload: 0 = thanh cong, -1 = loi mang/server (se thu lai) */
int  cloud_upload_measurements(const meas_row_t *rows, int n);
int  cloud_upload_cfg(const cfg_row_t *rows, int n);

/* Truy van tu cloud, in ra man hinh */
void cloud_print_recent(const char *sensor, int minutes, int limit);
void cloud_print_hourly(int hours);
/* So ban ghi tren cloud cua 1 thiet bi, -1 neu loi */
long cloud_count(const char *device_id);

#endif
