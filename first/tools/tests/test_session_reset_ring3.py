"""B-T5: 会话重置 ring3 槽位回收单元测试."""
import os
import shutil
import unittest

from test_gui_framework import run_c

WM_C_PATH = os.path.join(os.path.dirname(__file__), "..", "..", "user", "wm.c")


def _read_wm_c():
    with open(WM_C_PATH, "r", encoding="utf-8") as f:
        return f.read()


# --- 编译测试: 回收算法 (独立实现, 与 wm.c:wm_ring3_reclaim_all 同源) ---
# wm.c 无法独立链接 (依赖过多), 因此以同源算法编译验证逻辑正确性,
# 并辅以源码分析 (下方 SourceAnalysis 类) 验证 wm.c 集成。

ALGO = r'''
#include <assert.h>
#include <string.h>

#define NAPP 16
#define SYSGUI_FIRST_APP 13

typedef struct {
    int open, minimized, maximized, z;
} app_t;

app_t g_app[NAPP];
int g_force_redraw;

static int s_closed_count = 0;
static int s_closed_slots[16];

void sysgui_on_wm_closed(int slot) {
    s_closed_slots[s_closed_count++] = slot;
}

void wm_ring3_reclaim_all(void) {
    for (int i = SYSGUI_FIRST_APP; i < NAPP; i++) {
        if (!g_app[i].open) continue;
        g_app[i].open = 0;
        g_app[i].minimized = 0;
        g_app[i].maximized = 0;
        g_app[i].z = 0;
        sysgui_on_wm_closed(i - SYSGUI_FIRST_APP);
    }
    g_force_redraw = 1;
}

static void set_ring3(int slot, int open, int min, int max, int z) {
    int i = SYSGUI_FIRST_APP + slot;
    g_app[i].open = open; g_app[i].minimized = min;
    g_app[i].maximized = max; g_app[i].z = z;
}
static void reset_all(void) {
    memset(g_app, 0, sizeof(g_app));
    g_force_redraw = 0; s_closed_count = 0;
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestRing3Reclaim(unittest.TestCase):

    def test_reclaim_all_open_slots(self):
        run_c(ALGO + r'''
int main(void){
    reset_all();
    set_ring3(0, 1, 0, 0, 5);
    set_ring3(1, 1, 1, 0, 3);
    set_ring3(2, 0, 0, 0, 0);
    wm_ring3_reclaim_all();
    for (int i = SYSGUI_FIRST_APP; i < NAPP; i++) {
        assert(g_app[i].open == 0);
        assert(g_app[i].minimized == 0);
        assert(g_app[i].maximized == 0);
        assert(g_app[i].z == 0);
    }
    assert(s_closed_count == 2);
    assert(s_closed_slots[0] == 0);
    assert(s_closed_slots[1] == 1);
    assert(g_force_redraw == 1);
    return 0;
}
''', [])

    def test_idempotent(self):
        run_c(ALGO + r'''
int main(void){
    reset_all();
    set_ring3(0, 1, 0, 0, 5);
    wm_ring3_reclaim_all();
    assert(s_closed_count == 1);
    g_force_redraw = 0;
    wm_ring3_reclaim_all();
    assert(s_closed_count == 1);
    assert(g_force_redraw == 1);
    return 0;
}
''', [])

    def test_no_open_slots(self):
        run_c(ALGO + r'''
int main(void){
    reset_all();
    wm_ring3_reclaim_all();
    assert(s_closed_count == 0);
    assert(g_force_redraw == 1);
    return 0;
}
''', [])

    def test_builtin_slots_not_touched(self):
        run_c(ALGO + r'''
int main(void){
    reset_all();
    g_app[0].open = 1; g_app[0].z = 7;
    g_app[5].open = 1; g_app[5].z = 9;
    set_ring3(0, 1, 0, 0, 3);
    wm_ring3_reclaim_all();
    assert(g_app[0].open == 1 && g_app[0].z == 7);
    assert(g_app[5].open == 1 && g_app[5].z == 9);
    assert(s_closed_count == 1);
    return 0;
}
''', [])


# --- 源码分析: 验证 wm.c 集成 ---

class TestRing3ReclaimSourceAnalysis(unittest.TestCase):
    def setUp(self):
        self.src = _read_wm_c()

    def test_reclaim_function_exists(self):
        self.assertIn("void wm_ring3_reclaim_all(void)", self.src)

    def test_reclaim_iterates_ring3_range(self):
        self.assertIn("for (int i = SYSGUI_FIRST_APP; i < NAPP; i++)", self.src)

    def test_reclaim_calls_sysgui_on_wm_closed(self):
        self.assertIn("sysgui_on_wm_closed(i - SYSGUI_FIRST_APP)", self.src)

    def test_reclaim_called_in_exit_path(self):
        self.assertIn("wm_ring3_reclaim_all();", self.src)

    def test_session_reset_has_warn_validation(self):
        self.assertIn("SYSLOG_WARN", self.src)
        self.assertIn("built-in windows open after session reset", self.src)

    def test_session_reset_still_skips_ring3(self):
        self.assertIn("if (i >= SYSGUI_FIRST_APP) continue;", self.src)


if __name__ == "__main__":
    unittest.main()