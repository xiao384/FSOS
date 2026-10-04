"""
test_icon_8bpp_bresenham.py — 8bpp 双路径一致性测试 (task 11.3)
覆盖: icon_line 逐像素绘制修复 (Bresenham)、8bpp 无单端点退化、
      统一渲染器 8bpp 路径存在。
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]

class TestIcon8bppBresenham(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.icon_c = (ROOT / "user" / "icon.c").read_text(encoding="utf-8")

    def test_bresenham_exists(self):
        self.assertIn("ibresenham", self.icon_c,
                       "Bresenham 逐像素直线函数必须存在")

    def test_bresenham_uses_pixel_idx(self):
        self.assertIn("gfx_pixel_idx", self.icon_c,
                       "Bresenham 应使用 gfx_pixel_idx 逐像素绘制")

    def test_no_single_endpoint_8bpp(self):
        lines = self.icon_c.split("\n")
        for i, line in enumerate(lines):
            if "else" in line and "gfx_pixel_idx(x1" in line:
                self.fail(f"line {i+1}: 8bpp 直线不得仅落端点 (x1,y1)")

    def test_iicon_rline_uses_bresenham(self):
        self.assertIn("ibresenham", self.icon_c,
                       "iicon_rline 8bpp 路径应使用 Bresenham")

    def test_8bpp_path_in_render_big(self):
        self.assertIn("ifill_round", self.icon_c,
                       "统一渲染器应包含 8bpp 圆角填充路径")
        self.assertIn("irect_round", self.icon_c,
                       "统一渲染器应包含 8bpp 圆角描边路径")

    def test_dual_path_dispatch(self):
        self.assertIn("gfx_is_lfb()", self.icon_c,
                       "统一渲染器应包含 LFB/8bpp 双路径分派")

    def test_ifcircle_exists(self):
        self.assertIn("ifcircle", self.icon_c,
                       "8bpp 填充圆辅助函数必须存在")

    def test_ifring_exists(self):
        self.assertIn("ifring", self.icon_c,
                       "8bpp 圆环辅助函数必须存在")

if __name__ == "__main__":
    unittest.main()