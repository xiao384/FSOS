"""dock_macos_enhance T9: 右键菜单完整操作单元测试."""
import shutil
import unittest

from test_gui_framework import run_c
from test_dock_hysteresis import ADAPTER


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestDockContextMenu(unittest.TestCase):

    def test_menu_app_rows_6(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();int x,y,w,h;
    assert(taskbar_item_rect(6,&x,&y,&w,&h));
    assert(taskbar_context_open(x+w/2,y+h/2));
    assert(menu_row_count()==6);
    return 0;
}
''', [])

    def test_menu_sys_rows_1(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();
    menu_action=ACT_START;
    assert(menu_row_count()==1);
    menu_action=ACT_SEARCH;
    assert(menu_row_count()==1);
    return 0;
}
''', [])

    def test_menu_open_action(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();int x,y,w,h,app=-1;
    assert(taskbar_item_rect(6,&x,&y,&w,&h));
    assert(taskbar_context_open(x+w/2,y+h/2));
    assert(taskbar_context_key(KEY_ENTER,&app)==DOCK_CMD_LAUNCH&&app==6);
    return 0;
}
''', [])

    def test_menu_remove_action(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();int x,y,w,h,app=-1;
    assert(taskbar_item_rect(6,&x,&y,&w,&h));
    assert(taskbar_context_open(x+w/2,y+h/2));
    taskbar_context_key(KEY_DOWN,&app);
    assert(taskbar_context_key(KEY_ENTER,&app)==DOCK_CMD_UNPIN&&app==6);
    assert(!taskbar_is_pinned(6));
    return 0;
}
''', [])

    def test_menu_close_on_outside_click(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();int x,y,w,h,app=-1;
    assert(taskbar_item_rect(6,&x,&y,&w,&h));
    assert(taskbar_context_open(x+w/2,y+h/2));
    assert(taskbar_context_is_open());
    assert(taskbar_context_mouse(0,0,&app)==DOCK_CMD_CHANGED);
    assert(!taskbar_context_is_open());
    return 0;
}
''', [])

    def test_menu_close_on_esc(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();int x,y,w,h,app=-1;
    assert(taskbar_item_rect(6,&x,&y,&w,&h));
    assert(taskbar_context_open(x+w/2,y+h/2));
    assert(taskbar_context_is_open());
    assert(taskbar_context_key(KEY_ESC,&app)==DOCK_CMD_CHANGED);
    assert(!taskbar_context_is_open());
    return 0;
}
''', [])

    def test_menu_reopen_replaces_old(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();int x,y,w,h;
    assert(taskbar_item_rect(6,&x,&y,&w,&h));
    assert(taskbar_context_open(x+w/2,y+h/2));
    assert(menu_action==6);
    assert(taskbar_item_rect(5,&x,&y,&w,&h));
    assert(taskbar_context_open(x+w/2,y+h/2));
    assert(menu_action==5);
    assert(taskbar_context_is_open());
    return 0;
}
''', [])


if __name__ == "__main__":
    unittest.main()