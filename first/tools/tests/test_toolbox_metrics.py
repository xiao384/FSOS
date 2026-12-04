#!/usr/bin/env python3
"""test_toolbox_metrics.py - toolbox 连续档位度量 (P2.3 / FR-UX-07)

抽取 toolbox.c 的真实插值实现, 验证 640 恒等、相邻像素无跳变。
"""
import pathlib
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]
TOOLBOX = (ROOT / "user/toolbox.c").read_text(encoding="utf-8")


def extract(signature):
    start = TOOLBOX.index(signature)
    opening = TOOLBOX.index("{", start)
    depth, end = 1, opening + 1
    while depth:
        depth += (TOOLBOX[end] == "{") - (TOOLBOX[end] == "}")
        end += 1
    return TOOLBOX[start:end]


METRICS = r'''
#include <assert.h>

#define TBX_BASE_W 640
#define TBX_RAMP_W 960
typedef struct {
    int tile_w, tile_h, gap, icon, pad, title, foot;
} toolbox_metrics_t;

static int g_w = 640;
#undef VGA_W
#define VGA_W g_w

''' + "\n\n".join((
    extract("static int tbx_t_q8("),
    extract("static int tbx_lerp("),
    extract("static void toolbox_metrics("),
)) + r'''

static void snapshot(int w, int out[7]) {
    g_w = w;
    toolbox_metrics_t m;
    toolbox_metrics(&m);
    out[0] = m.tile_w; out[1] = m.tile_h; out[2] = m.gap;
    out[3] = m.icon;   out[4] = m.pad;   out[5] = m.title;
    out[6] = m.foot;
}
'''


class ToolboxMetricsTests(unittest.TestCase):

    def check(self, body):
        run_c(METRICS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_640_identity(self):
        self.check(r'''
int v[7]; snapshot(640, v);
assert(v[0]==84 && v[1]==64 && v[2]==6 && v[3]==26 && v[4]==10 && v[5]==32 && v[6]==22);
''')

    def test_719_721_delta_le_2(self):
        self.check(r'''
int a[7], b[7]; snapshot(719, a); snapshot(721, b);
for(int i=0;i<7;i++) assert((a[i]>b[i]?a[i]-b[i]:b[i]-a[i])<=2);
''')

    def test_1399_1401_no_jump(self):
        self.check(r'''
int a[7], b[7]; snapshot(1399, a); snapshot(1401, b);
for(int i=0;i<7;i++) assert((a[i]>b[i]?a[i]-b[i]:b[i]-a[i])<=2);
''')

    def test_panel_within_topbar_and_dock(self):
        # 面板高度按 3 行估算, 底部必须留在任务栏上方 12px。
        self.check(r'''
int v[7]; snapshot(1920, v);
int panel_h = v[5] + v[4] + 3*v[1] + 2*v[2] + v[6];
int topbar = 28, taskbar_y = 1004;
int lo = topbar + 8, hi = taskbar_y - panel_h - 12;
int y = topbar + 40;
if(hi < lo) hi = lo;
if(y < lo) y = lo;
if(y > hi) y = hi;
assert(y >= lo && y + panel_h <= taskbar_y - 12);
''')

    def test_min_cols_kept(self):
        self.assertIn("#define TBX_MIN_COLS   3", TOOLBOX)
        self.assertIn("if (c < TBX_MIN_COLS) c = TBX_MIN_COLS;", TOOLBOX)
        self.assertNotIn("static int compact(void)", TOOLBOX)
        self.assertNotIn("static int wide(void)", TOOLBOX)


if __name__ == "__main__":
    unittest.main()