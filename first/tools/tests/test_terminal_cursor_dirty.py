"""T7: 终端光标闪烁最小脏区单元测试."""
import pathlib
import shutil
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
TERM_C = (ROOT / "user" / "terminal.c").read_text(encoding="utf-8")


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestT7CursorDirtyArch(unittest.TestCase):

    def test_has_cursor_rect_cache(self):
        self.assertIn("g_term_cursor_rx", TERM_C)
        self.assertIn("g_term_cursor_ry", TERM_C)
        self.assertIn("g_term_cursor_rw", TERM_C)
        self.assertIn("g_term_cursor_rh", TERM_C)

    def test_terminal_draw_caches_cursor_rect(self):
        self.assertIn("g_term_cursor_rx=cx", TERM_C)
        self.assertIn("g_term_cursor_ry=input_y+4", TERM_C)

    def test_on_tick_registers_cursor_dirty(self):
        start = TERM_C.index("int terminal_on_tick(void)")
        block = TERM_C[start:TERM_C.index("int terminal_wheel(", start)]
        self.assertIn("term_dirty_add(g_term_cursor_rx", block)

    def test_cursor_rect_width_is_2(self):
        self.assertIn("g_term_cursor_rw=2", TERM_C)

    def test_cursor_rect_height_is_fh(self):
        self.assertIn("g_term_cursor_rh=fh", TERM_C)


if __name__ == "__main__":
    unittest.main()