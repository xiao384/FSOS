"""T2: Dock 无串扰单元测试 — 严格仅悬停图标放大 (desktop_perf_fix 问题1)."""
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
class TestDockNoCrosstalk(unittest.TestCase):

    def test_held_hovered_magnified_to_72(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150;
    int h=3;
    assert(dock_size_for(h,h,-1,PHASE_HELD,1000,base,factor)==72);
    return 0;
}
''', [])

    def test_held_neighbor_dist1_returns_base(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150;
    int h=3;
    assert(dock_size_for(h-1,h,-1,PHASE_HELD,1000,base,factor)==base);
    assert(dock_size_for(h+1,h,-1,PHASE_HELD,1000,base,factor)==base);
    return 0;
}
''', [])

    def test_held_dist2_and_far_return_base(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150;
    int h=3;
    assert(dock_size_for(h-2,h,-1,PHASE_HELD,1000,base,factor)==base);
    assert(dock_size_for(h+2,h,-1,PHASE_HELD,1000,base,factor)==base);
    assert(dock_size_for(h-3,h,-1,PHASE_HELD,1000,base,factor)==base);
    assert(dock_size_for(h+3,h,-1,PHASE_HELD,1000,base,factor)==base);
    return 0;
}
''', [])

    def test_all_non_hovered_return_base(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150;
    int h=4;
    for(int i=0;i<9;i++){
        if(i==h) continue;
        assert(dock_size_for(i,h,-1,PHASE_HELD,1000,base,factor)==base);
    }
    return 0;
}
''', [])

    def test_rising_neighbor_returns_base(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150;
    int h=3;
    for(int prog=0;prog<=1000;prog+=100){
        assert(dock_size_for(h+1,h,-1,PHASE_RISING,prog,base,factor)==base);
        assert(dock_size_for(h-1,h,-1,PHASE_RISING,prog,base,factor)==base);
    }
    return 0;
}
''', [])

    def test_transition_only_hovered_and_prev_non_base(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150;
    int prev=2, h=6;
    for(int prog=0;prog<=1000;prog+=250){
        for(int i=0;i<9;i++){
            if(i==h||i==prev) continue;
            assert(dock_size_for(i,h,prev,PHASE_TRANSITION,prog,base,factor)==base);
        }
    }
    assert(dock_size_for(prev,h,prev,PHASE_TRANSITION,0,base,factor)==72);
    assert(dock_size_for(h,h,prev,PHASE_TRANSITION,0,base,factor)==base);
    assert(dock_size_for(prev,h,prev,PHASE_TRANSITION,1000,base,factor)==base);
    assert(dock_size_for(h,h,prev,PHASE_TRANSITION,1000,base,factor)==72);
    return 0;
}
''', [])

    def test_falling_old_neighbor_returns_base(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150;
    int prev=3;
    for(int prog=0;prog<=1000;prog+=250){
        assert(dock_size_for(prev-1,-1,prev,PHASE_FALLING,prog,base,factor)==base);
        assert(dock_size_for(prev+1,-1,prev,PHASE_FALLING,prog,base,factor)==base);
    }
    return 0;
}
''', [])

    def test_dist2_during_rising_stays_base(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150;
    int h=3;
    for(int prog=0;prog<=1000;prog+=100){
        assert(dock_size_for(h+2,h,-1,PHASE_RISING,prog,base,factor)==base);
        assert(dock_size_for(h-2,h,-1,PHASE_RISING,prog,base,factor)==base);
    }
    return 0;
}
''', [])

    def test_size_bounds_all_cases(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=150;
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


if __name__ == "__main__":
    unittest.main()