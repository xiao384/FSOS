"""统一窗口几何状态机转换测试 (GUI_DESIGN_FOUNDATION.md:139 下一步任务)。

覆盖普通/吸附/最大化/全屏之间的连续转换, 核心不变量:
  任意状态经过"进入特殊态→还原"后必须回到最初的普通几何。
"""
import shutil
import unittest

from test_gui_framework import run_c


ADAPTER = r'''
#include <assert.h>
#include <string.h>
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
static app_t make_window(int x,int y,int w,int h){
    app_t a;memset(&a,0,sizeof a);
    a.x=x;a.y=y;a.w=w;a.h=h;
    a.ox=x;a.oy=y;a.ow=w;a.oh=h;
    a.rx=x;a.ry=y;a.rw=w;a.rh=h;
    a.geom_state=WM_GEOM_NORMAL;
    return a;
}
static void assert_geom(app_t*a,int x,int y,int w,int h){
    assert(a->x==x&&a->y==y&&a->w==w&&a->h==h);
}
'''
SOURCES = ["user/theme.c", "user/cjk.c", "user/window.c", "user/win_snap.c", "user/animation.c"]


def run(body):
    run_c(ADAPTER + "\nint main(void){\n    theme_init(1,2);anim_init();\n" + body + "\nreturn 0;}\n", SOURCES)


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class WindowGeomStateTests(unittest.TestCase):

    def test_normal_maximize_restore_roundtrip(self):
        run(r'''
        app_t a=make_window(70,80,300,240);
        wm_toggle_maximize(&a);
        assert(wm_window_state(&a)==WM_GEOM_MAXIMIZED&&a.maximized&&!a.fullscreen);
        assert(a.x==0&&a.y==desktop_topbar_h()&&a.w==width&&a.h==WM_TASKBAR_Y-desktop_topbar_h());
        wm_toggle_maximize(&a);
        assert(wm_window_state(&a)==WM_GEOM_NORMAL&&!a.maximized);
        assert_geom(&a,70,80,300,240);
        ''')

    def test_normal_snap_restore_roundtrip(self):
        run(r'''
        app_t a=make_window(70,80,300,240);
        win_snap_commit(&a,SNAP_LEFT_HALF);
        assert(wm_window_state(&a)==WM_GEOM_SNAP&&a.snap_region==SNAP_LEFT_HALF);
        win_snap_restore(&a);
        assert(wm_window_state(&a)==WM_GEOM_NORMAL&&a.snap_region==SNAP_NONE);
        assert_geom(&a,70,80,300,240);
        ''')

    def test_snap_then_maximize_then_restore_keeps_original_normal_geometry(self):
        """核心回归: 旧实现共用 ox..oh, 本链路会把原始几何永久覆盖为左半屏。"""
        run(r'''
        app_t a=make_window(70,80,300,240);
        win_snap_commit(&a,SNAP_LEFT_HALF);
        wm_toggle_maximize(&a);
        assert(wm_window_state(&a)==WM_GEOM_MAXIMIZED);
        assert(!a.fullscreen&&a.snap_region==SNAP_NONE);  // 兼容标志与 snap 状态必须同步清理
        wm_toggle_maximize(&a);
        assert(wm_window_state(&a)==WM_GEOM_NORMAL);
        assert_geom(&a,70,80,300,240);  // 必须回到最初普通几何, 而不是左半屏
        ''')

    def test_maximize_then_snap_then_restore_keeps_original_normal_geometry(self):
        run(r'''
        app_t a=make_window(70,80,300,240);
        wm_toggle_maximize(&a);
        win_snap_commit(&a,SNAP_RIGHT_HALF);  // commit 内部先还原普通几何再存 snap
        assert(wm_window_state(&a)==WM_GEOM_SNAP&&!a.maximized);
        win_snap_restore(&a);
        assert_geom(&a,70,80,300,240);
        ''')

    def test_fullscreen_toggle_and_snap_interaction(self):
        run(r'''
        app_t a=make_window(70,80,300,240);
        wm_toggle_fullscreen(&a);
        assert(wm_window_state(&a)==WM_GEOM_FULLSCREEN&&a.fullscreen&&!a.maximized);
        assert(a.x==0&&a.y==0&&a.w==width&&a.h==height);  // 真全屏覆盖顶栏/任务栏
        win_snap_commit(&a,SNAP_QUARTER_TL);              // 全屏→吸附
        assert(wm_window_state(&a)==WM_GEOM_SNAP&&!a.fullscreen);
        win_snap_restore(&a);
        assert_geom(&a,70,80,300,240);
        wm_toggle_fullscreen(&a);wm_toggle_fullscreen(&a); // 普通→全屏→普通
        assert_geom(&a,70,80,300,240);
        ''')

    def test_fullscreen_then_maximize_then_restore(self):
        run(r'''
        app_t a=make_window(70,80,300,240);
        wm_toggle_fullscreen(&a);
        wm_toggle_maximize(&a);   // 特殊态之间切换: 先还原普通几何再进最大化
        assert(wm_window_state(&a)==WM_GEOM_MAXIMIZED&&a.maximized&&!a.fullscreen);
        wm_toggle_maximize(&a);
        assert_geom(&a,70,80,300,240);
        ''')

    def test_manual_resize_from_snap_converts_to_normal(self):
        # 最大化态的 resize 按既有设计无效 (须先还原), 故用 snap 态验证转换。
        run(r'''
        app_t a=make_window(70,80,300,240);
        win_snap_commit(&a,SNAP_LEFT_HALF);
        wm_resize(&a,HT_RESIZE_RIGHT,200,100);
        assert(wm_window_state(&a)==WM_GEOM_NORMAL&&!a.maximized&&a.snap_region==SNAP_NONE);
        wm_toggle_maximize(&a);wm_toggle_maximize(&a);
        assert_geom(&a,a.x,a.y,a.w,a.h);  // 新普通几何被记住, 不是旧 snap 区
        ''')

    def test_resize_while_maximized_is_ignored(self):
        # 既有契约: 最大化态不允许直接 resize。
        run(r'''
        app_t a=make_window(70,80,300,240);
        wm_toggle_maximize(&a);
        int w=a.w,h=a.h;
        wm_resize(&a,HT_RESIZE_RIGHT,200,100);
        assert(wm_window_state(&a)==WM_GEOM_MAXIMIZED&&a.w==w&&a.h==h);
        ''')

    def test_repeated_snap_commits_do_not_corrupt_restore(self):
        run(r'''
        app_t a=make_window(70,80,300,240);
        win_snap_commit(&a,SNAP_LEFT_HALF);
        win_snap_commit(&a,SNAP_RIGHT_HALF);  // 重复提交: 从当前可见态再存
        win_snap_commit(&a,SNAP_QUARTER_BR);
        wm_restore_normal(&a);
        assert(wm_window_state(&a)==WM_GEOM_NORMAL);
        // 原普通几何应仍可追回: 第一次 commit 保存的 70,80,300,240
        assert_geom(&a,70,80,300,240);
        ''')


if __name__ == "__main__":
    unittest.main()
