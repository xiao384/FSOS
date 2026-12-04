"""Exercise real window damage clipping, including client callback bounds."""
import shutil
import unittest

from test_gui_framework import run_c


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class WindowClipTests(unittest.TestCase):
    def test_clients_only_render_intersecting_damage_and_restore_outer_clip(self):
        run_c(r'''
#include <assert.h>
#include "window.h"
app_t g_app[NAPP];
static int enabled,l,t,r,b,draws;
static int expect_l,expect_t,expect_r,expect_b;
int gfx_width(void){return 800;}
int gfx_height(void){return 600;}
uint32_t get_ticks(void){return 0;}
int desktop_topbar_h(void){return theme_get_metric(METRIC_TOPBAR_HEIGHT);}
void gfx_set_clip(int x,int y,int right,int bottom){enabled=1;l=x;t=y;r=right;b=bottom;}
void gfx_reset_clip(void){enabled=0;}
void gfx_get_clip(int*on,int*x,int*y,int*right,int*bottom){*on=enabled;*x=l;*y=t;*right=r;*bottom=b;}
static void client(int x,int y,int w,int h){
    assert(x==110&&y==80+WM_TITLE_H+8&&w==280&&h==240-WM_TITLE_H-16);
    assert(enabled&&l==expect_l&&t==expect_t&&r==expect_r&&b==expect_b);
    draws++;
}
void safe_callback_draw(app_t*a,int x,int y,int w,int h){a->draw(x,y,w,h);}
int main(void){
    theme_init(1,2);anim_init();
    app_t a={0};a.name="Client";a.x=100;a.y=80;a.w=300;a.h=240;a.draw=client;
    /* Title and unrelated damage never call the application. */
    gfx_set_clip(100,80,399,80+WM_TITLE_H-1);
    wm_draw_window(&a,1);assert(draws==0&&enabled&&l==100&&t==80&&r==399&&b==80+WM_TITLE_H-1);
    gfx_set_clip(600,400,610,410);
    wm_draw_window(&a,1);assert(draws==0&&l==600&&t==400&&r==610&&b==410);
    gfx_set_clip(20,20,10,10);
    wm_draw_window(&a,1);assert(draws==0&&l==20&&t==20&&r==10&&b==10);
    /* A one-pixel intersection is valid; client coordinates stay unchanged. */
    expect_l=expect_r=110;expect_t=expect_b=80+WM_TITLE_H+8;
    gfx_set_clip(90,70,expect_r,expect_b);
    wm_draw_window(&a,1);assert(draws==1&&l==90&&t==70&&r==expect_r&&b==expect_b);
    expect_l=110;expect_t=80+WM_TITLE_H+8;expect_r=389;expect_b=311;
    gfx_reset_clip();wm_draw_window(&a,1);assert(draws==2&&!enabled);
    return 0;
}
''', ["user/theme.c", "user/cjk.c", "user/window.c", "user/animation.c"])


if __name__ == "__main__":
    unittest.main()
