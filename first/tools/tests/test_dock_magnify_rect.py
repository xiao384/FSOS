"""T4: Dock 放大脏区覆盖与重绘策略连续单元测试."""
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
class TestDockMagnifyRect(unittest.TestCase):

    def test_base_includes_panel_shadow(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int x1,y1,w1,h1, x2,y2,w2,h2;
    taskbar_get_rect(&x1,&y1,&w1,&h1);
    taskbar_get_magnify_rect(&x2,&y2,&w2,&h2);
    assert(x1==x2 && y1==y2 && w1==w2 && h1+3==h2);
    return 0;
}
''', [])

    def test_magnify_active_base_returns_zero(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    assert(taskbar_get_magnify_active()==0);
    return 0;
}
''', [])

    def test_magnify_active_non_base_returns_one(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    g_dock_state.phase=PHASE_RISING; g_dock_state.hovered_idx=3;
    assert(taskbar_get_magnify_active()==1);
    g_dock_state.phase=PHASE_HELD;
    assert(taskbar_get_magnify_active()==1);
    g_dock_state.phase=PHASE_TRANSITION; g_dock_state.prev_hovered_idx=2;
    assert(taskbar_get_magnify_active()==1);
    g_dock_state.phase=PHASE_FALLING; g_dock_state.hovered_idx=-1; g_dock_state.prev_hovered_idx=3;
    assert(taskbar_get_magnify_active()==1);
    return 0;
}
''', [])

    def test_held_rect_extends_upward(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    g_dock_state.phase=PHASE_HELD; g_dock_state.hovered_idx=3;
    g_dock_state.prev_hovered_idx=-1; g_dock_state.magnify_anim=ANIM_INVALID;
    int mx,my,mw,mh; taskbar_get_magnify_rect(&mx,&my,&mw,&mh);
    int dx,dy,dw,dh; taskbar_get_rect(&dx,&dy,&dw,&dh);
    assert(my<dy);
    return 0;
}
''', [])

    def test_held_rect_covers_base_dock(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    g_dock_state.phase=PHASE_HELD; g_dock_state.hovered_idx=3;
    g_dock_state.prev_hovered_idx=-1; g_dock_state.magnify_anim=ANIM_INVALID;
    int mx,my,mw,mh; taskbar_get_magnify_rect(&mx,&my,&mw,&mh);
    int dx,dy,dw,dh; taskbar_get_rect(&dx,&dy,&dw,&dh);
    assert(my<=dy);
    assert(my+mh>=dy+dh);
    assert(mx<=dx);
    assert(mx+mw>=dx+dw);
    return 0;
}
''', [])

    def test_transition_covers_both_prev_and_hovered(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    g_dock_state.phase=PHASE_TRANSITION;
    g_dock_state.hovered_idx=5; g_dock_state.prev_hovered_idx=2;
    g_dock_state.magnify_anim=ANIM_INVALID;
    int mx,my,mw,mh; taskbar_get_magnify_rect(&mx,&my,&mw,&mh);
    int dx,dy,dw,dh; taskbar_get_rect(&dx,&dy,&dw,&dh);
    assert(my<dy);
    assert(my<=dy);
    assert(my+mh>=dy+dh);
    return 0;
}
''', [])

    def test_falling_rect_extends_upward(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    dock_state_on_hit_change(3);
    g_test_ticks+=200; anim_tick(); dock_state_tick();
    assert(g_dock_state.phase==PHASE_HELD);
    dock_state_on_hit_change(-1);
    assert(g_dock_state.phase==PHASE_FALLING);
    int mx,my,mw,mh; taskbar_get_magnify_rect(&mx,&my,&mw,&mh);
    int dx,dy,dw,dh; taskbar_get_rect(&dx,&dy,&dw,&dh);
    assert(my<dy);
    return 0;
}
''', [])

    def test_rect_via_state_machine_held(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    dock_state_on_hit_change(3);
    g_test_ticks+=200; anim_tick(); dock_state_tick();
    assert(g_dock_state.phase==PHASE_HELD);
    int mx,my,mw,mh; taskbar_get_magnify_rect(&mx,&my,&mw,&mh);
    int dx,dy,dw,dh; taskbar_get_rect(&dx,&dy,&dw,&dh);
    assert(my<dy);
    assert(my<=dy && my+mh>=dy+dh);
    assert(taskbar_get_magnify_active()==1);
    return 0;
}
''', [])

    def test_rect_via_state_machine_base_after_falling(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    dock_state_on_hit_change(3);
    g_test_ticks+=200; anim_tick(); dock_state_tick();
    assert(g_dock_state.phase==PHASE_HELD);
    dock_state_on_hit_change(-1);
    assert(g_dock_state.phase==PHASE_FALLING);
    g_test_ticks+=200; anim_tick(); dock_state_tick();
    assert(g_dock_state.phase==PHASE_BASE);
    int mx,my,mw,mh; taskbar_get_magnify_rect(&mx,&my,&mw,&mh);
    int dx,dy,dw,dh; taskbar_get_rect(&dx,&dy,&dw,&dh);
    assert(mx==dx && my==dy && mw==dw && mh==dh+3);
    assert(taskbar_get_magnify_active()==0);
    return 0;
}
''', [])


if __name__ == "__main__":
    unittest.main()