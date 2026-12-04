"""Idle redraw rates must not be reported as a saturated, slow renderer."""
import shutil
import unittest
from test_gui_framework import run_c
import test_compositor_degrade_pct as compositor_tests

ADAPTER = compositor_tests.TestT8DegradeBehavior.STUBS.replace(
    'uint32_t get_ticks(void){return 0;}',
    'static uint32_t now,cost;uint32_t get_ticks(void){return now;}')


@unittest.skipUnless(shutil.which('gcc'), 'native GCC required')
class CompositorIdleFPSTests(unittest.TestCase):
    def test_sparse_cursor_frames_are_idle_but_continuous_slow_draws_are_busy(self):
        run_c(ADAPTER + r'''
static void draw(const rect_t*r){(void)r;now+=cost;}
int main(void){
    compositor_init(draw);cost=2;compositor_compose();
    now=500;compositor_invalidate(4,4,7,1);compositor_compose();
    now=1000;compositor_tick_fps();
    assert(compositor_get_fps()==2 && !compositor_was_busy());
    cost=250;
    for(int i=0;i<4;i++){compositor_invalidate_all();compositor_compose();}
    assert(compositor_get_fps()==4 && compositor_was_busy());
    now+=1000;compositor_tick_fps();
    assert(compositor_get_fps()==0 && !compositor_was_busy());
    now=UINT32_MAX-500;compositor_init(draw);
    for(int i=0;i<4;i++){compositor_invalidate_all();compositor_compose();}
    assert(compositor_get_fps()==4 && compositor_was_busy());
    return 0;
}
''', ['user/compositor.c'])


if __name__ == '__main__':
    unittest.main()
