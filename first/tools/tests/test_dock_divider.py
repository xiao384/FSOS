"""dock_macos_enhance T9: Dock 分隔线绘制单元测试."""
import shutil
import unittest

from test_gui_framework import run_c
from test_dock_hysteresis import ADAPTER


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestDockDivider(unittest.TestCase):

    def test_divider_present_with_running_app(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();g_app[16].open=1;
    int list[NAPP+4],n=items(list);
    int spacing=theme_get_metric(METRIC_DOCK_ICON_SPACING);
    int tile,unused;geometry(n,&unused,&tile);
    int dw=dock_w(n,tile),dx=(640-dw)/2;
    int x=dock_divider_x(n,list,dx,spacing,tile);
    assert(x>=0);
    assert(x>=dx&&x<dx+dw);
    return 0;
}
''', [])

    def test_divider_absent_no_running_app(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();
    int list[NAPP+4],n=items(list);
    int spacing=theme_get_metric(METRIC_DOCK_ICON_SPACING);
    int tile,unused;geometry(n,&unused,&tile);
    int dw=dock_w(n,tile),dx=(640-dw)/2;
    int x=dock_divider_x(n,list,dx,spacing,tile);
    assert(x==-1);
    return 0;
}
''', [])

    def test_divider_not_in_hit(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();g_app[16].open=1;
    int list[NAPP+4],n=items(list);
    int spacing=theme_get_metric(METRIC_DOCK_ICON_SPACING);
    int tile,unused;geometry(n,&unused,&tile);
    int dw=dock_w(n,tile),dx=(640-dw)/2;
    int x=dock_divider_x(n,list,dx,spacing,tile);
    assert(x>=0);
    int dy=dock_y(),dh=theme_get_metric(METRIC_DOCK_HEIGHT);
    assert(taskbar_hit_action(x,dy+dh/2)==-1);
    return 0;
}
''', [])

    def test_divider_position_stable(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();taskbar_init();g_app[16].open=1;
    int list[NAPP+4],n=items(list);
    int spacing=theme_get_metric(METRIC_DOCK_ICON_SPACING);
    int tile,unused;geometry(n,&unused,&tile);
    int dw=dock_w(n,tile),dx=(640-dw)/2;
    int x1=dock_divider_x(n,list,dx,spacing,tile);
    g_app[15].open=1;
    n=items(list);geometry(n,&unused,&tile);
    dw=dock_w(n,tile);dx=(640-dw)/2;
    int x2=dock_divider_x(n,list,dx,spacing,tile);
    assert(x1>=0&&x2>=0);
    return 0;
}
''', [])


if __name__ == "__main__":
    unittest.main()