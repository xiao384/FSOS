"""T2: Dock 命中滞回判定单元测试 — ±2px 空间滞回消除边界抖动."""
import shutil
import unittest

from test_gui_framework import run_c


ADAPTER = r'''
#include <assert.h>
#include "taskbar.c"
#include "animation.c"

static sysconf_t dock_test_conf;
/* Explicit 5-pin layout matches the fixture's hard-coded icon coordinates.
 * Production defaults to 4 pins; pinning the test config keeps these tests
 * independent of future default changes. */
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
class TestDockHysteresis(unittest.TestCase):

    def test_hysteresis_returns_zero_when_no_hover(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    assert(taskbar_in_hysteresis(260,440,-1)==0);
    assert(taskbar_in_hysteresis(260,440,-100)==0);
    return 0;
}
''', [])

    def test_hysteresis_inside_hit_rect(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    assert(taskbar_in_hysteresis(260,440,2)==1);
    assert(taskbar_in_hysteresis(236,412,2)==1);
    assert(taskbar_in_hysteresis(283,475,2)==1);
    return 0;
}
''', [])

    def test_hysteresis_in_expanded_zone(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    assert(taskbar_in_hysteresis(234,410,2)==1);
    assert(taskbar_in_hysteresis(285,477,2)==1);
    assert(taskbar_in_hysteresis(234,440,2)==1);
    return 0;
}
''', [])

    def test_hysteresis_outside_expanded_zone(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    assert(taskbar_in_hysteresis(233,440,2)==0);
    assert(taskbar_in_hysteresis(286,440,2)==0);
    assert(taskbar_in_hysteresis(260,409,2)==0);
    assert(taskbar_in_hysteresis(260,478,2)==0);
    return 0;
}
''', [])

    def test_resolve_hit_maintains_inside(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    g_dock_state.hovered_idx=2;
    assert(dock_resolve_hit(260,440)==2);
    assert(dock_resolve_hit(236,412)==2);
    return 0;
}
''', [])

    def test_resolve_hit_switches_to_adjacent(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    g_dock_state.hovered_idx=2;
    assert(dock_resolve_hit(310,440)==3);
    assert(dock_resolve_hit(200,440)==1);
    return 0;
}
''', [])

    def test_resolve_hit_hysteresis_holds_at_boundary(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    g_dock_state.hovered_idx=2;
    assert(dock_resolve_hit(234,440)==2);
    assert(dock_resolve_hit(285,440)==2);
    return 0;
}
''', [])

    def test_resolve_hit_leaves_dock_vertically(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    g_dock_state.hovered_idx=2;
    assert(dock_resolve_hit(260,400)==-1);
    assert(dock_resolve_hit(260,480)==-1);
    return 0;
}
''', [])

    def test_resolve_hit_leaves_dock_horizontally(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    g_dock_state.hovered_idx=2;
    assert(dock_resolve_hit(100,440)==-1);
    assert(dock_resolve_hit(600,440)==-1);
    return 0;
}
''', [])

    def test_resolve_hit_no_hover_switches_normally(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    g_dock_state.hovered_idx=-1;
    assert(dock_resolve_hit(260,440)==2);
    assert(dock_resolve_hit(310,440)==3);
    return 0;
}
''', [])

    def test_resolve_hit_gap_between_icons(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    g_dock_state.hovered_idx=2;
    assert(dock_resolve_hit(290,440)==-1);
    return 0;
}
''', [])


if __name__ == "__main__":
    unittest.main()