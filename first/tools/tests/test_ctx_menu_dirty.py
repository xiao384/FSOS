"""A10 守护：右键菜单几何单一来源，wm.c 不得硬编码菜单尺寸。"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


class TestCtxMenuDirty(unittest.TestCase):

    def test_shell_exposes_single_geometry_source(self):
        text = (ROOT / "user" / "shell.c").read_text(encoding="utf-8")
        self.assertIn("void desktop_ctx_rect(", text, "shell.c 必须导出 desktop_ctx_rect")

    def test_shell_header_declares_rect(self):
        text = (ROOT / "user" / "shell.h").read_text(encoding="utf-8")
        self.assertIn("void desktop_ctx_rect(", text, "shell.h 必须声明 desktop_ctx_rect")

    def test_wm_uses_shared_rect_not_hardcoded(self):
        text = (ROOT / "user" / "wm.c").read_text(encoding="utf-8")
        self.assertIn("desktop_ctx_rect(", text, "wm.c 必须复用统一几何")
        self.assertNotIn("int mw = 300", text, "wm.c 不得硬编码菜单宽 300")


if __name__ == "__main__":
    unittest.main()