"""dock_macos_enhance T9: 最小化落点对齐单元测试."""
import shutil
import unittest

from test_gui_framework import run_c
from test_dock_hysteresis import ADAPTER


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestDockMinimizeTarget(unittest.TestCase):

    def test_item_center_returns_icon_center(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();
    int x,y,w,h;assert(taskbar_item_rect(6,&x,&y,&w,&h));
    int cx,cy;assert(taskbar_item_center(6,&cx,&cy));
    assert(cx==x+w/2);
    assert(cy==y+h/2);
    return 0;
}
''', [])

    def test_item_center_returns_0_if_not_visible(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();
    int cx,cy;
    assert(taskbar_item_center(999,&cx,&cy)==0);
    assert(taskbar_item_center(-100,&cx,&cy)==0);
    return 0;
}
''', [])

    def test_item_center_consistent_with_item_rect(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();
    for(int act=0;act<NAPP;act++){
        int x,y,w,h,cx,cy;
        if(taskbar_item_rect(act,&x,&y,&w,&h)){
            assert(taskbar_item_center(act,&cx,&cy));
            assert(cx==x+w/2&&cy==y+h/2);
        }
    }
    return 0;
}
''', [])


if __name__ == "__main__":
    unittest.main()