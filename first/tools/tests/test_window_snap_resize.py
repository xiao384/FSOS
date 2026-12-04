"""Run snap and manual resize against the real desktop work-area constraints."""
import shutil
import unittest

from test_gui_framework import run_c


ADAPTER = r'''
#include <assert.h>
#include "window.h"
#include "win_snap.h"
app_t g_app[NAPP];
static int width=800,height=600;
int gfx_width(void){return width;}
int gfx_height(void){return height;}
uint32_t get_ticks(void){return 0;}
int desktop_topbar_h(void){return theme_get_metric(METRIC_TOPBAR_HEIGHT);}
void compositor_invalidate_all(void){}
void compositor_invalidate(int x,int y,int w,int h){(void)x;(void)y;(void)w;(void)h;}
void safe_callback_draw(app_t*a,int x,int y,int w,int h){(void)a;(void)x;(void)y;(void)w;(void)h;}
static void in_workarea(app_t*a){
    int avail=WM_TASKBAR_Y-desktop_topbar_h();
    assert(a->x>=0&&a->y>=desktop_topbar_h());
    assert(a->x+a->w<=width&&a->y+a->h<=WM_TASKBAR_Y);
    assert(a->w>=(width<240?width:240)&&a->h>=(avail<160?avail:160));
}
'''
SOURCES = ["user/theme.c", "user/cjk.c", "user/window.c", "user/win_snap.c", "user/animation.c"]


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class SnapResizeTests(unittest.TestCase):
    def test_resize_keeps_visible_geometry_and_replaces_stale_snap_state(self):
        run_c(ADAPTER + r'''
int main(void){
    theme_init(1,2);anim_init();
    app_t a={0};a.x=70;a.y=70;a.w=300;a.h=240;
    win_snap_commit(&a,SNAP_LEFT_HALF);
    int x=a.x,y=a.y,w=a.w,h=a.h;
    wm_resize(&a,HT_RESIZE_RIGHT|HT_RESIZE_BOTTOM,x+w-25,y+h-25);
    assert(a.snap_region==SNAP_NONE&&!a.maximized);
    assert(a.x==x&&a.y==y&&a.w==w-25&&a.h==h-25);in_workarea(&a);
    win_snap_restore(&a);assert(a.x==x&&a.y==y&&a.w==w-25&&a.h==h-25);
    wm_toggle_maximize(&a);wm_toggle_maximize(&a);
    assert(a.x==x&&a.y==y&&a.w==w-25&&a.h==h-25);
    return 0;
}
''', SOURCES)

    def test_all_snap_regions_and_resize_edges_stay_inside_small_and_large_screens(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();
    for(int res=0;res<3;res++){
        width=res==0?320:res==1?640:1920;height=res==0?200:res==1?480:1080;
        theme_init(1,2);
        for(int region=SNAP_LEFT_HALF;region<=SNAP_QUARTER_BR;region++)
        for(int edge=1;edge<16;edge++)for(int extreme=0;extreme<2;extreme++){
            app_t a={0};a.x=40;a.y=40;a.w=260;a.h=170;
            win_snap_commit(&a,(snap_region_t)region);
            wm_resize(&a,edge*8,extreme?99999:-99999,extreme?99999:-99999);
            assert(a.snap_region==SNAP_NONE);in_workarea(&a);
        }
    }
    return 0;
}
''', SOURCES)

    def test_non_resize_requests_do_not_break_snap_or_maximize(self):
        run_c(ADAPTER + r'''
int main(void){
    theme_init(1,2);anim_init();
    app_t a={0};a.x=70;a.y=70;a.w=300;a.h=240;
    win_snap_commit(&a,SNAP_RIGHT_HALF);int x=a.x,y=a.y,w=a.w,h=a.h;
    wm_resize(&a,HT_CLIENT,0,0);
    assert(a.snap_region==SNAP_RIGHT_HALF&&a.x==x&&a.y==y&&a.w==w&&a.h==h);
    a.snap_region=SNAP_NONE;wm_toggle_maximize(&a);x=a.x;y=a.y;w=a.w;h=a.h;
    wm_resize(&a,HT_RESIZE_LEFT|HT_RESIZE_TOP,200,200);
    assert(a.maximized&&a.x==x&&a.y==y&&a.w==w&&a.h==h);
    return 0;
}
''', SOURCES)


if __name__ == "__main__":
    unittest.main()
