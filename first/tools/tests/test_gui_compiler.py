"""编程环境移除状态守护（terminal_ssh_toolchain 规格：编程环境保持移除）。

原测试断言 wm.c 含 devstudio_open_language("C/C++")，但产品已按
"编程环境全部不要"移除 DevStudio；本测试改为验证"移除状态不回归"。
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


class TestGuiCompiler(unittest.TestCase):
    def test_devstudio_removed_from_wm(self):
        text = (ROOT / "user" / "wm.c").read_text(encoding="utf-8", errors="replace")
        # 编程环境保持移除: wm.c 不再包含 DevStudio 启动调用
        self.assertNotIn("devstudio_open_language", text)

    def test_devstudio_sources_retired(self):
        retired = (ROOT / "tools" / "retired_kernel_sources.txt").read_text(
            encoding="utf-8", errors="replace")
        self.assertIn("user/devstudio.c", retired)
        self.assertIn("user/editor.c", retired)
        self.assertIn("user/lang.c", retired)


if __name__ == "__main__":
    unittest.main()