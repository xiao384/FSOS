"""T10: 滚动性能可观测与 WARN 护栏单元测试."""
import pathlib
import shutil
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
WM_C = (ROOT / "user" / "wm.c").read_text(encoding="utf-8")


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestT10Arch(unittest.TestCase):

    def test_scroll_dirty_warn_pct_defined(self):
        import re
        m = re.search(r"#define\s+WM_SCROLL_DIRTY_WARN_PCT\s+(\d+)", WM_C)
        self.assertIsNotNone(m)
        self.assertEqual(int(m.group(1)), 40)

    def test_wm_perf_check_scroll_dirty_implemented(self):
        self.assertIn("void wm_perf_check_scroll_dirty(", WM_C)

    def test_scroll_dirty_check_uses_syslog_warn(self):
        start = WM_C.index("void wm_perf_check_scroll_dirty(")
        block = WM_C[start:WM_C.index("}", WM_C.index("{", start)) + 1]
        self.assertIn("SYSLOG_WARN", block)
        self.assertIn("WM_SCROLL_DIRTY_WARN_PCT", block)

    def test_wheel_path_calls_scroll_dirty_check(self):
        start = WM_C.index("safe_callback_on_wheel(fa, n)")
        block = WM_C[start:WM_C.index("} else {", start)]
        self.assertIn("wm_perf_check_scroll_dirty", block)

    def test_scroll_dirty_log_includes_resolution(self):
        start = WM_C.index("void wm_perf_check_scroll_dirty(")
        block = WM_C[start:WM_C.index("}", WM_C.index("{", start)) + 1]
        self.assertIn("VGA_W", block)
        self.assertIn("SCREEN_H", block)


if __name__ == "__main__":
    unittest.main()