"""T6: 终端滚动最小脏区与滚轮帧内合并单元测试."""
import pathlib
import re
import shutil
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]
WM_C = (ROOT / "user" / "wm.c").read_text(encoding="utf-8")
WINDOW_H = (ROOT / "user" / "window.h").read_text(encoding="utf-8")
SAFE_H = (ROOT / "user" / "safe_callback.h").read_text(encoding="utf-8")
SAFE_C = (ROOT / "user" / "safe_callback.c").read_text(encoding="utf-8")
TERM_H = (ROOT / "user" / "terminal.h").read_text(encoding="utf-8")
TERM_C = (ROOT / "user" / "terminal.c").read_text(encoding="utf-8")


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestT6Arch(unittest.TestCase):

    def test_app_t_has_on_wheel_field(self):
        self.assertIn("int  (*on_wheel)(int delta);", WINDOW_H)

    def test_app_t_has_take_dirty_field(self):
        self.assertIn("int  (*take_dirty)(int* x, int* y, int* w, int* h);", WINDOW_H)

    def test_safe_callback_on_wheel_declared(self):
        self.assertIn("safe_callback_on_wheel(app_t* a, int delta)", SAFE_H)

    def test_safe_callback_take_dirty_declared(self):
        self.assertIn("safe_callback_take_dirty(app_t* a, int* x, int* y, int* w, int* h)", SAFE_H)

    def test_safe_callback_on_wheel_implemented(self):
        self.assertIn("int safe_callback_on_wheel(app_t* a, int delta)", SAFE_C)
        self.assertIn("a->on_wheel(delta)", SAFE_C)

    def test_safe_callback_take_dirty_implemented(self):
        self.assertIn("int safe_callback_take_dirty(app_t* a, int* x, int* y, int* w, int* h)", SAFE_C)
        self.assertIn("a->take_dirty(x, y, w, h)", SAFE_C)

    def test_terminal_wheel_declared(self):
        self.assertIn("int  terminal_wheel(int delta);", TERM_H)

    def test_terminal_take_dirty_declared(self):
        self.assertIn("int  terminal_take_dirty(int* x, int* y, int* w, int* h);", TERM_H)

    def test_terminal_wheel_implemented(self):
        self.assertIn("int terminal_wheel(int delta)", TERM_C)
        self.assertIn("terminal_scroll_lines(delta * 3", TERM_C)

    def test_terminal_take_dirty_implemented(self):
        self.assertIn("int terminal_take_dirty(int* x, int* y, int* w, int* h)", TERM_C)
        self.assertIn("g_term_dirty_valid", TERM_C)

    def test_terminal_has_dirty_accumulation(self):
        self.assertIn("term_dirty_add(", TERM_C)
        self.assertIn("g_term_dirty_x", TERM_C)

    def test_wm_wheel_path_uses_on_wheel(self):
        self.assertIn("safe_callback_on_wheel(fa, n)", WM_C)

    def test_wm_wheel_path_uses_take_dirty(self):
        self.assertIn("safe_callback_take_dirty(fa, &dx, &dy, &dw, &dh)", WM_C)

    def test_wm_wheel_path_has_fallback(self):
        start = WM_C.index("safe_callback_on_wheel(fa, n)")
        block = WM_C[start:WM_C.index("} else {", start)]
        self.assertIn("compositor_invalidate(dx, dy, dw, dh)", block)

    def test_wm_inval_focus_uses_take_dirty(self):
        start = WM_C.index("wm_inval_focus_regions")
        block = WM_C[start:WM_C.index("compositor_invalidate(0, 0, VGA_W, desktop_topbar_h()", start)]
        self.assertIn("safe_callback_take_dirty(a, &dx, &dy, &dw, &dh)", block)

    def test_wm_registers_terminal_wheel(self):
        self.assertIn("terminal_wheel, terminal_take_dirty", WM_C)

    def test_terminal_wheel_registers_scrollbar_dirty(self):
        start = TERM_C.index("int terminal_wheel(int delta)")
        block = TERM_C[start:TERM_C.index("int terminal_take_dirty", start)]
        self.assertIn("term_out_w + 2", block)
        self.assertIn("8, term_out_h", block)


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestT6SafeCallbackBehavior(unittest.TestCase):

    def test_on_wheel_null_app_returns_zero(self):
        run_c(r'''
#include <assert.h>
#include "safe_callback.h"
int main(void){
    assert(safe_callback_on_wheel(0, 3) == 0);
    return 0;
}
''', ["user/safe_callback.c"])

    def test_on_wheel_closed_app_returns_zero(self):
        run_c(r'''
#include <assert.h>
#include "safe_callback.h"
static int wheel_called = 0;
static int my_wheel(int d){ wheel_called = 1; return 1; }
int main(void){
    app_t a = {0};
    a.open = 0; a.on_wheel = my_wheel;
    assert(safe_callback_on_wheel(&a, 3) == 0);
    assert(wheel_called == 0);
    return 0;
}
''', ["user/safe_callback.c"])

    def test_on_wheel_valid_app_forwards(self):
        run_c(r'''
#include <assert.h>
#include "safe_callback.h"
static int captured_delta = 0;
static int my_wheel(int d){ captured_delta = d; return 1; }
int main(void){
    app_t a = {0};
    a.open = 1; a.minimized = 0; a.on_wheel = my_wheel;
    assert(safe_callback_on_wheel(&a, 5) == 1);
    assert(captured_delta == 5);
    return 0;
}
''', ["user/safe_callback.c"])

    def test_take_dirty_null_app_returns_zero(self):
        run_c(r'''
#include <assert.h>
#include "safe_callback.h"
int main(void){
    int x,y,w,h;
    assert(safe_callback_take_dirty(0, &x,&y,&w,&h) == 0);
    return 0;
}
''', ["user/safe_callback.c"])

    def test_take_dirty_null_callback_returns_zero(self):
        run_c(r'''
#include <assert.h>
#include "safe_callback.h"
int main(void){
    app_t a = {0};
    a.open = 1; a.take_dirty = 0;
    int x,y,w,h;
    assert(safe_callback_take_dirty(&a, &x,&y,&w,&h) == 0);
    return 0;
}
''', ["user/safe_callback.c"])

    def test_take_dirty_null_pointers_returns_zero(self):
        run_c(r'''
#include <assert.h>
#include "safe_callback.h"
static int my_td(int*x,int*y,int*w,int*h){ return 1; }
int main(void){
    app_t a = {0};
    a.open = 1; a.take_dirty = my_td;
    assert(safe_callback_take_dirty(&a, 0,0,0,0) == 0);
    return 0;
}
''', ["user/safe_callback.c"])

    def test_take_dirty_valid_forwards(self):
        run_c(r'''
#include <assert.h>
#include "safe_callback.h"
static int my_td(int*x,int*y,int*w,int*h){ *x=10;*y=20;*w=30;*h=40; return 1; }
int main(void){
    app_t a = {0};
    a.open = 1; a.take_dirty = my_td;
    int x,y,w,h;
    assert(safe_callback_take_dirty(&a, &x,&y,&w,&h) == 1);
    assert(x==10 && y==20 && w==30 && h==40);
    return 0;
}
''', ["user/safe_callback.c"])


if __name__ == "__main__":
    unittest.main()