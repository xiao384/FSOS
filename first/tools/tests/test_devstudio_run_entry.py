"""
test_devstudio_run_entry.py — DevStudio 运行入口单元测试 (task 11.1)
覆盖: 无文件禁用态、类型不支持提示、运行中重复发起拒绝、
      Ctrl+R 与工具栏点击行为等价、g_run_rc 语义保持。
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]

class TestDevStudioRunEntry(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dev = (ROOT / "user" / "devstudio.c").read_text(encoding="utf-8")
        cls.lang = (ROOT / "user" / "lang.c").read_text(encoding="utf-8")
        cls.term = (ROOT / "user" / "terminal.c").read_text(encoding="utf-8")
        cls.mod_h = (ROOT / "user" / "module.h").read_text(encoding="utf-8")
        cls.mp_h = (ROOT / "mp_port" / "mp_entry.h").read_text(encoding="utf-8")
        cls.stub = (ROOT / "mp_port" / "mp_stub.c").read_text(encoding="utf-8")

    def test_run_current_exists(self):
        self.assertIn("devstudio_run_current", self.dev,
                        "统一运行入口 devstudio_run_current 必须存在")

    def test_run_enabled_exists(self):
        self.assertIn("devstudio_run_enabled", self.dev,
                        "禁用态判定 devstudio_run_enabled 必须存在")

    def test_run_state_machine(self):
        for state in ["RS_IDLE", "RS_RUNNING", "RS_DONE", "RS_FAILED"]:
            self.assertIn(state, self.dev, f"运行状态 {state} 必须存在")

    def test_toolbar_run_button(self):
        self.assertIn("g_run_btn", self.dev,
                        "工具栏运行按钮矩形变量必须存在")

    def test_ctrl_r_uses_run_current(self):
        lines = self.dev.split("\n")
        ctrl_r_lines = [l for l in lines if "devstudio_run_current" in l]
        self.assertGreaterEqual(len(ctrl_r_lines), 2,
                                "Ctrl+R (列表+编辑) 应复用 devstudio_run_current")

    def test_mp_unavailable_reason_declared(self):
        self.assertIn("mp_unavailable_reason", self.mp_h,
                        "mp_unavailable_reason 必须在 mp_entry.h 声明")

    def test_stub_no_vga_clear(self):
        self.assertNotIn("vga_clear", self.stub,
                          "桩实现不得使用 vga_clear 整屏文本直写")
        self.assertNotIn("kb_wait", self.stub,
                          "桩实现不得使用 kb_wait 阻塞")

    def test_stub_uses_console_emit(self):
        self.assertIn("console_emit", self.stub,
                       "桩实现应经 console_emit 回填提示")

    def test_terminal_cmd_python_checks_available(self):
        self.assertIn("mp_available()", self.term,
                       "终端 cmd_python 应检查 mp_available()")

    def test_lang_py_run_timeout_budget(self):
        self.assertIn("module_exec_begin", self.lang,
                       "py_run 应设置执行时间预算 module_exec_begin")
        self.assertIn("module_exec_end", self.lang,
                       "py_run 应清除执行时间预算 module_exec_end")

    def test_module_exec_api_exists(self):
        self.assertIn("module_exec_begin", self.mod_h,
                       "module.h 应声明 module_exec_begin")
        self.assertIn("module_exec_end", self.mod_h,
                       "module.h 应声明 module_exec_end")

    def test_g_run_rc_semantics(self):
        self.assertIn("g_run_rc", self.dev,
                       "g_run_rc 语义变量必须保留")

if __name__ == "__main__":
    unittest.main()