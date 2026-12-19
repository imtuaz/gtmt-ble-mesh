/*
 * app_config.c - Luu/doc cau hinh bang NVM3 (instance mac dinh, da co san trong project BLE).
 * Vung key cho ung dung: 0x00000 - 0x0FFFF (stack BLE dung 0x40000 tro len).
 */
#include "app_config.h"
#include "nvm3_default.h"

#define NVM_KEY_CFG        0x01000
#define NVM_KEY_BOOTCOUNT  0x01001
#define CFG_MAGIC          0x47544D54u  /* "GTMT" */

typedef struct {
  uint32_t magic;
  uint8_t  raw[CFG_WIRE_SIZE];
  uint16_t crc;
} cfg_store_t;

gtmt_cfg_t g_cfg;

static const gtmt_cfg_t cfg_default = {
  .period_s        = 5,
  .adv_interval_ms = 1000,
  .filter_mode     = FILTER_NONE,
  .filter_n        = 4,
  .sensor_mask     = SENSOR_MASK_SI7021 | SENSOR_MASK_DHT22,
  .temp_unit       = 0
};

void app_config_load(void)
{
  cfg_store_t st;
  g_cfg = cfg_default;

  if (nvm3_readData(nvm3_defaultHandle, NVM_KEY_CFG, &st, sizeof(st)) != ECODE_NVM3_OK) {
    return;                                  /* lan dau chay: dung mac dinh */
  }
  if (st.magic != CFG_MAGIC || crc16_ccitt(st.raw, CFG_WIRE_SIZE) != st.crc) {
    return;                                  /* du lieu hong */
  }
  gtmt_cfg_t c;
  cfg_decode(st.raw, &c);
  if (cfg_is_valid(&c)) {
    g_cfg = c;
  }
}

int app_config_save(void)
{
  cfg_store_t st;
  st.magic = CFG_MAGIC;
  cfg_encode(&g_cfg, st.raw);
  st.crc = crc16_ccitt(st.raw, CFG_WIRE_SIZE);
  return nvm3_writeData(nvm3_defaultHandle, NVM_KEY_CFG, &st, sizeof(st)) == ECODE_NVM3_OK ? 0 : -1;
}

uint32_t app_config_next_boot_count(void)
{
  uint32_t n = 0;
  if (nvm3_readData(nvm3_defaultHandle, NVM_KEY_BOOTCOUNT, &n, sizeof(n)) != ECODE_NVM3_OK) {
    n = 0;
  }
  n++;
  nvm3_writeData(nvm3_defaultHandle, NVM_KEY_BOOTCOUNT, &n, sizeof(n));
  return n;
}
