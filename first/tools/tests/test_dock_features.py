"""Dock persistence, live-window actions, overflow and interrupted motion."""
import shutil
import unittest

from test_gui_framework import run_c
from test_dock_hysteresis import ADAPTER as BASE


ADAPTER = BASE.replace(
    'int sysconf_save_dock(const uint8_t* apps,int count){(void)apps;(void)count;return 0;}',
    '''static int save_fail, save_count;
int sysconf_save_dock(const uint8_t* apps,int count){
    save_count++;if(save_fail)return -1;
    dock_test_conf.dock_version=0xD1;dock_test_conf.dock_count=count;
    for(int i=0;i<count;i++)dock_test_conf.dock_apps[i]=apps[i];return 0;
}''').replace(
    'int gfx_width(void) { return 640; }',
    'static int screen_width=640;int gfx_width(void) { return screen_width; }').replace(
    'int gfx_height(void) { return 480; }',
    'static int screen_height=480;int gfx_height(void) { return screen_height; }')


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestDockFeatures(unittest.TestCase):
    def test_keyboard_selection_matches_highlight_until_pointer_moves(self):
        adapter = ADAPTER.replace(
            'uint8_t theme_get_color_idx(color_token_t id) { (void)id; return 0; }',
            'uint8_t theme_get_color_idx(color_token_t id) { return (uint8_t)id; }')
        run_c(adapter + r'''
static int highlighted;
void gfx_fill_round_idx(int x,int y,int right,int bottom,int radius,uint8_t color){
    (void)x;(void)right;(void)bottom;(void)radius;
    if(color==COLOR_ACCENT_SOFT)highlighted=(y-menu_y-4)/menu_row_h()-1;
}
int main(void){
    anim_init();taskbar_init();g_app[6].open=1;int x,y,w,h,app=-1;
    assert(taskbar_item_rect(6,&x,&y,&w,&h));assert(taskbar_context_open(x+w/2,y+h/2));
    int mx=menu_x+30,my=menu_y+4+menu_row_h()+menu_row_h()/2;
    highlighted=-1;taskbar_context_draw(mx,my);assert(highlighted==0&&menu_selected==0);
    taskbar_context_key(KEY_DOWN,&app);assert(menu_selected==1);
    highlighted=-1;taskbar_context_draw(mx,my);assert(highlighted==1&&menu_keyboard);
    taskbar_context_key(KEY_DOWN,&app);
    highlighted=-1;taskbar_context_draw(mx,my);assert(highlighted==2&&menu_selected==2);
    assert(taskbar_context_key(KEY_ENTER,&app)==DOCK_CMD_CLOSE&&app==6);
    assert(taskbar_context_open(x+w/2,y+h/2));
    taskbar_context_draw(mx,my);taskbar_context_key(KEY_DOWN,&app);
    mx++;my+=3*menu_row_h();highlighted=-1;taskbar_context_draw(mx,my);
    assert(!menu_keyboard&&menu_selected==3&&highlighted==3);
    assert(taskbar_context_key(KEY_ENTER,&app)==DOCK_CMD_UNPIN&&app==6);
    return 0;
}
''', [])

    def test_mode13_menu_and_magnified_pixels_are_clickable(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();int x,y,w,h;
    assert(taskbar_item_rect(6,&x,&y,&w,&h));
    taskbar_draw(x+w/2,y+h/2);g_test_ticks+=600;anim_tick();taskbar_draw(x+w/2,y+h/2);
    assert(taskbar_hit_action(x+w/2,y-2)==6);
    int tx,ty,tw,th;assert(tooltip_rect(&tx,&ty,&tw,&th));
    assert(taskbar_hit_action(tx+tw/2,ty+th/2)==-1);
    taskbar_session_reset();screen_width=320;screen_height=200;
    assert(taskbar_item_rect(6,&x,&y,&w,&h));assert(taskbar_context_open(x+w/2,y+h/2));
    assert(menu_x>=0&&menu_x+menu_w<=320&&menu_y>=0&&menu_y+menu_h<=200);
    for(int row=0;row<6;row++)assert(menu_hit_row(menu_x+20,menu_y+4+(row+1)*menu_row_h()+menu_row_h()/2)==row);
    taskbar_context_draw(-1,-1);return 0;
}
''', [])

    def test_saved_pins_and_failed_writes_are_transactional(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();assert(pin_count==5);assert(save_count==0);
    assert(taskbar_is_pinned(ACT_TERMINAL));assert(taskbar_is_pinned(8));
    assert(taskbar_pin(12,1)==0);assert(taskbar_is_pinned(12));
    assert(taskbar_move(12,-1)==0);assert(pinned[4]==12);
    taskbar_init();assert(pinned[4]==12);assert(pin_count==6);
    save_fail=1;assert(taskbar_pin(6,0)<0);assert(taskbar_is_pinned(6));
    assert(taskbar_move(12,-1)<0);assert(pinned[4]==12);
    assert(taskbar_pin(13,1)<0);assert(taskbar_pin(16,1)<0);
    assert(taskbar_pin(ACT_START,1)<0);assert(taskbar_pin(100,1)<0);
    save_fail=0;assert(taskbar_pin(ACT_TERMINAL,0)==0);assert(!taskbar_is_pinned(8));
    taskbar_init();assert(!taskbar_is_pinned(8));
    return 0;
}
''', [])

    def test_invalid_saved_ids_do_not_launch_reused_process_slots(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();dock_test_conf.dock_version=0xD1;dock_test_conf.dock_count=2;
    dock_test_conf.dock_apps[0]=6;dock_test_conf.dock_apps[1]=13;
    taskbar_init();assert(pin_count==4);assert(!taskbar_is_pinned(13));
    dock_test_conf.dock_apps[1]=6;taskbar_init();assert(pin_count==4);
    dock_test_conf.dock_count=0;taskbar_init();assert(pin_count==0);
    int list[NAPP+4];assert(all_items(list)==2);assert(save_count==0);
    return 0;
}
''', [])

    def test_unpinned_running_items_and_terminal_launcher_stay_reachable(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();g_app[6].open=1;g_app[16].open=1;
    assert(taskbar_pin(6,0)==0);
    int list[NAPP+4],n=all_items(list),seen6=0,seen16=0,term=0;
    for(int i=0;i<n;i++){seen6+=list[i]==6;seen16+=list[i]==16;term+=list[i]==ACT_TERMINAL;assert(list[i]!=8);}
    assert(seen6==1&&seen16==1&&term==1);
    g_app[6].open=0;n=all_items(list);for(int i=0;i<n;i++)assert(list[i]!=6);
    return 0;
}
''', [])

    def test_every_item_can_be_clicked_when_all_windows_are_open(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();for(int i=0;i<13;i++)assert(taskbar_pin(i,1)==0);
    for(int i=0;i<NAPP;i++)g_app[i].open=1;
    int full[NAPP+4],count=all_items(full),seen[NAPP+4]={0};
    /* count depends on the active pinned set (slots may overlap open apps);
     * the invariant under test is that every item is reachable via paging. */
    assert(count>=2+pin_count);
    for(int pass=0;pass<3;pass++){
        screen_width=pass==0?320:pass==1?640:1920;page=0;
        for(int i=0;i<count;i++)seen[i]=0;
        for(int p=0;p<count;p++){
            int view[NAPP+4],n=items(view);
            for(int j=0;j<n;j++){
                int x,y,w,h;assert(taskbar_item_rect(view[j],&x,&y,&w,&h));
                assert(x>=0&&x+w<=screen_width&&w>=24);
                assert(taskbar_hit_action(x+w/2,y+h/2)==view[j]);
                for(int k=0;k<count;k++)if(full[k]==view[j])seen[k]=1;
            }
            taskbar_scroll(1);
        }
        for(int i=0;i<count;i++)assert(seen[i]);
    }
    return 0;
}
''', [])

    def test_context_actions_keyboard_and_write_failure(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();int x,y,w,h,app=-1;
    assert(taskbar_item_rect(6,&x,&y,&w,&h));
    assert(taskbar_context_open(x+w/2,y+h/2));
    assert(taskbar_context_key(KEY_ENTER,&app)==DOCK_CMD_LAUNCH&&app==6);
    g_app[6].open=1;assert(taskbar_context_open(x+w/2,y+h/2));
    for(int i=0;i<3;i++)taskbar_context_key(KEY_DOWN,&app);
    assert(taskbar_context_key(KEY_ENTER,&app)==DOCK_CMD_UNPIN&&app==6);
    assert(!taskbar_is_pinned(6)&&!taskbar_context_is_open());
    assert(taskbar_pin(6,1)==0);
    assert(taskbar_item_rect(ACT_TERMINAL,&x,&y,&w,&h));
    assert(taskbar_context_open(x+w/2,y+h/2));
    assert(taskbar_context_key(KEY_ENTER,&app)==DOCK_CMD_LAUNCH&&app==ACT_TERMINAL);
    g_app[16].open=1;assert(taskbar_item_rect(16,&x,&y,&w,&h));
    assert(taskbar_context_open(x+w/2,y+h/2));assert(menu_enabled(1)&&menu_enabled(2)&&!menu_enabled(3));
    assert(taskbar_context_mouse(0,0,&app)==DOCK_CMD_CHANGED&&!taskbar_context_is_open());
    return 0;
}
''', [])

    def test_mid_animation_retarget_never_resets_existing_sizes(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();dock_state_on_hit_change(2);
    for(int step=0;step<12;step++){
        g_test_ticks+=23;anim_tick();dock_state_tick();
        int before[NAPP+4];for(int i=0;i<NAPP+4;i++)before[i]=dock_render_size(i,48,150);
        dock_state_on_hit_change(step%4==3?-1:step%4+2);
        for(int i=0;i<NAPP+4;i++){
            int after=dock_render_size(i,48,150);assert(after==before[i]);
            assert(after>=48&&after<=72);
        }
    }
    dock_state_on_hit_change(-1);g_test_ticks+=200;anim_tick();dock_state_tick();
    for(int i=0;i<NAPP+4;i++)assert(dock_render_size(i,48,150)==48);
    assert(!taskbar_get_magnify_active());return 0;
}
''', [])

    def test_tooltip_and_context_are_in_dirty_bounds(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();g_app[6].name="Files";
    int x,y,w,h;assert(taskbar_item_rect(6,&x,&y,&w,&h));
    taskbar_draw(x+w/2,y+h/2);g_test_ticks+=600;anim_tick();taskbar_draw(x+w/2,y+h/2);
    int tx,ty,tw,th,rx,ry,rw,rh;assert(tooltip_rect(&tx,&ty,&tw,&th));
    taskbar_get_magnify_rect(&rx,&ry,&rw,&rh);
    assert(tx>=rx&&ty>=ry&&tx+tw<=rx+rw&&ty+th<=ry+rh);
    assert(tx>=0&&tx+tw<=640&&ty>=0);
    assert(taskbar_context_open(x+w/2,y+h/2));taskbar_get_magnify_rect(&rx,&ry,&rw,&rh);
    assert(menu_x>=rx&&menu_y>=ry&&menu_x+menu_w<=rx+rw&&menu_y+menu_h<=ry+rh);
    taskbar_session_reset();assert(!taskbar_context_is_open()&&!taskbar_get_magnify_active());return 0;
}
''', [])
