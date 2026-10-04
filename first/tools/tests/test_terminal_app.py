import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

class TestTerminalAppArchitecture(unittest.TestCase):
    def test_terminal_is_registered_as_wm_app(self):
        text = (ROOT / "user" / "wm.c").read_text(encoding="utf-8", errors="replace")
        self.assertIn('{ "终端"', text)
        self.assertIn('terminal_draw, terminal_key, terminal_on_mouse, terminal_on_tick', text)

    def test_terminal_launch_spawns_ring3_process(self):
        # Phase 2 收尾: 终端已从"内核内置 WM 应用"迁为 ring3 用户进程。
        # 启动器不再打开内核窗口 (terminal_open) 也不再阻塞式运行 (terminal_run),
        # 而是派生 ring3 进程 —— 桌面主循环天然不被阻塞 (非模态语义保持)。
        text = (ROOT / "user" / "wm.c").read_text(encoding="utf-8", errors="replace")
        start = text.index('if (act == ACT_TERMINAL)')
        chunk = text[start:text.index('if (act == ACT_PYTHON', start)]
        self.assertIn('kernel_spawn_userland("terminal");', chunk)
        self.assertNotIn('terminal_run();', chunk)
        self.assertNotIn('terminal_open();', chunk)

    def test_terminal_header_exposes_window_callbacks(self):
        text = (ROOT / "user" / "terminal.h").read_text(encoding="utf-8", errors="replace")
        for sym in ('terminal_open(void)', 'terminal_draw(int x, int y, int w, int h)',
                    'terminal_key(int k)', 'terminal_on_mouse(int x, int y, int ldown)',
                    'terminal_on_tick(void)', 'terminal_close(void)'):
            self.assertIn(sym, text)

    def test_window_capacity_matches_terminal_slot(self):
        # 断言"容量覆盖终端槽位 (g_app[8]) 且 MAXAPP == NAPP", 而不是写死历史值
        # (旧断言为 10, 已随应用族增长漂移) —— 避免每新增一个应用就要改测试。
        text = (ROOT / "user" / "window.h").read_text(encoding="utf-8", errors="replace")
        napp = int(re.search(r'#define\s+NAPP\s+(\d+)', text).group(1))
        maxapp = int(re.search(r'#define\s+MAXAPP\s+(\d+)', text).group(1))
        self.assertGreater(napp, 8, "终端槽位 g_app[8] 必须落在窗口容量内")
        self.assertEqual(maxapp, napp)

    def test_terminal_has_native_dynamic_layout(self):
        text = (ROOT / "user" / "terminal.c").read_text(encoding="utf-8", errors="replace")
        self.assertIn('#define TERM_COLS        240', text)
        self.assertIn('theme_get_font_h(FONT_TOKEN_BODY)', text)
        self.assertIn('console_drain', text)

    def test_session_reset_closes_previous_windows(self):
        text = (ROOT / "user" / "wm.c").read_text(encoding="utf-8", errors="replace")
        self.assertIn('static void wm_session_reset(void)', text)
        # Session reset must release resources immediately, without waiting for a close animation.
        self.assertIn('if (g_app[i].open) destroy_app(i);', text)
        self.assertIn('wm_session_reset();', text)

    def test_mouse_cursor_is_large_and_outlined(self):
        text = (ROOT / "user" / "wm.c").read_text(encoding="utf-8", errors="replace")
        self.assertIn('static const uint8_t outer[16]', text)
        self.assertIn('COL_BLACK', text)
        self.assertIn('COL_WHITE', text)

    def test_no_duplicate_mouse_dispatch(self):
        text = (ROOT / "user" / "wm.c").read_text(encoding="utf-8", errors="replace")
        self.assertNotIn('g_app[hit_idx].on_mouse(mx, my, 1);\\n                            if (g_app[hit_idx].on_mouse)',
                         text)

if __name__ == '__main__':
    unittest.main()
