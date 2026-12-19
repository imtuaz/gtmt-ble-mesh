/*
 * app_config.h - Cau hinh he thong, luu trong NVM3 (flash) -> giu nguyen sau khi reset.
 */
#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#include "gtmt_proto.h"

extern gtmt_cfg_t g_cfg;

/* Doc cau hinh tu NVM3; neu chua co / bi hong thi nap gia tri mac dinh */
void app_config_load(void);
/* Luu g_cfg xuong NVM3. Tra ve 0 neu thanh cong */
int  app_config_save(void);
/* Tang va tra ve so lan khoi dong (luu NVM3) */
uint32_t app_config_next_boot_count(void);

#endif
