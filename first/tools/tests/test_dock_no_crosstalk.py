"""T3: Dock 无串扰专项测试 — 覆盖 spec 5.1.1 全部业务规则与 5.1.3 异常场景 (desktop_perf_fix 问题1)."""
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
class TestDockNoCrosstalkSpec(unittest.TestCase):

    def test_only_hovered_magnifies(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150;
    int h=4;
    assert(dock_size_for(h,h,-1,PHASE_HELD,1000,base,factor)>base);
    for(int i=0;i<9;i++) if(i!=h)
        assert(dock_size_for(i,h,-1,PHASE_HELD,1000,base,factor)==base);
    return 0;
}
''', [])

    def test_adjacent_zero_magnify(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150;
    int h=4;
    assert(dock_size_for(h-1,h,-1,PHASE_HELD,1000,base,factor)==base);
    assert(dock_size_for(h+1,h,-1,PHASE_HELD,1000,base,factor)==base);
    return 0;
}
''', [])

    def test_far_zero_magnify(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150;
    int h=4;
    for(int i=0;i<9;i++) if(i<h-1||i>h+1)
        assert(dock_size_for(i,h,-1,PHASE_HELD,1000,base,factor)==base);
    return 0;
}
''', [])

    def test_transition_third_party_constant(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150;
    int prev=1, h=7;
    for(int prog=0;prog<=1000;prog+=100)
        for(int i=0;i<9;i++)
            if(i!=h&&i!=prev)
                assert(dock_size_for(i,h,prev,PHASE_TRANSITION,prog,base,factor)==base);
    return 0;
}
''', [])

    def test_size_bounded(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150;
    for(int phase=0;phase<=4;phase++)
        for(int prog=0;prog<=1000;prog+=50)
            for(int i=0;i<12;i++)
                for(int h=-1;h<12;h++)
                    for(int p=-1;p<12;p++){
                        int s=dock_size_for(i,h,p,(dock_phase_t)phase,prog,base,factor);
                        assert(s>=base && s<=base*2);
                    }
    return 0;
}
''', [])

    def test_forbid_nonzero_decay(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150;
    int h=4;
    for(int prog=0;prog<=1000;prog+=100){
        assert(dock_size_for(h-1,h,-1,PHASE_RISING,prog,base,factor)==base);
        assert(dock_size_for(h+1,h,-1,PHASE_RISING,prog,base,factor)==base);
        assert(dock_size_for(h-1,h,-1,PHASE_HELD,prog,base,factor)==base);
        assert(dock_size_for(h+1,h,-1,PHASE_HELD,prog,base,factor)==base);
    }
    return 0;
}
''', [])

    def test_held_persists(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    dock_state_on_hit_change(4);
    g_test_ticks+=200; anim_tick(); dock_state_tick();
    assert(g_dock_state.phase==PHASE_HELD);
    int base=48, factor=150;
    assert(dock_size_for(4,4,-1,PHASE_HELD,1000,base,factor)==72);
    assert(dock_size_for(3,4,-1,PHASE_HELD,1000,base,factor)==base);
    assert(dock_size_for(5,4,-1,PHASE_HELD,1000,base,factor)==base);
    return 0;
}
''', [])

    def test_leave_shrinks(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150;
    dock_state_on_hit_change(4);
    g_test_ticks+=200; anim_tick(); dock_state_tick();
    dock_state_on_hit_change(-1);
    assert(g_dock_state.phase==PHASE_FALLING);
    g_test_ticks+=200; anim_tick(); dock_state_tick();
    assert(g_dock_state.phase==PHASE_BASE);
    for(int i=0;i<9;i++)
        assert(dock_size_for(i,-1,-1,PHASE_BASE,1000,base,factor)==base);
    return 0;
}
''', [])

    def test_hysteresis_stable(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    g_dock_state.hovered_idx=2;
    assert(dock_resolve_hit(260,440)==2);
    assert(dock_resolve_hit(234,440)==2);
    assert(dock_resolve_hit(285,440)==2);
    return 0;
}
''', [])

    def test_hit_unchanged_no_restart(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    dock_state_on_hit_change(3);
    anim_id_t a=g_dock_state.magnify_anim;
    dock_state_on_hit_change(3);
    assert(g_dock_state.magnify_anim==a);
    return 0;
}
''', [])

    def test_gradient_smooth(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150;
    int h=4;
    int prev=dock_size_for(h,h,-1,PHASE_RISING,0,base,factor);
    for(int prog=100;prog<=1000;prog+=100){
        int cur=dock_size_for(h,h,-1,PHASE_RISING,prog,base,factor);
        assert(cur-prev<=base*10/100+1);
        prev=cur;
    }
    return 0;
}
''', [])

    def test_transition_all_combos(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150;
    int n=9;
    int progs[5]={0,250,500,750,1000};
    for(int prev=0;prev<n;prev++)
        for(int h=0;h<n;h++){
            if(prev==h) continue;
            for(int pi=0;pi<5;pi++){
                int prog=progs[pi];
                int nonbase=0;
                for(int i=0;i<n;i++){
                    int s=dock_size_for(i,h,prev,PHASE_TRANSITION,prog,base,factor);
                    if(s!=base) nonbase++;
                }
                assert(nonbase<=2);
            }
        }
    return 0;
}
''', [])

    def test_session_reset(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150;
    dock_state_on_hit_change(4);
    g_test_ticks+=200; anim_tick(); dock_state_tick();
    taskbar_session_reset();
    assert(g_dock_state.phase==PHASE_BASE);
    for(int i=0;i<9;i++)
        assert(dock_size_for(i,-1,-1,PHASE_BASE,1000,base,factor)==base);
    return 0;
}
''', [])


if __name__ == "__main__":
    unittest.main()