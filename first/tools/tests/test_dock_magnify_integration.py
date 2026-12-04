"""T7: Dock 悬停放大治理集成验收 — 覆盖 design 2.3.1 六类业务场景."""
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

static int base_size=48, factor=150;

static void frame(int mx, int my) {
    g_test_ticks += 16;
    anim_tick();
    taskbar_draw(mx, my);
}


static int current_size(int i) {
    int progress=1000;
    if(g_dock_state.magnify_anim!=ANIM_INVALID && anim_is_active(g_dock_state.magnify_anim))
        progress=anim_get_progress(g_dock_state.magnify_anim);
    return dock_size_for(i,g_dock_state.hovered_idx,g_dock_state.prev_hovered_idx,g_dock_state.phase,progress,base_size,factor);
}
static void check_size_bounds(void) {
    for(int i=0;i<7;i++){
        int s=current_size(i);
        assert(s>=base_size && s<=base_size*2);
    }
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestDockMagnifyIntegration(unittest.TestCase):

    def test_scenario1_hover_magnify_hold_leave(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    frame(316,440);
    assert(g_dock_state.phase==PHASE_RISING);
    assert(g_dock_state.hovered_idx==3);
    g_test_ticks+=200; anim_tick(); taskbar_draw(316,440);
    assert(g_dock_state.phase==PHASE_HELD);
    assert(current_size(3)==72);
    frame(100,440);
    assert(g_dock_state.phase==PHASE_FALLING);
    g_test_ticks+=200; anim_tick(); taskbar_draw(100,440);
    assert(g_dock_state.phase==PHASE_BASE);
    assert(g_dock_state.hovered_idx==-1);
    return 0;
}
''', [])

    def test_scenario2_move_within_hit_area(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    frame(316,440);
    g_test_ticks+=200; anim_tick(); taskbar_draw(316,440);
    assert(g_dock_state.phase==PHASE_HELD);
    assert(g_dock_state.hovered_idx==3);
    frame(320,440);
    assert(g_dock_state.phase==PHASE_HELD);
    assert(g_dock_state.hovered_idx==3);
    frame(310,440);
    assert(g_dock_state.phase==PHASE_HELD);
    assert(g_dock_state.hovered_idx==3);
    return 0;
}
''', [])

    def test_scenario3_boundary_hysteresis(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    frame(260,440);
    g_test_ticks+=200; anim_tick(); taskbar_draw(260,440);
    assert(g_dock_state.hovered_idx==2);
    frame(285,440);
    assert(g_dock_state.hovered_idx==2);
    frame(260,440);
    assert(g_dock_state.hovered_idx==2);
    return 0;
}
''', [])

    def test_scenario4_a_to_b_transition(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    frame(260,440);
    g_test_ticks+=200; anim_tick(); taskbar_draw(260,440);
    assert(g_dock_state.phase==PHASE_HELD);
    assert(g_dock_state.hovered_idx==2);
    frame(372,440);
    assert(g_dock_state.phase==PHASE_TRANSITION);
    assert(g_dock_state.hovered_idx==4);
    assert(g_dock_state.prev_hovered_idx==2);
    g_test_ticks+=200; anim_tick(); taskbar_draw(372,440);
    assert(g_dock_state.phase==PHASE_HELD);
    assert(g_dock_state.hovered_idx==4);
    assert(g_dock_state.prev_hovered_idx==-1);
    return 0;
}
''', [])

    def test_scenario5_leave_dock_all_shrink(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    frame(260,440);
    g_test_ticks+=200; anim_tick(); taskbar_draw(260,440);
    assert(g_dock_state.phase==PHASE_HELD);
    frame(260,400);
    assert(g_dock_state.phase==PHASE_FALLING);
    g_test_ticks+=200; anim_tick(); taskbar_draw(260,400);
    assert(g_dock_state.phase==PHASE_BASE);
    for(int i=0;i<7;i++) assert(current_size(i)==base_size);
    return 0;
}
''', [])

    def test_scenario6_session_reset(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    frame(260,440);
    g_test_ticks+=200; anim_tick(); taskbar_draw(260,440);
    assert(g_dock_state.phase==PHASE_HELD);
    taskbar_session_reset();
    assert(g_dock_state.phase==PHASE_BASE);
    assert(g_dock_state.hovered_idx==-1);
    assert(g_dock_state.prev_hovered_idx==-1);
    assert(taskbar_get_magnify_active()==0);
    return 0;
}
''', [])

    def test_invariant_at_most_one_hit(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    frame(316,440);
    assert(g_dock_state.hovered_idx>=-1);
    if(g_dock_state.hovered_idx>=0) assert(g_dock_state.hovered_idx<7);
    frame(260,440);
    assert(g_dock_state.hovered_idx>=-1);
    if(g_dock_state.hovered_idx>=0) assert(g_dock_state.hovered_idx<7);
    frame(100,440);
    assert(g_dock_state.hovered_idx==-1 || g_dock_state.hovered_idx>=0);
    return 0;
}
''', [])

    def test_invariant_size_bounds(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    frame(316,440);
    check_size_bounds();
    g_test_ticks+=100; anim_tick(); taskbar_draw(316,440);
    check_size_bounds();
    g_test_ticks+=100; anim_tick(); taskbar_draw(316,440);
    check_size_bounds();
    frame(372,440);
    check_size_bounds();
    g_test_ticks+=200; anim_tick(); taskbar_draw(372,440);
    check_size_bounds();
    return 0;
}
''', [])

    def test_invariant_dist2_no_magnify(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    frame(316,440);
    g_test_ticks+=200; anim_tick(); taskbar_draw(316,440);
    assert(g_dock_state.phase==PHASE_HELD);
    assert(g_dock_state.hovered_idx==3);
    assert(current_size(0)==base_size);
    assert(current_size(1)==base_size);
    assert(current_size(5)==base_size);
    assert(current_size(6)==base_size);
    return 0;
}
''', [])

    def test_magnify_rect_covers_during_held(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    frame(316,440);
    g_test_ticks+=200; anim_tick(); taskbar_draw(316,440);
    assert(g_dock_state.phase==PHASE_HELD);
    int mx,my,mw,mh; taskbar_get_magnify_rect(&mx,&my,&mw,&mh);
    int dx,dy,dw,dh; taskbar_get_rect(&dx,&dy,&dw,&dh);
    assert(my<dy);
    assert(my<=dy && my+mh>=dy+dh);
    assert(taskbar_get_magnify_active()==1);
    return 0;
}
''', [])

    def test_no_jump_on_rapid_boundary(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    frame(260,440);
    g_test_ticks+=200; anim_tick(); taskbar_draw(260,440);
    assert(g_dock_state.hovered_idx==2);
    int h=g_dock_state.hovered_idx;
    frame(285,440);
    assert(g_dock_state.hovered_idx==h);
    frame(260,440);
    assert(g_dock_state.hovered_idx==h);
    frame(285,440);
    assert(g_dock_state.hovered_idx==h);
    return 0;
}
''', [])


if __name__ == "__main__":
    unittest.main()