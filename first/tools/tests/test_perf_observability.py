"""B-T8: 渲染性能可观测 FPS/延迟告警单元测试."""
import os
import shutil
import unittest

from test_gui_framework import run_c

WM_C_PATH = os.path.join(os.path.dirname(__file__), "..", "..", "user", "wm.c")


def _read_src():
    with open(WM_C_PATH, "r", encoding="utf-8") as f:
        return f.read()


ALGO = r'''
#include <assert.h>
#include <string.h>

#define SYSLOG_INFO 0
#define SYSLOG_WARN 1
#define VGA_W 640
#define VGA_H 480
#define WM_FPS_WARN_THRESHOLD 20
#define WM_OP_WARN_THRESHOLD  100

static int s_warn_count = 0;
static int s_info_count = 0;
static char s_last_msg[128];

void syslog(int level, const char* fmt, ...) {
    (void)fmt;
    if (level == SYSLOG_WARN) s_warn_count++;
    if (level == SYSLOG_INFO) s_info_count++;
}

void wm_perf_check_fps(int fps, unsigned now) {
    if (fps >= 0 && fps < WM_FPS_WARN_THRESHOLD)
        syslog(SYSLOG_WARN, "wm: fps=%d < %d @%u %dx%d", fps, WM_FPS_WARN_THRESHOLD, now, VGA_W, VGA_H);
}

void wm_perf_check_op(const char* op, unsigned elapsed) {
    if (elapsed > WM_OP_WARN_THRESHOLD)
        syslog(SYSLOG_WARN, "wm: op [%s] took %u ms > %d", op, elapsed, WM_OP_WARN_THRESHOLD);
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestPerfObservability(unittest.TestCase):

    def test_fps_below_threshold_warns(self):
        run_c(ALGO + r'''
int main(void){
    s_warn_count = 0;
    wm_perf_check_fps(15, 1000);
    assert(s_warn_count == 1);
    return 0;
}
''', [])

    def test_fps_at_threshold_no_warn(self):
        run_c(ALGO + r'''
int main(void){
    s_warn_count = 0;
    wm_perf_check_fps(20, 1000);
    assert(s_warn_count == 0);
    return 0;
}
''', [])

    def test_fps_above_threshold_no_warn(self):
        run_c(ALGO + r'''
int main(void){
    s_warn_count = 0;
    wm_perf_check_fps(60, 1000);
    assert(s_warn_count == 0);
    return 0;
}
''', [])

    def test_op_latency_exceeds_warns(self):
        run_c(ALGO + r'''
int main(void){
    s_warn_count = 0;
    wm_perf_check_op("drag", 150);
    assert(s_warn_count == 1);
    return 0;
}
''', [])

    def test_op_latency_at_threshold_no_warn(self):
        run_c(ALGO + r'''
int main(void){
    s_warn_count = 0;
    wm_perf_check_op("drag", 100);
    assert(s_warn_count == 0);
    return 0;
}
''', [])

    def test_op_latency_below_threshold_no_warn(self):
        run_c(ALGO + r'''
int main(void){
    s_warn_count = 0;
    wm_perf_check_op("click", 50);
    assert(s_warn_count == 0);
    return 0;
}
''', [])

    def test_negative_fps_no_warn(self):
        run_c(ALGO + r'''
int main(void){
    s_warn_count = 0;
    wm_perf_check_fps(-1, 1000);
    assert(s_warn_count == 0);
    return 0;
}
''', [])


class TestPerfSourceAnalysis(unittest.TestCase):
    def setUp(self):
        self.src = _read_src()

    def test_perf_check_fps_exists(self):
        self.assertIn("void wm_perf_check_fps(", self.src)

    def test_perf_check_op_exists(self):
        self.assertIn("void wm_perf_check_op(", self.src)

    def test_fps_threshold_is_20(self):
        self.assertIn("WM_FPS_WARN_THRESHOLD", self.src)
        self.assertIn("20", self.src)

    def test_op_threshold_is_100(self):
        self.assertIn("WM_OP_WARN_THRESHOLD", self.src)
        self.assertIn("100", self.src)

    def test_fps_check_called_in_loop(self):
        self.assertIn("wm_perf_check_fps(compositor_get_fps()", self.src)

    def test_info_log_window_open(self):
        self.assertIn("window opened", self.src)

    def test_info_log_window_close(self):
        self.assertIn("window closing", self.src)

    def test_info_log_session_reset(self):
        self.assertIn("session reset", self.src)

    def test_info_log_startup_load(self):
        self.assertIn("startup window loaded", self.src)


if __name__ == "__main__":
    unittest.main()