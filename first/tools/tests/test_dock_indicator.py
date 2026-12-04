"""dock_macos_enhance T9: 活动态指示点行为回归测试."""
import shutil
import unittest

from test_gui_framework import run_c
from test_dock_hysteresis import ADAPTER


ADAPTER_COLOR = ADAPTER.replace(
    'uint8_t theme_get_color_idx(color_token_t id) { (void)id; return 0; }',
    'uint8_t theme_get_color_idx(color_token_t id) { return (uint8_t)id; }').replace(
    'int wm_get_focus(void) { return -1; }',
    'static int g_test_focus=-1; int wm_get_focus(void) { return g_test_focus; }')


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestDockIndicator(unittest.TestCase):

    def test_indicator_absent_when_not_open(self):
        run_c(ADAPTER + r'''
static int indicator_count;
void gfx_fill_round_idx(int x,int y,int right,int bottom,int radius,uint8_t color){
    (void)x;(void)right;(void)bottom;(void)color;
    if(radius==1) indicator_count++;
}
int main(void){
    anim_init();taskbar_init();
    assert(g_app[6].open==0);
    int x,y,w,h;assert(taskbar_item_rect(6,&x,&y,&w,&h));
    indicator_count=0;taskbar_draw(x+w/2,y+h/2);
    assert(indicator_count==0);
    return 0;
}
''', [])

    def test_indicator_present_when_open(self):
        run_c(ADAPTER + r'''
static int indicator_count;
void gfx_fill_round_idx(int x,int y,int right,int bottom,int radius,uint8_t color){
    (void)x;(void)right;(void)bottom;(void)color;
    if(radius==1) indicator_count++;
}
int main(void){
    anim_init();taskbar_init();g_app[6].open=1;
    int x,y,w,h;assert(taskbar_item_rect(6,&x,&y,&w,&h));
    indicator_count=0;taskbar_draw(x+w/2,y+h/2);
    assert(indicator_count>=1);
    return 0;
}
''', [])

    def test_indicator_active_color(self):
        run_c(ADAPTER_COLOR + r'''
static int last_indicator_color;
void gfx_fill_round_idx(int x,int y,int right,int bottom,int radius,uint8_t color){
    if(radius==1) last_indicator_color=color;
}
int main(void){
    anim_init();taskbar_init();g_app[6].open=1;g_test_focus=6;
    int x,y,w,h;assert(taskbar_item_rect(6,&x,&y,&w,&h));
    last_indicator_color=-1;taskbar_draw(x+w/2,y+h/2);
    assert(last_indicator_color==COLOR_ACCENT);
    return 0;
}
''', [])

    def test_indicator_inactive_color(self):
        run_c(ADAPTER_COLOR + r'''
static int last_indicator_color;
void gfx_fill_round_idx(int x,int y,int right,int bottom,int radius,uint8_t color){
    if(radius==1) last_indicator_color=color;
}
int main(void){
    anim_init();taskbar_init();g_app[6].open=1;g_test_focus=-1;
    int x,y,w,h;assert(taskbar_item_rect(6,&x,&y,&w,&h));
    last_indicator_color=-1;taskbar_draw(x+w/2,y+h/2);
    assert(last_indicator_color==COLOR_FG);
    return 0;
}
''', [])

    def test_indicator_absent_when_closed(self):
        run_c(ADAPTER + r'''
static int indicator_count;
void gfx_fill_round_idx(int x,int y,int right,int bottom,int radius,uint8_t color){
    (void)x;(void)right;(void)bottom;(void)color;
    if(radius==1) indicator_count++;
}
int main(void){
    anim_init();taskbar_init();g_app[6].open=1;
    g_app[6].open=0;
    int x,y,w,h;assert(taskbar_item_rect(6,&x,&y,&w,&h));
    indicator_count=0;taskbar_draw(x+w/2,y+h/2);
    assert(indicator_count==0);
    return 0;
}
''', [])


if __name__ == "__main__":
    unittest.main()