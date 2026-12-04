"""Dock state progresses without painting; damage erases every previous pixel."""
import shutil
import unittest

from test_gui_framework import run_c
from test_dock_features import ADAPTER


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestDockUpdate(unittest.TestCase):
    def test_idle_tooltip_appears_without_draw_and_does_not_refresh_forever(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();int x,y,w,h,rx,ry,rw,rh;
    assert(taskbar_item_rect(6,&x,&y,&w,&h));
    assert(taskbar_update(x+w/2,y+h/2));assert(taskbar_take_dirty(&rx,&ry,&rw,&rh));
    g_test_ticks=200;anim_tick();taskbar_update(x+w/2,y+h/2);taskbar_take_dirty(&rx,&ry,&rw,&rh);
    g_test_ticks=499;assert(!taskbar_update(x+w/2,y+h/2));assert(!g_tip.visible);
    assert(!taskbar_take_dirty(&rx,&ry,&rw,&rh));
    g_test_ticks=500;assert(taskbar_update(x+w/2,y+h/2));assert(g_tip.visible);
    int tx,ty,tw,th;assert(tooltip_rect(&tx,&ty,&tw,&th));
    assert(taskbar_take_dirty(&rx,&ry,&rw,&rh));
    assert(rx<=tx&&ry<=ty&&rx+rw>=tx+tw&&ry+rh>=ty+th);
    for(int i=0;i<1000;i++){g_test_ticks+=16;anim_tick();assert(!taskbar_update(x+w/2,y+h/2));}
    assert(!taskbar_take_dirty(&rx,&ry,&rw,&rh));return 0;
}
''', [])

    def test_leave_erases_tooltip_shadow_and_final_magnification_frame(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();int x,y,w,h,rx,ry,rw,rh;
    assert(taskbar_item_rect(6,&x,&y,&w,&h));taskbar_update(x+w/2,y+h/2);
    g_test_ticks=600;anim_tick();taskbar_update(x+w/2,y+h/2);
    int tx,ty,tw,th;assert(tooltip_rect(&tx,&ty,&tw,&th));taskbar_take_dirty(&rx,&ry,&rw,&rh);
    assert(taskbar_update(0,0));assert(taskbar_take_dirty(&rx,&ry,&rw,&rh));
    assert(rx<=tx&&ry<=ty&&rx+rw>=tx+tw&&ry+rh>=ty+th);
    int ox,oy,ow,oh;taskbar_get_magnify_rect(&ox,&oy,&ow,&oh);
    g_test_ticks+=200;anim_tick();assert(taskbar_update(0,0));
    assert(g_dock_state.phase==PHASE_BASE);assert(taskbar_take_dirty(&rx,&ry,&rw,&rh));
    assert(rx<=ox&&ry<=oy&&rx+rw>=ox+ow&&ry+rh>=oy+oh);
    taskbar_get_rect(&x,&y,&w,&h);assert(ry+rh>=y+h+3);
    assert(!taskbar_update(0,0));return 0;
}
''', [])

    def test_dynamic_list_change_resets_hover_timer_and_cleans_old_layout(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();int x,y,w,h,rx,ry,rw,rh;
    assert(taskbar_item_rect(6,&x,&y,&w,&h));taskbar_update(x+w/2,y+h/2);
    g_test_ticks=600;anim_tick();taskbar_update(x+w/2,y+h/2);assert(g_tip.visible);
    int ox,oy,ow,oh;taskbar_get_magnify_rect(&ox,&oy,&ow,&oh);taskbar_take_dirty(&rx,&ry,&rw,&rh);
    g_app[16].open=1;assert(taskbar_update(x+w/2,y+h/2));assert(!g_tip.visible);
    assert(g_tip.hover_start_tick==g_test_ticks||g_tip.target_idx<0);
    assert(taskbar_take_dirty(&rx,&ry,&rw,&rh));
    assert(rx<=ox&&ry<=oy&&rx+rw>=ox+ow&&ry+rh>=oy+oh);
    assert(taskbar_item_rect(16,&x,&y,&w,&h));assert(taskbar_context_open(x+w/2,y+h/2));
    taskbar_update(x+w/2,y+h/2);taskbar_take_dirty(&rx,&ry,&rw,&rh);
    ox=menu_x;oy=menu_y;ow=menu_w;oh=menu_h;
    g_app[16].open=0;assert(taskbar_update(0,0));assert(!taskbar_context_is_open());
    assert(taskbar_take_dirty(&rx,&ry,&rw,&rh));
    assert(rx<=ox&&ry<=oy&&rx+rw>=ox+ow&&ry+rh>=oy+oh);return 0;
}
''', [])

    def test_magnified_tip_stays_hovered_but_neighbor_click_is_stable(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();int x,y,w,h;
    assert(taskbar_item_rect(6,&x,&y,&w,&h));taskbar_update(x+w/2,y+h/2);
    g_test_ticks=200;anim_tick();taskbar_update(x+w/2,y+h/2);
    int old=g_dock_state.hovered_idx;taskbar_update(x+w/2,y-2);
    assert(g_dock_state.hovered_idx==old&&g_dock_state.phase==PHASE_HELD);
    assert(taskbar_hit_action(x+w/2,y-2)==6);
    assert(taskbar_item_rect(5,&x,&y,&w,&h));
    assert(taskbar_hit_action(x,y+h/2)==5);return 0;
}
''', [])

    def test_press_animation_last_frame_is_damaged(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();int x,y,w,h;
    taskbar_update(0,0);taskbar_take_dirty(&x,&y,&w,&h);
    taskbar_feedback(6);assert(taskbar_update(0,0));taskbar_take_dirty(&x,&y,&w,&h);
    g_test_ticks=200;anim_tick();assert(taskbar_update(0,0));
    assert(taskbar_take_dirty(&x,&y,&w,&h));assert(!taskbar_update(0,0));return 0;
}
''', [])

    def test_menu_disabled_items_and_all_live_actions(self):
        run_c(ADAPTER + r'''
static void open_menu(int action){
    int x,y,w,h;assert(taskbar_item_rect(action,&x,&y,&w,&h));
    assert(taskbar_context_open(x+w/2,y+h/2));
}
static int choose(int row,int*app){
    return taskbar_context_mouse(menu_x+20,menu_y+4+(row+1)*menu_row_h()+menu_row_h()/2,app);
}
int main(void){
    anim_init();taskbar_init();int app=-1;
    open_menu(6);assert(!menu_enabled(1)&&!menu_enabled(2)&&menu_enabled(3));
    assert(!menu_enabled(4)&&menu_enabled(5));assert(choose(1,&app)==DOCK_CMD_NONE);
    g_app[6].open=1;assert(choose(1,&app)==DOCK_CMD_MINIMIZE&&app==6);
    open_menu(6);assert(choose(2,&app)==DOCK_CMD_CLOSE&&app==6);
    open_menu(6);assert(choose(5,&app)==DOCK_CMD_CHANGED);assert(pinned[1]==6);
    open_menu(6);assert(choose(4,&app)==DOCK_CMD_CHANGED);assert(pinned[0]==6);
    open_menu(6);assert(choose(3,&app)==DOCK_CMD_UNPIN);assert(!taskbar_is_pinned(6)&&g_app[6].open);
    open_menu(6);assert(choose(3,&app)==DOCK_CMD_CHANGED);assert(taskbar_is_pinned(6));
    g_app[6].minimized=1;open_menu(6);assert(!menu_enabled(1)&&menu_enabled(2));
    assert(choose(0,&app)==DOCK_CMD_LAUNCH&&app==6);
    open_menu(ACT_TERMINAL);assert(!menu_enabled(1)&&!menu_enabled(2)&&menu_enabled(3));
    open_menu(ACT_START);assert(menu_row_count()==1&&choose(0,&app)==DOCK_CMD_LAUNCH&&app==ACT_START);
    open_menu(ACT_SEARCH);assert(menu_row_count()==1&&choose(0,&app)==DOCK_CMD_LAUNCH&&app==ACT_SEARCH);
    return 0;
}
''', [])

    def test_failed_menu_save_remains_open_and_preserves_layout(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();int x,y,w,h,app=-1;
    assert(taskbar_item_rect(6,&x,&y,&w,&h));assert(taskbar_context_open(x+w/2,y+h/2));
    save_fail=1;assert(menu_activate(3,&app)==DOCK_CMD_SAVE_FAILED);
    assert(menu_error&&menu_open&&taskbar_is_pinned(6));
    assert(menu_activate(5,&app)==DOCK_CMD_SAVE_FAILED);assert(pinned[0]==6);
    save_fail=0;assert(menu_activate(5,&app)==DOCK_CMD_CHANGED);assert(pinned[1]==6);return 0;
}
''', [])

    def test_overflow_divider_only_between_fixed_and_running_items(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();screen_width=320;for(int i=0;i<NAPP;i++)g_app[i].open=1;
    int saw_boundary=0;
    for(int pass=0;pass<12;pass++){
        int list[NAPP+4],n=items(list),x,tile;geometry(n,&x,&tile);
        int spacing=theme_get_metric(METRIC_DOCK_ICON_SPACING),dx=(screen_width-dock_w(n,tile))/2;
        int divider=dock_divider_x(n,list,dx,spacing,tile),expected=-1;
        for(int i=1;i<n;i++)if(list[i]>=0&&g_app[list[i]].open&&(list[i]==8||!taskbar_is_pinned(list[i]))&&
            ((list[i-1]!=8&&taskbar_is_pinned(list[i-1]))||list[i-1]==ACT_START||list[i-1]==ACT_SEARCH))expected=i;
        if(expected<0)assert(divider<0);
        else {assert(divider==dx+expected*(tile+spacing));saw_boundary=1;}
        taskbar_scroll(1);
    }
    assert(saw_boundary);return 0;
}
''', [])
