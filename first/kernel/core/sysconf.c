// sysconf.c - 系统配置持久化实现
#include "sysconf.h"
#include "ata.h"
#include <stddef.h>

_Static_assert(sizeof(sysconf_t) == 512, "sysconf must occupy exactly one sector");
_Static_assert(offsetof(sysconf_t, disp_w) == 26, "BIOS display preference ABI");
_Static_assert(offsetof(sysconf_t, disp_h) == 28, "BIOS display preference ABI");
_Static_assert(offsetof(sysconf_t, disp_bpp) == 30, "BIOS display preference ABI");

_Static_assert(offsetof(sysconf_t, ui_version) == 32, "appearance preference ABI");
static sysconf_t g_cfg;
static int g_loaded = 0;

void sysconf_load(void) {
    if (g_loaded) return;
    if (ata_read_sectors(LBA_SYSCONF, 1, &g_cfg) == 0 &&
        g_cfg.magic == SYSCONF_MAGIC) {
        g_loaded = 1;
        return;
    }
    // 无有效配置 -> 默认
    for (int i = 0; i < (int)sizeof(g_cfg); i++) ((uint8_t*)&g_cfg)[i] = 0;
    g_cfg.magic     = SYSCONF_MAGIC;
    g_cfg.theme     = THEME_BLUE;
    g_cfg.wallpaper = 1;            // COL_BLUE
    g_cfg.hostname[0] = 'p'; g_cfg.hostname[1] = 'x';
    g_cfg.hostname[2] = 's'; g_cfg.hostname[3] = '\0';
    sysconf_save();
    g_loaded = 1;
}

sysconf_t* sysconf(void) { sysconf_load(); return &g_cfg; }

int sysconf_dev_app(void) { sysconf_load(); return g_cfg.dev_app ? 1 : 0; }

void sysconf_set_dev_app(int v) {
    sysconf_load();
    g_cfg.dev_app = (uint8_t)(v ? 1 : 0);
    sysconf_save();
}

int sysconf_save(void) {
    return ata_write_sectors(LBA_SYSCONF, 1, &g_cfg);
}
void sysconf_set_disp(uint16_t w, uint16_t h, uint8_t bpp) {
    sysconf_load();
    g_cfg.disp_w = w; g_cfg.disp_h = h; g_cfg.disp_bpp = bpp; g_cfg.disp_pad = 0;
}

uint16_t sysconf_disp_w(void)   { sysconf_load(); return g_cfg.disp_w; }
uint16_t sysconf_disp_h(void)   { sysconf_load(); return g_cfg.disp_h; }
uint8_t  sysconf_disp_bpp(void) { sysconf_load(); return g_cfg.disp_bpp; }

int sysconf_save_disp(uint16_t w, uint16_t h, uint8_t bpp) {
    if (w < 640 || h < 480 || w > 4096 || h > 2160 || bpp != 32) return -1;
    sysconf_load();
    uint16_t old_w=g_cfg.disp_w, old_h=g_cfg.disp_h;
    uint8_t old_bpp=g_cfg.disp_bpp, old_pad=g_cfg.disp_pad;
    sysconf_set_disp(w,h,bpp);
    if (sysconf_save() == 0) return 0;
    g_cfg.disp_w=old_w;g_cfg.disp_h=old_h;g_cfg.disp_bpp=old_bpp;g_cfg.disp_pad=old_pad;
    return -1;
}

int sysconf_save_ui(uint8_t mode,uint8_t accent,uint8_t effects) {
    if(mode>1 || accent>3 || (effects&~7u))return -1;
    sysconf_load();
    uint8_t old_version=g_cfg.ui_version,old_mode=g_cfg.ui_mode;
    uint8_t old_accent=g_cfg.ui_accent,old_effects=g_cfg.ui_effects;
    g_cfg.ui_version=0xA1;g_cfg.ui_mode=mode;g_cfg.ui_accent=accent;g_cfg.ui_effects=effects;
    if(sysconf_save()==0)return 0;
    g_cfg.ui_version=old_version;g_cfg.ui_mode=old_mode;
    g_cfg.ui_accent=old_accent;g_cfg.ui_effects=old_effects;return -1;
}
