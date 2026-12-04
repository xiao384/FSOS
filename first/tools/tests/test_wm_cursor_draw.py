"""B-T2: 多形态缩放光标绘制单元测试 (framebuffer spy)."""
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
static int P[11][2]={{0,0},{3,0},{-3,0},{0,3},{0,-3},{3,3},{-3,-3},{3,-3},{-3,3},{5,0},{0,5}};
static unsigned sig(int cx,int cy){
    unsigned s=0;
    for(int i=0;i<11;i++) if(pixels[cy+P[i][1]][cx+P[i][0]]==COL_WHITE) s|=1u<<i;
    return s;
}
static void clear(void){memset(pixels,200,sizeof(pixels));}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestWmCursorDraw(unittest.TestCase):
    def test_five_shapes_are_distinguishable(self):
        run_c(ADAPTER + r'''
int main(void){
    theme_init(1,2);width=800;height=600;
    int cx=400,cy=300;
    cursor_kind_t kinds[5]={CURSOR_ARROW,CURSOR_RESIZE_H,CURSOR_RESIZE_V,
                            CURSOR_RESIZE_DIAG_NW_SE,CURSOR_RESIZE_DIAG_NE_SW};
    unsigned s[5];
    for(int k=0;k<5;k++){
        clear();wm_cursor_draw(cx,cy,kinds[k]);s[k]=sig(cx,cy);
    }
    for(int i=0;i<5;i++)for(int j=i+1;j<5;j++)assert(s[i]!=s[j]);
    return 0;
}
''', ["user/theme.c", "user/cjk.c", "user/window.c", "user/animation.c"])

    def test_hotspot_pixel_drawn_for_all_shapes(self):
        run_c(ADAPTER + r'''
int main(void){
    theme_init(1,2);width=800;height=600;
    int cx=400,cy=300;
    cursor_kind_t kinds[5]={CURSOR_ARROW,CURSOR_RESIZE_H,CURSOR_RESIZE_V,
                            CURSOR_RESIZE_DIAG_NW_SE,CURSOR_RESIZE_DIAG_NE_SW};
    for(int k=0;k<5;k++){
        clear();wm_cursor_draw(cx,cy,kinds[k]);
        assert(pixels[cy][cx]==COL_WHITE);
    }
    return 0;
}
''', ["user/theme.c", "user/cjk.c", "user/window.c", "user/animation.c"])

    def test_direction_characteristics_sc1(self):
        run_c(ADAPTER + r'''
int main(void){
    theme_init(1,2);width=800;height=600;
    int cx=400,cy=300;
    clear();wm_cursor_draw(cx,cy,CURSOR_RESIZE_H);
    assert(pixels[cy][cx+3]==COL_WHITE);       // 水平主体向右延伸
    assert(pixels[cy+3][cx]!=COL_WHITE);       // 无垂直主体
    clear();wm_cursor_draw(cx,cy,CURSOR_RESIZE_V);
    assert(pixels[cy+3][cx]==COL_WHITE);
    assert(pixels[cy][cx+3]!=COL_WHITE);
    clear();wm_cursor_draw(cx,cy,CURSOR_RESIZE_DIAG_NW_SE);
    assert(pixels[cy+3][cx+3]==COL_WHITE);     // 左上-右下对角线
    assert(pixels[cy-3][cx+3]!=COL_WHITE);
    clear();wm_cursor_draw(cx,cy,CURSOR_RESIZE_DIAG_NE_SW);
    assert(pixels[cy-3][cx+3]==COL_WHITE);     // 右上-左下对角线
    assert(pixels[cy+3][cx+3]!=COL_WHITE);
    return 0;
}
''', ["user/theme.c", "user/cjk.c", "user/window.c", "user/animation.c"])

    def test_scaling_at_high_resolution(self):
        run_c(ADAPTER + r'''
int main(void){
    theme_init(1,2);width=1920;height=1080;   // sc=2
    int cx=960,cy=540;
    cursor_kind_t kinds[5]={CURSOR_ARROW,CURSOR_RESIZE_H,CURSOR_RESIZE_V,
                            CURSOR_RESIZE_DIAG_NW_SE,CURSOR_RESIZE_DIAG_NE_SW};
    for(int k=0;k<5;k++){clear();wm_cursor_draw(cx,cy,kinds[k]);assert(pixels[cy][cx]==COL_WHITE);}
    clear();wm_cursor_draw(cx,cy,CURSOR_RESIZE_H);
    assert(pixels[cy][cx+6]==COL_WHITE);       // 3*2
    clear();wm_cursor_draw(cx,cy,CURSOR_RESIZE_V);
    assert(pixels[cy+6][cx]==COL_WHITE);
    clear();wm_cursor_draw(cx,cy,CURSOR_RESIZE_DIAG_NW_SE);
    assert(pixels[cy+6][cx+6]==COL_WHITE);
    clear();wm_cursor_draw(cx,cy,CURSOR_RESIZE_DIAG_NE_SW);
    assert(pixels[cy-6][cx+6]==COL_WHITE);
    return 0;
}
''', ["user/theme.c", "user/cjk.c", "user/window.c", "user/animation.c"])


if __name__ == "__main__":
    unittest.main()