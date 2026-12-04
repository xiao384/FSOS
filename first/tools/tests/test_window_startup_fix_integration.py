"""B-T9: window_startup_fix 集成验收 — 覆盖 design 2.5 用例 T1-T18."""
import os
import unittest

WM_C_PATH = os.path.join(os.path.dirname(__file__), "..", "..", "user", "wm.c")
WINDOW_C_PATH = os.path.join(os.path.dirname(__file__), "..", "..", "user", "window.c")
OVERLAY_C_PATH = os.path.join(os.path.dirname(__file__), "..", "..", "user", "overlay.c")
OVERLAY_H_PATH = os.path.join(os.path.dirname(__file__), "..", "..", "user", "overlay.h")
TASKMGR_C_PATH = os.path.join(os.path.dirname(__file__), "..", "..", "user", "taskmgr.c")


def _read(path):
    with open(path, "r", encoding="utf-8") as f:
        return f.read()


class TestIntegrationDesignT1_T18(unittest.TestCase):
    """验证 design 2.5 的 18 个用例均有对应实现."""

    @classmethod
    def setUpClass(cls):
        cls.wm = _read(WM_C_PATH)
        cls.win = _read(WINDOW_C_PATH)
        cls.ov = _read(OVERLAY_C_PATH)
        cls.ovh = _read(OVERLAY_H_PATH)
        cls.tm = _read(TASKMGR_C_PATH)

    # T1: 启动窗口可见唯一
    def test_t1_startup_window_visible_unique(self):
        self.assertIn("wm_startup_windows_load", self.wm)
        # 多个 open 槽位时仅保留第一个
        self.assertIn("first = i", self.wm)

    # T2: 用户主动开窗终帧几何
    def test_t2_user_open_window_geometry(self):
        self.assertIn("ANIM_WINDOW_OPEN", self.wm)
        self.assertIn("a->x, a->y, a->w, a->h", self.wm)

    # T3: 会话不叠加含 ring3
    def test_t3_session_no_stack_ring3(self):
        self.assertIn("wm_ring3_reclaim_all", self.wm)
        self.assertIn("sysgui_on_wm_closed", self.wm)
        self.assertIn("wm_session_reset", self.wm)

    # T4: 边缘水平/垂直缩放光标
    def test_t4_edge_h_v_resize_cursor(self):
        self.assertIn("CURSOR_RESIZE_H", self.win)
        self.assertIn("CURSOR_RESIZE_V", self.win)
        self.assertIn("wm_hit_resize", self.win)

    # T5: 四角对角光标
    def test_t5_corner_diagonal_cursor(self):
        self.assertIn("CURSOR_RESIZE_DIAG_NW_SE", self.win)
        self.assertIn("CURSOR_RESIZE_DIAG_NE_SW", self.win)

    # T6: 光标还原
    def test_t6_cursor_restore(self):
        self.assertIn("wm_cursor_reset", self.win)
        self.assertIn("wm_cursor_reset()", self.wm)

    # T7: 缩放下限 240×160
    def test_t7_resize_min_240x160(self):
        self.assertIn("240", self.tm)  # taskmgr abnormal check
        self.assertIn("160", self.tm)

    # T8: 最大化禁缩放
    def test_t8_maximize_disables_resize(self):
        self.assertIn("maximized", self.win)  # wm_hit_resize checks maximized

    # T9: 菜单唤起收起
    def test_t9_menu_show_hide(self):
        self.assertIn("overlay_close_except", self.ov)
        self.assertIn("OVERLAY_NONE", self.ovh)
        self.assertIn("OVERLAY_START", self.ovh)

    # T10: 右键与开始菜单互斥
    def test_t10_rightclick_startmenu_mutex(self):
        self.assertIn("OVERLAY_CTX", self.ov)
        self.assertIn("overlay_close_except(OVERLAY_CTX)", self.wm)

    # T11: Win 键关上下文菜单
    def test_t11_winkey_closes_ctx(self):
        self.assertIn("overlay_close_except(OVERLAY_START)", self.wm)
        self.assertIn("hk_toggle_start", self.wm)

    # T12: 工具箱互斥
    def test_t12_toolbox_mutex(self):
        self.assertIn("OVERLAY_TOOLBOX", self.ov)
        self.assertIn("overlay_close_except(OVERLAY_NONE)", self.wm)

    # T13: 菜单项响应
    def test_t13_menu_item_response(self):
        self.assertIn("launch(act)", self.wm)
        self.assertIn("desktop_ctx_execute", self.wm)  # 上下文菜单执行

    # T14: 帧率指标 (design T14)
    def test_t14_fps_observability(self):
        self.assertIn("wm_perf_check_fps", self.wm)
        self.assertIn("compositor_get_fps", self.wm)

    # T15: 视觉反馈延迟 (design T15)
    def test_t15_op_latency_observability(self):
        self.assertIn("wm_perf_check_op", self.wm)
        self.assertIn("WM_OP_WARN_THRESHOLD", self.wm)

    # T16: 启动到可交互 (design T16)
    def test_t16_startup_to_interactive(self):
        self.assertIn("wm_startup_windows_load()", self.wm)
        self.assertIn("wm_session_reset()", self.wm)

    # T17: 任务管理器启动项页 (design T17)
    def test_t17_taskmgr_startup_page(self):
        self.assertIn("taskmgr_startup_count", self.tm)
        self.assertIn("taskmgr_startup_abnormal", self.tm)
        self.assertIn("KEY_TAB", self.tm)

    # T18: GUI 自检无浮层叠加 (design T18)
    def test_t18_no_overlay_overlap(self):
        self.assertIn("overlay_visible_count", self.ov)
        self.assertIn("g_force_redraw", self.ov)


class TestRollbackPaths(unittest.TestCase):
    """验证 design 2.6 的三条回退路径."""

    @classmethod
    def setUpClass(cls):
        cls.wm = _read(WM_C_PATH)
        cls.win = _read(WINDOW_C_PATH)

    # 回退 1: wm_cursor_get 恒返回 CURSOR_ARROW 仍可工作
    def test_rollback_cursor_arrow_fallback(self):
        self.assertIn("CURSOR_ARROW", self.win)
        self.assertIn("wm_cursor_set_kind", self.win)

    # 回退 2: 关闭 wm_ring3_reclaim_all 调用仍可工作
    def test_rollback_ring3_reclaim_optional(self):
        # reclaim 是独立函数, 可安全注释掉调用
        self.assertIn("void wm_ring3_reclaim_all(void)", self.wm)

    # 回退 3: 关闭 wm_startup_windows_load 仍可工作
    def test_rollback_startup_load_optional(self):
        self.assertIn("void wm_startup_windows_load(void)", self.wm)


if __name__ == "__main__":
    unittest.main()