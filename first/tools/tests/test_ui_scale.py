"""用户可配置 UI 缩放 + 大尺寸字形缓存测试 (GUI_DESIGN_FOUNDATION.md:139)。"""
import pathlib
import re
import shutil
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class ThemeUiScaleTests(unittest.TestCase):
    def test_font_and_metrics_scale_with_discrete_steps(self):
        run_c(r'''
#include <assert.h>
#include "theme_api.h"
extern int gfx_height(void);
int gfx_width(void){return 800;}
static int h=480;
int gfx_height(void){return h;}
void gfx_set_ui_palette(const uint32_t* p,int n){(void)p;(void)n;}
int main(void){
    theme_init(0,1);
    assert(theme_get_ui_scale()==1000);
    assert(theme_get_font_h(FONT_TOKEN_BODY)==16);
    assert(theme_get_font_w(FONT_TOKEN_ASCII)==8);
    int row=theme_get_metric(METRIC_ROW_HEIGHT);

    theme_set_ui_scale(1250);
    assert(theme_get_ui_scale()==1250);
    assert(theme_get_font_h(FONT_TOKEN_BODY)==20);  // 16*1.25
    assert(theme_get_font_w(FONT_TOKEN_ASCII)==10); // 8*1.25
    assert(theme_get_metric(METRIC_ROW_HEIGHT)>row);

    theme_set_ui_scale(1500);
    assert(theme_get_ui_scale()==1500);
    assert(theme_get_font_h(FONT_TOKEN_BODY)==24);

    theme_set_ui_scale(2000);
    assert(theme_get_ui_scale()==2000);
    assert(theme_get_font_h(FONT_TOKEN_BODY)==32);  // 16*2
    assert(theme_get_font_w(FONT_TOKEN_ASCII)==16);

    // 非离散值吸附到最近档位; 越界钳制
    theme_set_ui_scale(1300);assert(theme_get_ui_scale()==1250);
    theme_set_ui_scale(9999);assert(theme_get_ui_scale()==2000);
    theme_set_ui_scale(1);assert(theme_get_ui_scale()==1000);
    return 0;
}
''', ["user/theme.c"])

    def test_large_screen_2x_reaches_48px_glyph(self):
        run_c(r'''
#include <assert.h>
#include "theme_api.h"
int gfx_width(void){return 1920;}
int gfx_height(void){return 1080;}
void gfx_set_ui_palette(const uint32_t* p,int n){(void)p;(void)n;}
int main(void){
    theme_init(1,4);
    assert(theme_get_font_h(FONT_TOKEN_BODY)==24);
    theme_set_ui_scale(2000);
    assert(theme_get_font_h(FONT_TOKEN_BODY)==48);  // 24*2 -> 需 GCACHE_HMAX>=48
    return 0;
}
''', ["user/theme.c"])


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class GlyphCacheLargeTests(unittest.TestCase):
    def test_glyph_cache_accepts_48px_bitmap(self):
        """2x 缩放下字形必须命中缓存, 否则退化逐像素慢路径。"""
        source = (ROOT / "user/cjk.c").read_text(encoding="utf-8")
        self.assertIn("#define GCACHE_WMAX  48", source)
        self.assertIn("#define GCACHE_HMAX  48", source)
        # 大尺寸时优先使用 24px 源字形放大, 保持清晰度
        self.assertIn("h >= 24", source)

    def test_cjk_font_has_both_16_and_24_sources(self):
        source = (ROOT / "user/cjk_font.h").read_text(encoding="utf-8")
        self.assertIn("cjk_lookup24", source)
        self.assertIn("cjk_lookup", source)


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class SysconfScaleTests(unittest.TestCase):
    def test_ui_scale_persistence_roundtrip_and_validation(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "sysconf.h"
static uint8_t disk[512];
static int writes,fail_write;
int ata_read_sectors(uint32_t l,uint8_t n,void* p){assert(l==LBA_SYSCONF&&n==1);memcpy(p,disk,512);return 0;}
int ata_write_sectors(uint32_t l,uint8_t n,const void* p){assert(l==LBA_SYSCONF&&n==1);writes++;if(fail_write)return -1;memcpy(disk,p,512);return 0;}
int main(void){
    assert(sysconf_ui_scale()==0);  // 未设置
    assert(sysconf_save_ui_scale(1500)==0);
    assert(sysconf_ui_scale()==1500);
    assert(sysconf_save_ui_scale(2000)==0);
    assert(sysconf_ui_scale()==2000);
    // 非法值拒绝
    int before=writes;
    assert(sysconf_save_ui_scale(1234)<0);
    assert(sysconf_save_ui_scale(-1)<0);
    assert(writes==before);
    // 写失败回滚
    fail_write=1;assert(sysconf_save_ui_scale(1250)<0);
    fail_write=0;assert(sysconf_ui_scale()==2000);
    // ABI: 缩放字段不破坏 512 字节扇区
    assert(sizeof(sysconf_t)==512);
    return 0;
}
''', ["kernel/core/sysconf.c"])


if __name__ == "__main__":
    unittest.main()
