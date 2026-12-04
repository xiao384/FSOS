"""Integration contracts for the document's theme and rendering foundation."""
import shutil
import unittest
from test_gui_framework import run_c

@unittest.skipUnless(shutil.which('gcc'), 'native GCC required')
class DesignFoundationTests(unittest.TestCase):
    def test_theme_tokens_reach_real_graphics_palette(self):
        run_c(r'''
#include <assert.h>
#include <stdlib.h>
#define GFX_HOST_TEST 1
#include "kernel/drivers/gfx.c"
void* kmalloc(size_t n){return malloc(n);}
void kfree(void*p){free(p);}
uint32_t get_ticks(void){return 0;}
uint64_t kheap_used(void){return 0;}        // 测试桩: 真实内核在 kheap.c 提供
uint64_t kheap_free_total(void){return 0;}  // 测试桩: 同上 (gfx_setup_backbuffer 诊断用)
#include "theme_api.h"
static uint32_t rgb(uint8_t i){uint8_t r,g,b;gfx_idx_rgb(i,&r,&g,&b);return ((uint32_t)r<<16)|((uint32_t)g<<8)|b;}
int main(void){
    theme_init(1,4);uint32_t old=rgb(15),rev=theme_get_revision();
    assert(theme_get_blur_level()==BLUR_LEVEL_1);
    for(int mode=0;mode<2;mode++)for(int accent=0;accent<4;accent++){
        theme_set_mode(mode);theme_set_accent_choice(accent);
        for(int i=0;i<COLOR_COUNT;i++)assert(rgb(theme_get_color_idx(i))==theme_get_color(i));
        assert(rgb(15)==old);
    }
    assert(theme_get_revision()>rev);
    assert(theme_get_color(COLOR_BG_PANEL)==0xffffff);
    theme_set_mode(99);assert(theme_get_mode()==THEME_MODE_LIGHT);
    theme_set_accent_choice(-1);assert(theme_get_accent_choice()==3);
    theme_set_blur_level(BLUR_LEVEL_0);assert(theme_get_surface_alpha()==256);
    theme_init(0,1);assert(theme_get_blur_level()==BLUR_LEVEL_0);
    assert(theme_get_color_idx(COLOR_FG)<32);
    return 0;
}
''', ['user/theme.c'], stub_gfx=False)

    def test_font_layout_strict_utf8_and_fallback(self):
        run_c(r'''
#include <assert.h>
#include "font.h"
#include "cjk.h"
#include "theme_api.h"
static int height=480,right=-1;
int gfx_height(void){return height;}
void gfx_pixel_idx(int x,int y,uint8_t c){if(x>right)right=x;}
void gfx_fill_idx(int x,int y,int r,int b,uint8_t c){if(r>right)right=r;}
void gfx_blit_idx(int x,int y,int w,int h,const uint8_t*c){(void)h;(void)c;int r=x+w-1;if(r>right)right=r;}
int main(void){
    theme_init(1,2);
    for(int i=0;i<2;i++){
        height=i?1080:480;right=-1;font_draw_text(0,0,"A中文9",1,0);
        assert(right+1==font_measure_text("A中文9"));
        font_glyph_metrics_t m;assert(font_get_glyph_metrics(0x4E2D,&m)==0);
        assert(m.advance==font_get_line_height()&&!m.missing);
        assert(font_get_glyph_metrics(0x1f600,&m)==0&&m.missing);
        assert(font_fallback(0x1f600)=='?');assert(font_fallback(0x4E2D)==0x4E2D);
        int aw=theme_get_font_w(FONT_TOKEN_ASCII);
        assert(font_measure_text("\xC0\xAF")==2*aw);
        assert(font_measure_text("\xED\xA0\x80")==3*aw);
        assert(font_measure_text("\xF4\x90\x80\x80")==4*aw);
        assert(font_measure_text("\xF0\x9F\x98\x80")==aw);
        char a[]={ (char)0xe4,0 },b[]={ (char)0xf0,(char)0x9f,0 };
        assert(font_measure_text(a)==aw&&font_measure_text(b)==2*aw);
        assert(font_measure_text(0)==0&&cjk_text_w(0)==0);
        for(int w=0;w<100;w++){right=-1;assert(font_text_ellipsis(0,0,"A中文9abcdefgh",w,1,0)<=w);assert(right<w);}
    }
    return 0;
}
''', ['user/theme.c','user/font.c','user/cjk.c','user/glyph_cache.c'])

    def test_compositor_promoted_damage_theme_change_and_idle(self):
        run_c(r'''
#include <assert.h>
#include "compositor.h"
#include "theme_api.h"
static uint32_t now;static int calls,full,reenter;
int gfx_width(void){return 640;}int gfx_height(void){return 480;}
uint32_t get_ticks(void){return now;}
static void draw(const rect_t*r){calls++;if(!r)full++;if(reenter){reenter=0;compositor_invalidate(1,1,10,10);}}
int main(void){
    theme_init(1,2);compositor_init(draw);compositor_compose();assert(full==1);
    compositor_invalidate(0,0,320,480);compositor_invalidate(320,0,320,480);
    compositor_compose();assert(full==2);assert(!compositor_has_dirty());
    compositor_invalidate(1,1,10,10);compositor_compose();assert(calls==3&&full==2);
    theme_set_mode(THEME_MODE_LIGHT);assert(compositor_has_dirty());compositor_compose();assert(full==3);
    reenter=1;compositor_invalidate(5,5,10,10);compositor_compose();assert(compositor_has_dirty());
    compositor_compose();assert(!compositor_has_dirty());
    int before=calls;theme_set_blur_level(BLUR_LEVEL_0);compositor_compose();before++;
    for(int i=0;i<1000;i++){now+=10;compositor_compose();}
    assert(calls==before&&theme_get_blur_level()==BLUR_LEVEL_0&&compositor_get_fps()==0);
    assert(theme_get_metric(METRIC_TASKBAR_HEIGHT)>theme_get_metric(METRIC_DOCK_HEIGHT)+theme_get_metric(METRIC_DOCK_MARGIN_BOTTOM));
    return 0;
}
''', ['user/theme.c','user/compositor.c','user/surface_cache.c'])

if __name__=='__main__':unittest.main()
