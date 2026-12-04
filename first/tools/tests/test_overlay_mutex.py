"""B-T4: 桌面浮层互斥仲裁单元测试."""
import shutil
import unittest

from test_gui_framework import run_c


ADAPTER = r'''
#include <assert.h>
#include "overlay.h"

// stub: 替换 wm.c 的 extern 符号, 便于独立测试 overlay.c
int g_start_open = 0;
int g_ctx_open = 0;
int g_force_redraw = 0;
static int s_toolbox_open = 0;
static int s_startmenu_open = 0;

void startmenu_set_open(int open){ s_startmenu_open = open; }
int  toolbox_is_open(void){ return s_toolbox_open; }
void toolbox_close(void){ s_toolbox_open = 0; }

static void set_all(int s, int c, int t){
    g_start_open = s; s_startmenu_open = s;
    g_ctx_open = c;
    s_toolbox_open = t;
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestOverlayMutex(unittest.TestCase):

    def test_visible_count(self):
        run_c(ADAPTER + r'''
int main(void){
    set_all(0,0,0); assert(overlay_visible_count()==0);
    set_all(1,0,0); assert(overlay_visible_count()==1);
    set_all(0,1,0); assert(overlay_visible_count()==1);
    set_all(0,0,1); assert(overlay_visible_count()==1);
    set_all(1,1,1); assert(overlay_visible_count()==3);
    return 0;
}
''', ["user/overlay.c"])

    def test_close_except_none_closes_all(self):
        run_c(ADAPTER + r'''
int main(void){
    set_all(1,1,1);
    overlay_close_except(OVERLAY_NONE);
    assert(g_start_open==0 && s_startmenu_open==0);
    assert(g_ctx_open==0);
    assert(s_toolbox_open==0);
    assert(g_force_redraw==1);
    return 0;
}
''', ["user/overlay.c"])

    def test_close_except_start_keeps_start(self):
        run_c(ADAPTER + r'''
int main(void){
    set_all(1,1,1);
    overlay_close_except(OVERLAY_START);
    assert(g_start_open==1 && s_startmenu_open==1);
    assert(g_ctx_open==0);
    assert(s_toolbox_open==0);
    assert(g_force_redraw==1);
    return 0;
}
''', ["user/overlay.c"])

    def test_close_except_ctx_keeps_ctx(self):
        run_c(ADAPTER + r'''
int main(void){
    set_all(1,1,1);
    overlay_close_except(OVERLAY_CTX);
    assert(g_start_open==0 && s_startmenu_open==0);
    assert(g_ctx_open==1);
    assert(s_toolbox_open==0);
    return 0;
}
''', ["user/overlay.c"])

    def test_close_except_toolbox_keeps_toolbox(self):
        run_c(ADAPTER + r'''
int main(void){
    set_all(1,1,1);
    overlay_close_except(OVERLAY_TOOLBOX);
    assert(g_start_open==0 && s_startmenu_open==0);
    assert(g_ctx_open==0);
    assert(s_toolbox_open==1);
    return 0;
}
''', ["user/overlay.c"])

    def test_idempotent(self):
        run_c(ADAPTER + r'''
int main(void){
    set_all(1,1,1);
    overlay_close_except(OVERLAY_NONE);
    g_force_redraw = 0;
    overlay_close_except(OVERLAY_NONE);
    assert(g_start_open==0 && g_ctx_open==0 && s_toolbox_open==0);
    assert(g_force_redraw==1);
    return 0;
}
''', ["user/overlay.c"])

    def test_close_when_already_closed(self):
        run_c(ADAPTER + r'''
int main(void){
    set_all(0,0,0);
    overlay_close_except(OVERLAY_NONE);
    assert(g_start_open==0 && g_ctx_open==0 && s_toolbox_open==0);
    assert(g_force_redraw==1);
    return 0;
}
''', ["user/overlay.c"])


if __name__ == "__main__":
    unittest.main()