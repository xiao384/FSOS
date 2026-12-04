"""B-T6: 启动窗口装载单元测试."""
import os
import shutil
import unittest

from test_gui_framework import run_c

WM_C_PATH = os.path.join(os.path.dirname(__file__), "..", "..", "user", "wm.c")


def _read_wm_c():
    with open(WM_C_PATH, "r", encoding="utf-8") as f:
        return f.read()


ALGO = r'''
#include <assert.h>
#include <string.h>

#define NAPP 16
#define SYSGUI_FIRST_APP 13
#define ANIM_WINDOW_OPEN 1
#define ANIM_INVALID (-1)

typedef struct {
    const char* name;
    int x, y, w, h;
    int open, minimized, maximized, z;
} app_t;

app_t g_app[NAPP];
int g_force_redraw;
int g_focus;
static int s_maxz = 0;

static int s_anim_count = 0;
static int s_anim_args[16];

int wm_next_z(void) { return ++s_maxz; }
void wm_set_focus(int i) { g_focus = i; }
int wm_window_anim_begin(app_t* a, int kind, int x, int y, int w, int h) {
    (void)a; (void)kind; (void)x; (void)y; (void)w; (void)h;
    s_anim_count++;
    return 0;
}
void syslog(int lvl, const char* fmt, ...) { (void)lvl; (void)fmt; }

void wm_startup_windows_load(void) {
    int first = -1;
    for (int i = 0; i < SYSGUI_FIRST_APP; i++) {
        if (!g_app[i].open) continue;
        if (first < 0) { first = i; continue; }
        g_app[i].open = 0; g_app[i].minimized = 0; g_app[i].maximized = 0; g_app[i].z = 0;
    }
    if (first < 0) first = 0;
    app_t* a = &g_app[first];
    a->open = 1; a->minimized = 0; a->maximized = 0;
    wm_window_anim_begin(a, ANIM_WINDOW_OPEN, a->x, a->y, a->w, a->h);
    a->z = wm_next_z();
    wm_set_focus(first);
    g_force_redraw = 1;
    syslog(0, "wm: startup window loaded [%s]", a->name);
}

static void reset_all(void) {
    memset(g_app, 0, sizeof(g_app));
    for (int i = 0; i < NAPP; i++) g_app[i].name = "test";
    g_force_redraw = 0; g_focus = -1; s_maxz = 0; s_anim_count = 0;
}
static int count_open_builtin(void) {
    int n = 0; for (int i = 0; i < SYSGUI_FIRST_APP; i++) if (g_app[i].open) n++;
    return n;
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestStartupWindowsLoad(unittest.TestCase):

    def test_no_open_defaults_to_app0(self):
        run_c(ALGO + r'''
int main(void){
    reset_all();
    wm_startup_windows_load();
    assert(count_open_builtin() == 1);
    assert(g_app[0].open == 1);
    assert(g_app[0].minimized == 0);
    assert(g_app[0].maximized == 0);
    assert(g_focus == 0);
    assert(g_app[0].z > 0);
    assert(s_anim_count == 1);
    return 0;
}
''', [])

    def test_single_open_kept(self):
        run_c(ALGO + r'''
int main(void){
    reset_all();
    g_app[3].open = 1;
    wm_startup_windows_load();
    assert(count_open_builtin() == 1);
    assert(g_app[3].open == 1);
    assert(g_focus == 3);
    return 0;
}
''', [])

    def test_multiple_open_reduced_to_one(self):
        run_c(ALGO + r'''
int main(void){
    reset_all();
    g_app[0].open = 1; g_app[2].open = 1; g_app[5].open = 1;
    wm_startup_windows_load();
    assert(count_open_builtin() == 1);
    assert(g_app[0].open == 1);
    assert(g_app[2].open == 0);
    assert(g_app[5].open == 0);
    assert(g_focus == 0);
    return 0;
}
''', [])

    def test_loaded_window_not_minimized(self):
        run_c(ALGO + r'''
int main(void){
    reset_all();
    g_app[0].open = 1; g_app[0].minimized = 1;
    wm_startup_windows_load();
    assert(g_app[0].minimized == 0);
    assert(g_app[0].maximized == 0);
    return 0;
}
''', [])

    def test_force_redraw_set(self):
        run_c(ALGO + r'''
int main(void){
    reset_all();
    wm_startup_windows_load();
    assert(g_force_redraw == 1);
    return 0;
}
''', [])


class TestStartupWindowsSourceAnalysis(unittest.TestCase):
    def setUp(self):
        self.src = _read_wm_c()

    def test_load_function_exists(self):
        self.assertIn("void wm_startup_windows_load(void)", self.src)

    def test_called_in_demo_run(self):
        self.assertIn("wm_startup_windows_load();", self.src)

    def test_calls_anim_open(self):
        self.assertIn("ANIM_WINDOW_OPEN", self.src)

    def test_logs_info(self):
        self.assertIn("startup window loaded", self.src)


if __name__ == "__main__":
    unittest.main()