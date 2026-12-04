"""B-T3: 光标脏区失效矩形与绘制同源 (framebuffer spy)."""
import shutil
import unittest

from test_gui_framework import run_c


ADAPTER = r'''
#include <assert.h>
#include <string.h>
#include "window.h"

app_t g_app[NAPP];
static int width=800,height=600,lfb=1;
static uint8_t pixels[1200][2000];
int gfx_width(void){return width;}
int gfx_height(void){return height;}
int gfx_is_lfb(void){return lfb;}
uint32_t get_ticks(void){return 0;}
int desktop_topbar_h(void){return theme_get_metric(METRIC_TOPBAR_HEIGHT);}
void safe_callback_draw(app_t*a,int x,int y,int w,int h){(void)a;(void)x;(void)y;(void)w;(void)h;}
void gfx_pixel_idx(int x,int y,uint8_t c){
    assert(x>=0&&x<2000&&y>=0&&y<1200);pixels[y][x]=c;
}
void gfx_fill_idx(int l,int t,int r,int b,uint8_t c){
    for(int y=t;y<=b;y++)for(int x=l;x<=r;x++)gfx_pixel_idx(x,y,c);
}
static cursor_kind_t KINDS[5]={CURSOR_ARROW,CURSOR_RESIZE_H,CURSOR_RESIZE_V,
                               CURSOR_RESIZE_DIAG_NW_SE,CURSOR_RESIZE_DIAG_NE_SW};
static void clear(void){memset(pixels,200,sizeof(pixels));}
static void scan_assert(int cx,int cy){
    int bx,by,bw,bh;wm_cursor_bounds(cx,cy,&bx,&by,&bw,&bh);
    for(int y=cy-40;y<=cy+40;y++)for(int x=cx-40;x<=cx+40;x++){
        if(x<0||y<0||x>=width||y>=height)continue;
        if(pixels[y][x]!=200) assert(x>=bx&&x<bx+bw&&y>=by&&y<by+bh);
    }
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestWmCursorInvalidate(unittest.TestCase):
    def test_bounds_cover_every_shape_sc1(self):
        run_c(ADAPTER + r'''
int main(void){
    theme_init(1,2);width=800;height=600;
    int cx=400,cy=300;
    for(int k=0;k<5;k++){clear();wm_cursor_draw(cx,cy,KINDS[k]);scan_assert(cx,cy);}
    return 0;
}
''', ["user/theme.c", "user/cjk.c", "user/window.c", "user/animation.c"])

    def test_bounds_cover_every_shape_sc2(self):
        run_c(ADAPTER + r'''
int main(void){
    theme_init(1,2);width=1920;height=1080;   // sc=2
    int cx=960,cy=540;
    for(int k=0;k<5;k++){clear();wm_cursor_draw(cx,cy,KINDS[k]);scan_assert(cx,cy);}
    return 0;
}
''', ["user/theme.c", "user/cjk.c", "user/window.c", "user/animation.c"])

    def test_bounds_area_far_below_fullscreen_threshold(self):
        run_c(ADAPTER + r'''
int main(void){
    theme_init(1,2);width=800;height=600;
    int bx,by,bw,bh;wm_cursor_bounds(400,300,&bx,&by,&bw,&bh);
    // 单点光标失效面积远小于全屏 70% (不会触发合成器全屏退化)
    assert((long)bw*bh < (long)width*height*70/100);
    // 移动前后两点: 各自矩形在屏幕内且互不覆盖整屏
    int bx2,by2,bw2,bh2;wm_cursor_bounds(410,300,&bx2,&by2,&bw2,&bh2);
    assert(bx2>bx);
    return 0;
}
''', ["user/theme.c", "user/cjk.c", "user/window.c", "user/animation.c"])


if __name__ == "__main__":
    unittest.main()