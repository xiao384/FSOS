"""T1: Dock 放大状态机单元测试 — 验证五阶段状态机与统一尺寸计算."""
import shutil
import unittest

from test_gui_framework import run_c


ADAPTER = r'''
#include <assert.h>
#include "taskbar.c"
#include "animation.c"

static sysconf_t dock_test_conf;
/* Explicit 5-pin layout matches these fixtures' hard-coded icon coordinates. */
sysconf_t* sysconf(void){
    static const uint8_t apps[5]={6,5,8,3,10};
    if(dock_test_conf.dock_version!=0xD1){
        dock_test_conf.dock_version=0xD1;dock_test_conf.dock_count=5;
        for(int i=0;i<5;i++)dock_test_conf.dock_apps[i]=apps[i];
    }
    return &dock_test_conf;
}
int sysconf_save_dock(const uint8_t* apps,int count){(void)apps;(void)count;return 0;}
int theme_get_font_h(font_token_t id){(void)id;return 16;}
int cjk_ui_text_w(const char* s){int n=0;while(*s++)n++;return n*8;}
int cjk_ui_text_ellipsis(int x,int y,const char*s,int w,uint8_t fg,uint8_t bg){(void)x;(void)y;(void)s;(void)w;(void)fg;(void)bg;return 0;}


app_t g_app[NAPP];
int g_start_open = 0;
int wm_get_focus(void) { return -1; }
void draw_icon_big(int kind, int x, int y, int size) { (void)kind;(void)x;(void)y;(void)size; }

int theme_get_metric(metric_token_t id) {
    switch(id) {
        case METRIC_DOCK_HEIGHT: return 64;
        case METRIC_DOCK_MARGIN_BOTTOM: return 4;
        case METRIC_DOCK_ICON_SPACING: return 8;
        case METRIC_DOCK_ICON_SIZE: return 48;
        case METRIC_DOCK_MAGNIFY_FACTOR: return 150;
        default: return 10;
    }
}
uint8_t theme_get_color_idx(color_token_t id) { (void)id; return 0; }
int theme_get_radius(radius_token_t id) { (void)id; return 4; }
int theme_get_surface_alpha(void) { return 128; }

static uint32_t g_test_ticks = 0;
uint32_t get_ticks(void) { return g_test_ticks; }

int gfx_width(void) { return 640; }
int gfx_height(void) { return 480; }

void syslog(int level, const char* fmt, ...) { (void)level;(void)fmt; }
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestDockMagnifyState(unittest.TestCase):

    def test_base_state_all_base(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150;
    for(int i=0;i<10;i++)
        assert(dock_size_for(i,-1,-1,PHASE_BASE,1000,base,factor)==base);
    assert(g_dock_state.phase==PHASE_BASE);
    assert(g_dock_state.hovered_idx==-1 && g_dock_state.prev_hovered_idx==-1);
    return 0;
}
''', [])

    def test_rising_interpolation(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150, magnified=72;
    int h=3;
    assert(dock_size_for(h,h,-1,PHASE_RISING,0,base,factor)==base);
    assert(dock_size_for(h,h,-1,PHASE_RISING,500,base,factor)==base+(magnified-base)*500/1000);
    assert(dock_size_for(h,h,-1,PHASE_RISING,1000,base,factor)==magnified);
    return 0;
}
''', [])

    def test_held_maintains_magnified(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150, magnified=72;
    int h=2;
    assert(dock_size_for(h,h,-1,PHASE_HELD,1000,base,factor)==magnified);
    assert(dock_size_for(h+1,h,-1,PHASE_HELD,1000,base,factor)==base);
    assert(dock_size_for(h+2,h,-1,PHASE_HELD,1000,base,factor)==base);
    return 0;
}
''', [])

    def test_transition_dual_icon(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150, magnified=72;
    int prev=2, h=4;
    assert(dock_size_for(prev,h,prev,PHASE_TRANSITION,0,base,factor)==magnified);
    assert(dock_size_for(h,h,prev,PHASE_TRANSITION,0,base,factor)==base);
    assert(dock_size_for(prev,h,prev,PHASE_TRANSITION,500,base,factor)==base+(magnified-base)*500/1000);
    assert(dock_size_for(h,h,prev,PHASE_TRANSITION,500,base,factor)==base+(magnified-base)*500/1000);
    assert(dock_size_for(prev,h,prev,PHASE_TRANSITION,1000,base,factor)==base);
    assert(dock_size_for(h,h,prev,PHASE_TRANSITION,1000,base,factor)==magnified);
    return 0;
}
''', [])

    def test_falling_shrink(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150, magnified=72;
    int prev=3;
    assert(dock_size_for(prev,-1,prev,PHASE_FALLING,0,base,factor)==magnified);
    assert(dock_size_for(prev,-1,prev,PHASE_FALLING,500,base,factor)==base+(magnified-base)*500/1000);
    assert(dock_size_for(prev,-1,prev,PHASE_FALLING,1000,base,factor)==base);
    return 0;
}
''', [])

    def test_size_clamped(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=300;
    for(int phase=0;phase<=4;phase++)
        for(int prog=0;prog<=1000;prog+=100)
            for(int i=0;i<10;i++)
                for(int h=-1;h<10;h++)
                    for(int p=-1;p<10;p++){
                        int s=dock_size_for(i,h,p,(dock_phase_t)phase,prog,base,factor);
                        assert(s>=base && s<=base*2);
                    }
    return 0;
}
''', [])

    def test_no_crosstalk(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150, magnified=72;
    int h=5;
    assert(dock_size_for(h,h,-1,PHASE_HELD,1000,base,factor)==magnified);
    assert(dock_size_for(h-1,h,-1,PHASE_HELD,1000,base,factor)==base);
    assert(dock_size_for(h+1,h,-1,PHASE_HELD,1000,base,factor)==base);
    assert(dock_size_for(h-2,h,-1,PHASE_HELD,1000,base,factor)==base);
    assert(dock_size_for(h+2,h,-1,PHASE_HELD,1000,base,factor)==base);
    return 0;
}
''', [])

    def test_state_machine_full_cycle(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    assert(g_dock_state.phase==PHASE_BASE);

    dock_state_on_hit_change(3);
    assert(g_dock_state.phase==PHASE_RISING);
    assert(g_dock_state.hovered_idx==3 && g_dock_state.prev_hovered_idx==-1);

    g_test_ticks+=200; anim_tick(); dock_state_tick();
    assert(g_dock_state.phase==PHASE_HELD);
    assert(g_dock_state.hovered_idx==3 && g_dock_state.prev_hovered_idx==-1);

    int size_held=dock_size_for(3,g_dock_state.hovered_idx,g_dock_state.prev_hovered_idx,g_dock_state.phase,1000,48,150);
    assert(size_held==72);

    dock_state_on_hit_change(5);
    assert(g_dock_state.phase==PHASE_TRANSITION);
    assert(g_dock_state.hovered_idx==5 && g_dock_state.prev_hovered_idx==3);

    g_test_ticks+=200; anim_tick(); dock_state_tick();
    assert(g_dock_state.phase==PHASE_HELD);
    assert(g_dock_state.hovered_idx==5 && g_dock_state.prev_hovered_idx==-1);

    dock_state_on_hit_change(-1);
    assert(g_dock_state.phase==PHASE_FALLING);
    assert(g_dock_state.hovered_idx==-1 && g_dock_state.prev_hovered_idx==5);

    g_test_ticks+=200; anim_tick(); dock_state_tick();
    assert(g_dock_state.phase==PHASE_BASE);
    assert(g_dock_state.hovered_idx==-1 && g_dock_state.prev_hovered_idx==-1);
    return 0;
}
''', [])

    def test_held_no_anim_active_still_magnified(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    dock_state_on_hit_change(2);
    g_test_ticks+=200; anim_tick(); dock_state_tick();
    assert(g_dock_state.phase==PHASE_HELD);
    assert(g_dock_state.magnify_anim==ANIM_INVALID || !anim_is_active(g_dock_state.magnify_anim));
    int progress=1000;
    if(g_dock_state.magnify_anim!=ANIM_INVALID && anim_is_active(g_dock_state.magnify_anim))
        progress=anim_get_progress(g_dock_state.magnify_anim);
    int size=dock_size_for(2,g_dock_state.hovered_idx,g_dock_state.prev_hovered_idx,g_dock_state.phase,progress,48,150);
    assert(size==72);
    return 0;
}
''', [])

    def test_hit_unchanged_no_restart(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    dock_state_on_hit_change(3);
    assert(g_dock_state.phase==PHASE_RISING);
    anim_id_t first_anim=g_dock_state.magnify_anim;
    dock_state_on_hit_change(3);
    assert(g_dock_state.magnify_anim==first_anim);
    assert(g_dock_state.phase==PHASE_RISING);
    return 0;
}
''', [])

    def test_invariants(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    assert(g_dock_state.phase==PHASE_BASE);
    assert(g_dock_state.hovered_idx==-1 && g_dock_state.prev_hovered_idx==-1);

    dock_state_on_hit_change(2);
    assert(g_dock_state.phase!=PHASE_BASE);
    assert(g_dock_state.hovered_idx>=0);

    g_test_ticks+=200; anim_tick(); dock_state_tick();
    assert(g_dock_state.phase==PHASE_HELD);
    assert(g_dock_state.prev_hovered_idx==-1 && g_dock_state.hovered_idx>=0);

    dock_state_on_hit_change(4);
    assert(g_dock_state.phase==PHASE_TRANSITION);
    assert(g_dock_state.hovered_idx>=0 && g_dock_state.prev_hovered_idx>=0);
    assert(g_dock_state.prev_hovered_idx!=g_dock_state.hovered_idx);

    g_test_ticks+=200; anim_tick(); dock_state_tick();
    assert(g_dock_state.phase==PHASE_HELD);
    assert(g_dock_state.prev_hovered_idx==-1 && g_dock_state.hovered_idx>=0);

    dock_state_on_hit_change(-1);
    assert(g_dock_state.phase==PHASE_FALLING);
    assert(g_dock_state.hovered_idx==-1 && g_dock_state.prev_hovered_idx>=0);

    g_test_ticks+=200; anim_tick(); dock_state_tick();
    assert(g_dock_state.phase==PHASE_BASE);
    assert(g_dock_state.hovered_idx==-1 && g_dock_state.prev_hovered_idx==-1);
    return 0;
}
''', [])


if __name__ == "__main__":
    unittest.main()