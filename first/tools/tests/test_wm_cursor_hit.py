"""B-T1: 窗口边缘悬停命中查询与缩放光标形态 API 单元测试."""
import shutil
import unittest

from test_gui_framework import run_c


ADAPTER = r'''
#include <assert.h>
#include <string.h>
#include "window.h"

app_t g_app[NAPP];
static uint32_t now;
uint32_t get_ticks(void){return now;}
int desktop_topbar_h(void){return theme_get_metric(METRIC_TOPBAR_HEIGHT);}
void safe_callback_draw(app_t*a,int x,int y,int w,int h){(void)a;(void)x;(void)y;(void)w;(void)h;}
static void wset(int i,int x,int y,int w,int h,int z){
    app_t*a=&g_app[i];memset(a,0,sizeof(*a));
    a->x=x;a->y=y;a->w=w;a->h=h;a->z=z;a->open=1;
}
static void reset(void){memset(g_app,0,sizeof(g_app));theme_init(1,2);}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestWmCursorHit(unittest.TestCase):
    def test_edge_directions(self):
        run_c(ADAPTER + r'''
int main(void){
    reset();wset(0,100,100,200,200,5);
    int e;
    assert(wm_hit_resize(100,200,&e)==0 && e==HT_RESIZE_LEFT);
    assert(wm_hit_resize(299,200,&e)==0 && e==HT_RESIZE_RIGHT);
    assert(wm_hit_resize(200,100,&e)==0 && e==HT_RESIZE_TOP);
    assert(wm_hit_resize(200,299,&e)==0 && e==HT_RESIZE_BOTTOM);
    // 标题/客户区不可缩放
    assert(wm_hit_resize(200,150,&e)==-1 && e==0);
    assert(wm_hit_resize(200,250,&e)==-1 && e==0);
    return 0;
}
''', ["user/theme.c", "user/cjk.c", "user/window.c", "user/animation.c"])

    def test_corner_edges_through_hit(self):
        run_c(ADAPTER + r'''
int main(void){
    reset();wset(0,100,100,200,200,5);
    int e;
    assert(wm_hit_resize(100,100,&e)==0 && e==(HT_RESIZE_LEFT|HT_RESIZE_TOP));
    assert(wm_hit_resize(299,100,&e)==0 && e==(HT_RESIZE_RIGHT|HT_RESIZE_TOP));
    assert(wm_hit_resize(100,299,&e)==0 && e==(HT_RESIZE_LEFT|HT_RESIZE_BOTTOM));
    assert(wm_hit_resize(299,299,&e)==0 && e==(HT_RESIZE_RIGHT|HT_RESIZE_BOTTOM));
    return 0;
}
''', ["user/theme.c", "user/cjk.c", "user/window.c", "user/animation.c"])

    def test_kind_mapping(self):
        run_c(ADAPTER + r'''
int main(void){
    assert(cursor_kind_for_edges(0)==CURSOR_ARROW);
    assert(cursor_kind_for_edges(HT_RESIZE_LEFT)==CURSOR_RESIZE_H);
    assert(cursor_kind_for_edges(HT_RESIZE_RIGHT)==CURSOR_RESIZE_H);
    assert(cursor_kind_for_edges(HT_RESIZE_TOP)==CURSOR_RESIZE_V);
    assert(cursor_kind_for_edges(HT_RESIZE_BOTTOM)==CURSOR_RESIZE_V);
    assert(cursor_kind_for_edges(HT_RESIZE_LEFT|HT_RESIZE_TOP)==CURSOR_RESIZE_DIAG_NW_SE);
    assert(cursor_kind_for_edges(HT_RESIZE_RIGHT|HT_RESIZE_BOTTOM)==CURSOR_RESIZE_DIAG_NW_SE);
    assert(cursor_kind_for_edges(HT_RESIZE_RIGHT|HT_RESIZE_TOP)==CURSOR_RESIZE_DIAG_NE_SW);
    assert(cursor_kind_for_edges(HT_RESIZE_LEFT|HT_RESIZE_BOTTOM)==CURSOR_RESIZE_DIAG_NE_SW);
    return 0;
}
''', ["user/theme.c", "user/cjk.c", "user/window.c", "user/animation.c"])

    def test_maximized_window_not_resizable(self):
        run_c(ADAPTER + r'''
int main(void){
    reset();wset(0,100,100,200,200,5);g_app[0].maximized=1;
    int e;
    assert(wm_hit_resize(100,200,&e)==-1 && e==0);
    wm_cursor_update(100,200);
    assert(wm_cursor_get()==CURSOR_ARROW);
    return 0;
}
''', ["user/theme.c", "user/cjk.c", "user/window.c", "user/animation.c"])

    def test_null_edges_safe(self):
        run_c(ADAPTER + r'''
int main(void){
    reset();wset(0,100,100,200,200,5);
    assert(wm_hit_resize(100,200,0)==-1);
    return 0;
}
''', ["user/theme.c", "user/cjk.c", "user/window.c", "user/animation.c"])

    def test_hidden_windows_ignored(self):
        run_c(ADAPTER + r'''
int main(void){
    reset();wset(0,100,100,200,200,5);
    int e;
    g_app[0].minimized=1;
    assert(wm_hit_resize(100,200,&e)==-1);
    g_app[0].minimized=0;g_app[0].open=0;
    assert(wm_hit_resize(100,200,&e)==-1);
    return 0;
}
''', ["user/theme.c", "user/cjk.c", "user/window.c", "user/animation.c"])

    def test_topmost_client_occludes_lower_edge(self):
        run_c(ADAPTER + r'''
int main(void){
    reset();
    wset(0,100,100,200,200,1);   // 下层窗口, 左边缘在 x=100
    wset(1,50,50,300,300,2);     // 上层窗口完全覆盖下层, 该处是上层客户区
    int e;
    assert(wm_hit_resize(100,200,&e)==-1 && e==0);
    return 0;
}
''', ["user/theme.c", "user/cjk.c", "user/window.c", "user/animation.c"])

    def test_cursor_update_and_reset(self):
        run_c(ADAPTER + r'''
int main(void){
    reset();wset(0,100,100,200,200,5);
    wm_cursor_update(100,200);
    assert(wm_cursor_get()==CURSOR_RESIZE_H);
    wm_cursor_update(200,100);
    assert(wm_cursor_get()==CURSOR_RESIZE_V);
    wm_cursor_update(100,100);
    assert(wm_cursor_get()==CURSOR_RESIZE_DIAG_NW_SE);
    wm_cursor_update(200,200);   // 客户区
    assert(wm_cursor_get()==CURSOR_ARROW);
    wm_cursor_set_kind(CURSOR_RESIZE_DIAG_NE_SW);
    assert(wm_cursor_get()==CURSOR_RESIZE_DIAG_NE_SW);
    wm_cursor_reset();
    assert(wm_cursor_get()==CURSOR_ARROW);
    wm_cursor_set_kind((cursor_kind_t)99);   // 越界回落
    assert(wm_cursor_get()==CURSOR_ARROW);
    return 0;
}
''', ["user/theme.c", "user/cjk.c", "user/window.c", "user/animation.c"])


if __name__ == "__main__":
    unittest.main()