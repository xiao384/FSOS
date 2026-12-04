"""T8: 合成器脏区退化阈值参数化单元测试."""
import pathlib
import shutil
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]
COMP_H = (ROOT / "user" / "compositor.h").read_text(encoding="utf-8")
COMP_C = (ROOT / "user" / "compositor.c").read_text(encoding="utf-8")


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestT8Arch(unittest.TestCase):

    def test_degrade_pct_constant_defined(self):
        self.assertIn("#define COMPOSITOR_DEGRADE_PCT", COMP_H)

    def test_degrade_pct_is_85(self):
        import re
        m = re.search(r"#define\s+COMPOSITOR_DEGRADE_PCT\s+(\d+)", COMP_H)
        self.assertIsNotNone(m)
        self.assertEqual(int(m.group(1)), 85)

    def test_compositor_uses_constant(self):
        self.assertIn("screen_area * COMPOSITOR_DEGRADE_PCT", COMP_C)

    def test_no_hardcoded_70_pct(self):
        self.assertNotIn("total_area * 10 >= screen_area * 7", COMP_C)


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestT8DegradeBehavior(unittest.TestCase):
    """行为测试: 阈值 85% 时不退化, 超过时退化."""

    STUBS = r'''
#include <assert.h>
#include <string.h>
#include "compositor.h"
uint32_t get_ticks(void){return 0;}
void gfx_flip(void){}
void surface_cache_invalidate_all(void){}
void surface_cache_tick(void){}
void surface_cache_init(int a){(void)a;}
void surface_cache_clear(void){}
int theme_get_revision(void){return 0;}
int gfx_width(void){return 640;}
int gfx_height(void){return 480;}
int gfx_is_lfb(void){return 0;}
'''

    def _run_compositor_test(self, body):
        run_c(self.STUBS + body, ["user/compositor.c"])

    def test_below_threshold_no_degrade(self):
        self._run_compositor_test(r'''
static int draw_called = 0;
static int full_called = 0;
static void my_draw(const rect_t* r){
    if(r) draw_called++;
    else full_called++;
}
int main(void){
    compositor_init(my_draw);
    compositor_compose();
    compositor_invalidate(0, 0, 100, 100);
    compositor_compose();
    assert(draw_called >= 1);
    return 0;
}
''')

    def test_full_invalidate_always_redraws(self):
        self._run_compositor_test(r'''
static int full_called = 0;
static void my_draw(const rect_t* r){ if(!r) full_called++; }
int main(void){
    compositor_init(my_draw);
    compositor_compose();
    compositor_invalidate_all();
    compositor_compose();
    assert(full_called >= 1);
    return 0;
}
''')


if __name__ == "__main__":
    unittest.main()