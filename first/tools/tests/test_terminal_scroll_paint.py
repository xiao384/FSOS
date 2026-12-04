"""T5: 终端滚动增量绘制单元测试 — 验证平移+补绘+行裁剪架构与行为."""
import pathlib
import re
import shutil
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]
TERM_C = (ROOT / "user" / "terminal.c").read_text(encoding="utf-8")


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestTerminalScrollPaintArch(unittest.TestCase):
    """架构断言: terminal_draw 含增量绘制关键结构."""

    def test_has_scroll_base_state(self):
        self.assertIn("g_draw_scroll_base", TERM_C)
        self.assertIn("g_draw_geom_hash", TERM_C)

    def test_has_gfx_scroll_call(self):
        self.assertIn("gfx_scroll_idx(", TERM_C)
        self.assertIn("gfx_scroll_rgb(", TERM_C)

    def test_has_incremental_branch(self):
        self.assertIn("use_incr", TERM_C)
        self.assertIn("delta=", TERM_C)

    def test_has_line_clip_in_full_path(self):
        self.assertIn("gfx_clip_intersects(", TERM_C)

    def test_has_geom_hash_for_change_detection(self):
        self.assertIn("term_out_w*4096+term_out_h", TERM_C)

    def test_scroll_base_init_sentinel(self):
        self.assertIn("g_draw_scroll_base = -1", TERM_C)

    def test_delta_bounds_check(self):
        self.assertIn("delta>-rows", TERM_C)
        self.assertIn("delta<rows", TERM_C)

    def test_delta_pixel_conversion(self):
        self.assertIn("delta*rh", TERM_C)

    def test_fallback_full_path_preserved(self):
        self.assertIn("gfx_fill_idx(x,y,x+w-1,y+h-1,panel)", TERM_C)

    def test_incremental_skips_output_bg_fill(self):
        start = TERM_C.index("if(use_incr)")
        block = TERM_C[start:TERM_C.index("} else {", start)]
        self.assertNotIn("gfx_fill_idx(term_out_x,term_out_y,term_out_x+term_out_w-1", block)
        self.assertIn("gfx_scroll_idx(term_out_x", block)

    def test_incremental_fills_non_output_regions(self):
        start = TERM_C.index("if(use_incr)")
        block = TERM_C[start:TERM_C.index("} else {", start)]
        self.assertIn("gfx_fill_idx(x,y,x+w-1,term_out_y-1,panel)", block)

    def test_supplemental_row_range(self):
        self.assertIn("i0=delta>0?start:start+rows-adelta", TERM_C)
        self.assertIn("i1=delta>0?start+adelta-1:start+rows-1", TERM_C)

    def test_state_update_after_draw(self):
        self.assertIn("g_draw_scroll_base=start;", TERM_C)
        self.assertIn("g_draw_geom_hash=geom;", TERM_C)



if __name__ == "__main__":
    unittest.main()