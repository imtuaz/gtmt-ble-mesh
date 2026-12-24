/*
 * lcd_view.h - Hien thi len Memory LCD 128x128 cua kit (GLIB + DMD cua SDK).
 */
#ifndef LCD_VIEW_H
#define LCD_VIEW_H

#include <stdint.h>
#include "gtmt_proto.h"

typedef struct {
  const char        *name;      /* ten thiet bi, vd "GTMT-1A2B" */
  const gtmt_cfg_t  *cfg;
  const gtmt_data_t *data;      /* du lieu da loc gan nhat (NULL neu chua co) */
  uint8_t            use;       /* con duoc dung sau khi kiem tra cheo (XC_...) */
  int16_t            use_t;     /* nhiet do chot lai, x100 do C */
  int                pc_online; /* 1 neu PC con gui PING */
  uint32_t           err_si, err_dht, err_uart;
} lcd_model_t;

void lcd_view_init(void);
void lcd_view_render(const lcd_model_t *m);

#endif
