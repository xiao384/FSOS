"""B-T7: 任务管理器启动项审查页单元测试."""
import os
import shutil
import unittest

from test_gui_framework import run_c

TASKMGR_C_PATH = os.path.join(os.path.dirname(__file__), "..", "..", "user", "taskmgr.c")


def _read_src():
    with open(TASKMGR_C_PATH, "r", encoding="utf-8") as f:
        return f.read()


ALGO = r'''
#include <assert.h>
#include <string.h>

#define NAPP 17
#define SYSGUI_FIRST_APP 13

typedef struct {
    const char* name;
    int x, y, w, h;
    int open, minimized, maximized, z;
} app_t;

app_t g_app[NAPP];

int taskmgr_startup_count(void){
    int n=0; for(int i=0;i<NAPP;i++) if(g_app[i].open) n++;
    return n;
}
int taskmgr_startup_abnormal(int i){
    if(i<0||i>=NAPP||!g_app[i].open) return 0;
    if(g_app[i].minimized) return 1;
    if(g_app[i].w<240||g_app[i].h<160) return 1;
    { int bn=0; for(int j=0;j<SYSGUI_FIRST_APP;j++) if(g_app[j].open) bn++;
      if(i<SYSGUI_FIRST_APP&&bn>1) return 1; }
    return 0;
}

static void reset_all(void){
    memset(g_app, 0, sizeof(g_app));
    for (int i = 0; i < NAPP; i++) { g_app[i].name = "test"; g_app[i].w = 300; g_app[i].h = 200; }
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestStartupPage(unittest.TestCase):

    def test_count_zero(self):
        run_c(ALGO + r'''
int main(void){ reset_all(); assert(taskmgr_startup_count()==0); return 0; }
''', [])

    def test_count_multiple(self):
        run_c(ALGO + r'''
int main(void){
    reset_all();
    g_app[0].open=1; g_app[3].open=1; g_app[15].open=1;
    assert(taskmgr_startup_count()==3);
    return 0;
}
''', [])

    def test_abnormal_minimized(self):
        run_c(ALGO + r'''
int main(void){
    reset_all();
    g_app[0].open=1; g_app[0].minimized=1;
    assert(taskmgr_startup_abnormal(0)==1);
    return 0;
}
''', [])

    def test_abnormal_small_geometry(self):
        run_c(ALGO + r'''
int main(void){
    reset_all();
    g_app[0].open=1; g_app[0].w=200; g_app[0].h=150;
    assert(taskmgr_startup_abnormal(0)==1);
    g_app[0].w=300; g_app[0].h=150;
    assert(taskmgr_startup_abnormal(0)==1);
    g_app[0].w=200; g_app[0].h=200;
    assert(taskmgr_startup_abnormal(0)==1);
    return 0;
}
''', [])

    def test_abnormal_builtin_multiple(self):
        run_c(ALGO + r'''
int main(void){
    reset_all();
    g_app[0].open=1; g_app[3].open=1;
    assert(taskmgr_startup_abnormal(0)==1);
    assert(taskmgr_startup_abnormal(3)==1);
    return 0;
}
''', [])

    def test_normal_single_builtin(self):
        run_c(ALGO + r'''
int main(void){
    reset_all();
    g_app[0].open=1;
    assert(taskmgr_startup_abnormal(0)==0);
    return 0;
}
''', [])

    def test_normal_ring3(self):
        run_c(ALGO + r'''
int main(void){
    reset_all();
    g_app[0].open=1; g_app[15].open=1;
    assert(taskmgr_startup_abnormal(15)==0);
    return 0;
}
''', [])

    def test_abnormal_closed_slot(self):
        run_c(ALGO + r'''
int main(void){
    reset_all();
    assert(taskmgr_startup_abnormal(0)==0);
    return 0;
}
''', [])


class TestStartupPageSourceAnalysis(unittest.TestCase):
    def setUp(self):
        self.src = _read_src()

    def test_startup_count_function(self):
        self.assertIn("int taskmgr_startup_count(void)", self.src)

    def test_startup_abnormal_function(self):
        self.assertIn("int taskmgr_startup_abnormal(int i)", self.src)

    def test_tab_key_handling(self):
        self.assertIn("KEY_TAB", self.src)

    def test_page_dispatch(self):
        self.assertIn("tm_page", self.src)

    def test_abnormal_checks_minimized(self):
        self.assertIn("minimized", self.src)

    def test_abnormal_checks_geometry(self):
        self.assertIn("240", self.src)
        self.assertIn("160", self.src)


if __name__ == "__main__":
    unittest.main()