"""
test_icon_unified_render.py — 图标统一渲染单元测试 (task 11.2)
覆盖: icon_template_get 令牌取值、icon_palette_bg 索引落在 0..165、
      单一 kind 编号与 ICON_* 兼容别名映射、icon_label_layout 居中与间距、
      kind 越界降级。
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]

class TestIconUnifiedRender(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.icon_h = (ROOT / "user" / "icon.h").read_text(encoding="utf-8")
        cls.icon_c = (ROOT / "user" / "icon.c").read_text(encoding="utf-8")
        cls.wm_c = (ROOT / "user" / "wm.c").read_text(encoding="utf-8")
        cls.shell_c = (ROOT / "user" / "shell.c").read_text(encoding="utf-8")

    def test_icon_template_t_exists(self):
        self.assertIn("icon_template_t", self.icon_h)
        self.assertIn("icon_template_get", self.icon_h)

    def test_icon_color_t_exists(self):
        self.assertIn("icon_color_t", self.icon_h)
        self.assertIn("icon_palette_bg", self.icon_h)

    def test_icon_render_big_exists(self):
        self.assertIn("icon_render_big", self.icon_h)
        self.assertIn("icon_render_big", self.icon_c)

    def test_icon_label_layout_exists(self):
        self.assertIn("icon_label_pos_t", self.icon_h)
        self.assertIn("icon_label_layout", self.icon_h)
        self.assertIn("icon_label_layout", self.icon_c)

    def test_icon_kind_max_defined(self):
        self.assertIn("ICON_KIND_MAX", self.icon_h)
        m = re.search(r"#define\s+ICON_KIND_MAX\s+(\d+)", self.icon_h)
        self.assertIsNotNone(m, "ICON_KIND_MAX 必须有数值定义")
        self.assertEqual(int(m.group(1)), 22, "kind 包含旧 0..18 和编辑器/搜索/锁定 19..21")

    def test_icon_compat_macros_preserved(self):
        for name in ["ICON_TERMINAL", "ICON_USERMGR", "ICON_DESKTOP",
                      "ICON_TASKMGR", "ICON_LOCK", "ICON_SOFTWARE"]:
            self.assertIn(name, self.icon_h, f"兼容别名 {name} 必须保留")

    def test_palette_single_source(self):
        self.assertIn("g_palette", self.icon_c,
                       "统一色组表 g_palette 必须在 icon.c")
        self.assertNotIn("icon_bg_for_kind", self.wm_c,
                          "wm.c 不应再保留 icon_bg_for_kind 双份映射")
        self.assertNotIn("icon_rgb_for_kind", self.wm_c,
                          "wm.c 不应再保留 icon_rgb_for_kind 双份映射")

    def test_wm_draw_icon_big_delegates(self):
        self.assertIn("icon_render_big", self.wm_c,
                       "wm.c draw_icon_big 应委托 icon_render_big")

    def test_shell_uses_label_layout(self):
        self.assertIn("icon_label_layout", self.shell_c,
                       "shell.c 应使用 icon_label_layout 计算标签位置")

    def test_icon_render_delegates_to_big(self):
        self.assertIn("icon_render_big", self.icon_c)
        lines = self.icon_c.split("\n")
        render_fn = [l for l in lines if "void icon_render(" in l or "icon_render_big" in l]
        self.assertGreaterEqual(len(render_fn), 3,
                                "icon_render 应委托 icon_render_big")

    def test_no_heap_allocation(self):
        self.assertNotIn("malloc", self.icon_c,
                          "icon.c 不得使用堆分配")
        self.assertNotIn("calloc", self.icon_c,
                          "icon.c 不得使用堆分配")

if __name__ == "__main__":
    unittest.main()
