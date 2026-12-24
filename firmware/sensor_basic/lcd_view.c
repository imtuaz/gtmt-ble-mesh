/*
 * lcd_view.c - Ve man hinh. Chi goi khi co du lieu moi / doi cau hinh / doi trang thai PC,
 * khong ve lien tuc -> khong chiem CPU cua vong lap chinh.
 *
 * Bo cuc (font 6x8, 21 ky tu x 16 dong):
 *   GTMT-1A2B      PC:OK
 *   ---------------------
 *   HTU21 (I2C)
 *    T: 25.31 C
 *    H: 60.12 %
 *   DHT22 (1-Wire)
 *    T: 25.10 C
 *    H: 58.40 %
 *   ---------------------
 *   Chu ky do : 5 s
 *   Quang ba  : 1000 ms
 *   Loc: AVG x4
 *   Seq: 123  Boot: 7
 *   Err I2C:0 DHT:0 UART:0
 *   Dung HTU21: 25.31 C          (con duoc dung sau khi kiem tra cheo)
 */
#include "lcd_view.h"
#include "dht22_drv.h"
#include "crosscheck.h"

#include <stdio.h>
#include "sl_board_control.h"
#include "dmd.h"
#include "glib.h"

static GLIB_Context_t glib;

void lcd_view_init(void)
{
  sl_board_enable_display();
  DMD_init(0);
  GLIB_contextInit(&glib);
  glib.backgroundColor = White;
  glib.foregroundColor = Black;
  GLIB_setFont(&glib, (GLIB_Font_t *)&GLIB_FontNarrow6x8);
  GLIB_clear(&glib);
  GLIB_drawStringOnLine(&glib, "Dang khoi dong...", 0, GLIB_ALIGN_LEFT, 2, 2, true);
  DMD_updateDisplay();
}

static void line(int n, const char *s)
{
  GLIB_drawStringOnLine(&glib, s, n, GLIB_ALIGN_LEFT, 2, 2, true);
}

/* Ghi gia tri x100 thanh chuoi "-12.34"; doi sang do F neu can */
static void fmt_temp(char *out, size_t sz, int16_t t100, uint8_t unit)
{
  int32_t v = t100;
  if (unit) {
    v = v * 9 / 5 + 3200;
  }
  const char *sign = (v < 0) ? "-" : "";
  if (v < 0) {
    v = -v;
  }
  snprintf(out, sz, " T: %s%ld.%02ld %c", sign, (long)(v / 100), (long)(v % 100), unit ? 'F' : 'C');
}

static void sensor_block(int *ln, const char *title, uint8_t st, int16_t t, uint16_t h,
                         uint8_t unit)
{
  char s[24];
  line((*ln)++, title);
  if (st == SENS_OK) {
    fmt_temp(s, sizeof(s), t, unit);
    line((*ln)++, s);
    snprintf(s, sizeof(s), " H: %u.%02u %%", h / 100, h % 100);
    line((*ln)++, s);
  } else if (st == SENS_DISABLED) {
    line((*ln)++, " (da tat)");
    line((*ln)++, "");
  } else {
    static const char *names[] = { "OK", "TAT", "KHONG TRA LOI", "TIMEOUT", "SAI CRC",
                                   "NGOAI DAI", "DANG DO", "LECH CON KIA" };
    snprintf(s, sizeof(s), " LOI: %s", st < 8 ? names[st] : "?");
    line((*ln)++, s);
    line((*ln)++, "");
  }
}

void lcd_view_render(const lcd_model_t *m)
{
  char s[24];
  int  ln = 0;
  static const char *fname[] = { "KHONG", "AVG", "MEDIAN" };

  GLIB_clear(&glib);

  snprintf(s, sizeof(s), "%-14s PC:%s", m->name, m->pc_online ? "OK" : "--");
  line(ln++, s);
  line(ln++, "---------------------");

  if (m->data) {
    sensor_block(&ln, "HTU21 (I2C)", m->data->si_status, m->data->si_t, m->data->si_rh,
                 m->cfg->temp_unit);
    sensor_block(&ln, dht22_model() == 11 ? "DHT11 (1-Wire)" : "DHT22 (1-Wire)", m->data->dht_status, m->data->dht_t, m->data->dht_rh,
                 m->cfg->temp_unit);
  } else {
    line(ln++, "Chua co du lieu");
    ln += 5;
  }

  line(ln++, "---------------------");
  snprintf(s, sizeof(s), "Chu ky do : %u s", m->cfg->period_s);
  line(ln++, s);
  snprintf(s, sizeof(s), "Quang ba  : %u ms", m->cfg->adv_interval_ms);
  line(ln++, s);
  snprintf(s, sizeof(s), "Loc: %s x%u", fname[m->cfg->filter_mode <= 2 ? m->cfg->filter_mode : 0],
           m->cfg->filter_n);
  line(ln++, s);
  if (m->data) {
    snprintf(s, sizeof(s), "Seq:%lu Boot:%lu", (unsigned long)m->data->meas_seq,
             (unsigned long)m->data->boot_count);
    line(ln++, s);
  } else {
    ln++;
  }
  snprintf(s, sizeof(s), "Err I:%lu D:%lu U:%lu", (unsigned long)m->err_si,
           (unsigned long)m->err_dht, (unsigned long)m->err_uart);
  line(ln++, s);
  if (m->data) {
    if (m->use == XC_NONE) {
      int both = m->data->si_status == SENS_OK && m->data->dht_status == SENS_OK;
      line(ln++, both ? "HAI CON LECH NHAU" : "Khong con nao tot");
    } else {
      char t[16];
      fmt_temp(t, sizeof(t), m->use_t, m->cfg->temp_unit);      /* " T: 25.31 C" */
      snprintf(s, sizeof(s), "Dung %s:%s", m->use == XC_HTU21 ? "HTU21" : "DHT22", t + 3);
      line(ln++, s);
    }
  }

  DMD_updateDisplay();
}
