"""dock_macos_enhance T9: 工具提示阈值计时单元测试."""
import shutil
import unittest

from test_gui_framework import run_c
from test_dock_hysteresis import ADAPTER


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestDockTooltip(unittest.TestCase):

    def test_tip_not_visible_before_threshold(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();int x,y,w,h;
    assert(taskbar_item_rect(6,&x,&y,&w,&h));
    taskbar_draw(x+w/2,y+h/2);
    g_test_ticks+=499;anim_tick();taskbar_draw(x+w/2,y+h/2);
    int tx,ty,tw,th;assert(!tooltip_rect(&tx,&ty,&tw,&th));
    assert(g_tip.visible==0);
    return 0;
}
''', [])

    def test_tip_visible_after_threshold(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();int x,y,w,h;
    assert(taskbar_item_rect(6,&x,&y,&w,&h));
    taskbar_draw(x+w/2,y+h/2);
    g_test_ticks+=500;anim_tick();taskbar_draw(x+w/2,y+h/2);
    int tx,ty,tw,th;assert(tooltip_rect(&tx,&ty,&tw,&th));
    assert(g_tip.visible==1);
    return 0;
}
''', [])

    def test_tip_reset_on_hit_change(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();int x,y,w,h;
    assert(taskbar_item_rect(6,&x,&y,&w,&h));
    taskbar_draw(x+w/2,y+h/2);g_test_ticks+=600;anim_tick();taskbar_draw(x+w/2,y+h/2);
    assert(g_tip.visible==1);
    assert(taskbar_item_rect(5,&x,&y,&w,&h));
    taskbar_draw(x+w/2,y+h/2);
    assert(g_tip.visible==0);
    assert(g_tip.target_idx>=0);
    return 0;
}
''', [])

    def test_tip_hidden_on_leave(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();int x,y,w,h;
    assert(taskbar_item_rect(6,&x,&y,&w,&h));
    taskbar_draw(x+w/2,y+h/2);g_test_ticks+=600;anim_tick();taskbar_draw(x+w/2,y+h/2);
    assert(g_tip.visible==1);
    taskbar_draw(0,0);
    assert(g_tip.target_idx==-1&&g_tip.visible==0);
    int tx,ty,tw,th;assert(!tooltip_rect(&tx,&ty,&tw,&th));
    return 0;
}
''', [])

    def test_tip_hidden_when_menu_open(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();int x,y,w,h;
    assert(taskbar_item_rect(6,&x,&y,&w,&h));
    taskbar_draw(x+w/2,y+h/2);g_test_ticks+=600;anim_tick();taskbar_draw(x+w/2,y+h/2);
    assert(g_tip.visible==1);
    assert(taskbar_context_open(x+w/2,y+h/2));
    int tx,ty,tw,th;assert(!tooltip_rect(&tx,&ty,&tw,&th));
    return 0;
}
''', [])

    def test_tip_at_most_one(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();int x,y,w,h;
    assert(taskbar_item_rect(6,&x,&y,&w,&h));
    taskbar_draw(x+w/2,y+h/2);g_test_ticks+=600;anim_tick();taskbar_draw(x+w/2,y+h/2);
    assert(g_tip.visible>=0&&g_tip.visible<=1);
    assert(g_tip.target_idx>=-1);
    int tx,ty,tw,th;int r=tooltip_rect(&tx,&ty,&tw,&th);
    assert(r==0||r==1);
    return 0;
}
''', [])

    def test_tip_clamp_width(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();g_app[6].name="VeryLongApplicationNameForTesting";
    int x,y,w,h;assert(taskbar_item_rect(6,&x,&y,&w,&h));
    taskbar_draw(x+w/2,y+h/2);g_test_ticks+=600;anim_tick();taskbar_draw(x+w/2,y+h/2);
    int tx,ty,tw,th;assert(tooltip_rect(&tx,&ty,&tw,&th));
    assert(tw<=640-8);
    return 0;
}
''', [])

    def test_tip_clamp_x_bounds(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();g_app[6].name="Files";
    int x,y,w,h;assert(taskbar_item_rect(6,&x,&y,&w,&h));
    taskbar_draw(x+w/2,y+h/2);g_test_ticks+=600;anim_tick();taskbar_draw(x+w/2,y+h/2);
    int tx,ty,tw,th;assert(tooltip_rect(&tx,&ty,&tw,&th));
    assert(tx>=4&&tx+tw<=640-4);
    return 0;
}
''', [])

    def test_tip_session_reset(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();int x,y,w,h;
    assert(taskbar_item_rect(6,&x,&y,&w,&h));
    taskbar_draw(x+w/2,y+h/2);g_test_ticks+=600;anim_tick();taskbar_draw(x+w/2,y+h/2);
    assert(g_tip.visible==1&&g_tip.target_idx>=0);
    taskbar_session_reset();
    assert(g_tip.target_idx==-1&&g_tip.visible==0&&g_tip.hover_start_tick==0);
    return 0;
}
''', [])


if __name__ == "__main__":
    unittest.main()