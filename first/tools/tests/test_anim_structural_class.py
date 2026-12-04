"""T9: 滚动与结构性重绘解耦单元测试 — anim_structural_active 分类判定."""
import pathlib
import re
import shutil
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]
ANIM_H = (ROOT / "user" / "animation.h").read_text(encoding="utf-8")
ANIM_C = (ROOT / "user" / "animation.c").read_text(encoding="utf-8")
WM_C = (ROOT / "user" / "wm.c").read_text(encoding="utf-8")


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestT9Arch(unittest.TestCase):

    def test_anim_structural_active_declared(self):
        self.assertIn("int anim_structural_active(void);", ANIM_H)

    def test_anim_structural_active_implemented(self):
        self.assertIn("int anim_structural_active(void)", ANIM_C)

    def test_instance_t_has_type_field(self):
        self.assertIn("anim_type_t type", ANIM_C)

    def test_anim_create_stores_type(self):
        self.assertIn("pool[i].type=type", ANIM_C)

    def test_wm_uses_anim_structural_active(self):
        self.assertIn("anim_structural_active()", WM_C)

    def test_wm_structural_excludes_magnify(self):
        start = WM_C.index("int structural =")
        block = WM_C[start:WM_C.index(";", start) + 1]
        self.assertNotIn("taskbar_get_magnify_active()", block)

    def test_wm_updates_dock_and_consumes_damage_before_dirty_decision(self):
        tick = WM_C.index("int anim_active = anim_tick();")
        update = WM_C.index("taskbar_update(mx,my);", tick)
        damage = WM_C.index("taskbar_take_dirty(&dx,&dy,&dw,&dh)", update)
        invalidate = WM_C.index("compositor_invalidate(dx,dy,dw,dh)", damage)
        dirty = WM_C.index("int dirty = compositor_has_dirty()", tick)
        self.assertLess(tick, update)
        self.assertLess(update, damage)
        self.assertLess(damage, invalidate)
        self.assertLess(invalidate, dirty)


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestT9AnimStructuralBehavior(unittest.TestCase):
    """行为测试: anim_structural_active 只对结构性动画返回 1."""

    STUBS = r'''
#include <assert.h>
#include "animation.h"
static uint32_t g_now = 0;
uint32_t get_ticks(void){return g_now;}
'''

    def _run(self, body):
        run_c(self.STUBS + body, ["user/animation.c"])

    def test_no_active_returns_zero(self):
        self._run(r'''
int main(void){
    anim_init();
    assert(anim_structural_active() == 0);
    return 0;
}
''')

    def test_window_open_is_structural(self):
        self._run(r'''
int main(void){
    anim_init();
    anim_id_t id = anim_create(ANIM_WINDOW_OPEN, 200);
    assert(id != ANIM_INVALID);
    assert(anim_structural_active() == 1);
    return 0;
}
''')

    def test_window_close_is_structural(self):
        self._run(r'''
int main(void){
    anim_init();
    anim_create(ANIM_WINDOW_CLOSE, 200);
    assert(anim_structural_active() == 1);
    return 0;
}
''')

    def test_startmenu_open_is_structural(self):
        self._run(r'''
int main(void){
    anim_init();
    anim_create(ANIM_STARTMENU_OPEN, 200);
    assert(anim_structural_active() == 1);
    return 0;
}
''')

    def test_snap_preview_is_structural(self):
        self._run(r'''
int main(void){
    anim_init();
    anim_create(ANIM_SNAP_PREVIEW, 200);
    assert(anim_structural_active() == 1);
    return 0;
}
''')

    def test_hover_not_structural(self):
        self._run(r'''
int main(void){
    anim_init();
    anim_create(ANIM_HOVER, 200);
    assert(anim_structural_active() == 0);
    return 0;
}
''')

    def test_button_press_not_structural(self):
        self._run(r'''
int main(void){
    anim_init();
    anim_create(ANIM_BUTTON_PRESS, 200);
    assert(anim_structural_active() == 0);
    return 0;
}
''')

    def test_dock_magnify_not_structural(self):
        self._run(r'''
int main(void){
    anim_init();
    anim_create(ANIM_DOCK_MAGNIFY, 200);
    assert(anim_structural_active() == 0);
    return 0;
}
''')

    def test_launcher_open_not_structural(self):
        self._run(r'''
int main(void){
    anim_init();
    anim_create(ANIM_LAUNCHER_OPEN, 200);
    assert(anim_structural_active() == 0);
    return 0;
}
''')

    def test_mixed_structural_and_local(self):
        self._run(r'''
int main(void){
    anim_init();
    anim_create(ANIM_HOVER, 200);
    anim_create(ANIM_DOCK_MAGNIFY, 200);
    assert(anim_structural_active() == 0);
    anim_create(ANIM_WINDOW_OPEN, 200);
    assert(anim_structural_active() == 1);
    return 0;
}
''')

    def test_completed_anim_not_structural(self):
        self._run(r'''
int main(void){
    anim_init();
    anim_create(ANIM_WINDOW_OPEN, 100);
    g_now = 200;
    anim_tick();
    assert(anim_structural_active() == 0);
    return 0;
}
''')

    def test_wm_still_requests_structural_redraw_on_animation_completion_frame(self):
        # Execute the actual WM pre-tick capture and redraw expression, together
        # with the real animation pool. Reading only the post-tick state loses
        # the final geometry even though anim_tick reports one last dirty frame.
        before = re.search(r"int structural_was_active\s*=.*?;", WM_C).group(0)
        tick = re.search(r"int anim_active\s*=\s*anim_tick\(\)\s*;", WM_C).group(0)
        decision = re.search(r"int structural\s*=.*?;", WM_C, re.S).group(0)
        self._run(r'''
static int frame(int* changed) {
    int s_first=0,btn_changed=0,tip_changed=0,g_ctx_open=0,g_force_redraw=0;
''' + before + "\n" + tick + "\n" + decision + r'''
    *changed=anim_active;return structural;
}
int main(void){
    anim_type_t types[]={ANIM_WINDOW_OPEN,ANIM_WINDOW_CLOSE,ANIM_WINDOW_MINIMIZE,
        ANIM_WINDOW_RESTORE,ANIM_STARTMENU_OPEN,ANIM_STARTMENU_CLOSE,ANIM_SNAP_PREVIEW};
    for(unsigned i=0;i<sizeof types/sizeof types[0];i++) {
        anim_init();g_now=1000;anim_id_t id=anim_create(types[i],100);assert(id!=ANIM_INVALID);
        int dirty=0;g_now=1099;assert(frame(&dirty) && dirty && anim_is_active(id));
        g_now=1100;assert(frame(&dirty) && dirty && !anim_is_active(id));
        g_now=1101;assert(!frame(&dirty) && !dirty);
    }
    anim_init();g_now=2000;anim_create(ANIM_DOCK_MAGNIFY,100);
    g_now=2100;int dirty=0;assert(!frame(&dirty) && dirty);
    return 0;
}
''')


if __name__ == "__main__":
    unittest.main()
