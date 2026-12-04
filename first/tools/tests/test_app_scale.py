#!/usr/bin/env python3
"""test_app_scale.py - 应用控件单一缩放基准 (P2.4 / FR-UX-04)

从 app.c 提取真实宏与因子函数执行, 保证 640 逐像素一致、1920 居中、1280 不越界。
"""
import pathlib
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]
APP = (ROOT / "user/app.c").read_text(encoding="utf-8")

start = APP.index("static int app_scale_q8(")
end = APP.index("\n", APP.index("#define UY", start)) + 1
SCALE_BLOCK = APP[start:end]

HARNESS = r'''
#include <assert.h>

static int g_w = 640, g_h = 480;
#define VGA_W g_w
#define SCREEN_H g_h

''' + SCALE_BLOCK + r'''
'''


class AppScaleTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_640_identity(self):
        self.check(r'''
assert(UX(150)==300 && UX(310)==620);
assert(UY(40)==96 && UY(150)==360);
for(int x=0;x<=320;x+=37) assert(UX(x)==x*2);
for(int y=0;y<=200;y+=29) assert(UY(y)==y*480/200);
''')

    def test_1920_aspect_within_2px(self):
        self.check(r'''
g_w=640; g_h=480;
int w640=UX(320)-UX(0), h640=UY(200)-UY(0);
g_w=1920; g_h=1080;
int w1920=UX(320)-UX(0), h1920=UY(200)-UY(0);
assert(w1920>w640 && h1920>h640);
/* 同一缩放比例 (整数比较, 允许 1px 以内舍入) */
assert((w1920*h640) >= (w640*h1920)-2 && (w1920*h640) <= (w640*h1920)+2);
assert(UX(0)+w1920/2==1920/2);
assert(UY(0)+h1920/2==1080/2);
''')

    def test_1280x1024_no_clip(self):
        self.check(r'''
g_w=1280; g_h=1024;
assert(UX(310)<=1280 && UY(150)<=1024);
assert(UX(0)>=0 && UY(0)>=0);
assert(UX(320)<=1280 && UY(200)<=1024);
''')

    def test_scale_factor_unique(self):
        self.assertNotIn("VGA_W / 320", APP)
        self.assertNotIn("SCREEN_H / 200", APP)
        self.assertNotIn("SX(", APP)
        self.assertNotIn("SY(", APP)
        self.assertIn("static int app_scale_q8(void)", APP)
        self.assertIn("#define UX(x)", APP)
        self.assertIn("#define UY(y)", APP)


if __name__ == "__main__":
    unittest.main()