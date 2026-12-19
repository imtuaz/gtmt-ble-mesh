/*
 * mesh.h - Phan Cau 3 cua app PC: nhan khung tu Server Mesh qua UART, giai ma L3 (AES-CCM),
 * giai nen, luu SQLite (-> Supabase nhu Cau 1) va tinh thong ke danh gia (mat goi, do tre, nen).
 */
#ifndef MESH_H
#define MESH_H

#include <stdint.h>
#include <stddef.h>

typedef struct sqlite3 sqlite3;

/* key_hex: 32 ky tu hex (config.ini: l3_key). Tra ve 0 neu OK. csv_path: log tung lo du lieu */
int  mesh_init(sqlite3 *db, const char *key_hex, const char *csv_path);

/* Goi tu luong serial */
void mesh_on_data(const uint8_t *p, size_t len);    /* payload CMD_MESH_DATA  */
void mesh_on_stats(const uint8_t *p, size_t len);   /* payload CMD_MESH_STATS */
void mesh_on_info(const uint8_t *p, size_t len);    /* payload CMD_MESH_INFO  */

void mesh_set_live(int on);
void mesh_print_status(void);
void mesh_reset_local(void);

#endif
