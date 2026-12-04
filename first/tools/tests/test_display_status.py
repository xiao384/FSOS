#!/usr/bin/env python3
"""test_display_status.py - gfx_display_status/报告行 (P0.5)

抽取 gfx.c 的真实函数体执行, 覆盖路径判定、低内存来源读取与
`[disp]` 单行字段顺序 (静态) 及调用位置 (静态)。
"""
import pathlib
import re
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]
GFX_C = (ROOT / "kernel/drivers/gfx.c").read_text(encoding="utf-8")


def extract(signature):
    start = GFX_C.index(signature)
    opening = GFX_C.index("{", start)
    depth, end = 1, opening + 1
    while depth:
        depth += (GFX_C[end] == "{") - (GFX_C[end] == "}")
        end += 1
    return GFX_C[start:end]


STATUS = r'''
#include <assert.h>
#include <stddef.h>
#include <string.h>

#undef DISP_BOOT_ADDR
static disp_boot_t g_block;
#define DISP_BOOT_ADDR ((uintptr_t)&g_block)

static int g_w, g_h, g_lfb, g_native, g_gop_path, g_mode_count;
static int g_current_index = 0;
int gfx_mode_current(void) { return g_current_index; }

static char g_out[512];
static int g_out_len;
void gfx_ser_putc(char c) {
    if (g_out_len < (int)sizeof(g_out) - 1) g_out[g_out_len++] = c;
    g_out[g_out_len] = 0;
}
void gfx_ser_str(const char* s) { while (*s) gfx_ser_putc(*s++); }
static void gfx_ser_dec(uint32_t v) {
    char b[10]; int i = 0;
    if (!v) { gfx_ser_putc('0'); return; }
    while (v && i < 10) { b[i++] = (char)('0' + v % 10); v /= 10; }
    while (i) gfx_ser_putc(b[--i]);
}

''' + "\n\n".join((
    extract("static const char* disp_path_name("),
    extract("static const char* disp_src_name("),
    extract("static const char* disp_reason_name("),
    extract("void gfx_display_status("),
    extract("void gfx_display_report("),
)) + r'''

'''


class DisplayStatusTests(unittest.TestCase):

    def check(self, body):
        run_c(STATUS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_path_resolution(self):
        self.check(r'''
g_w=1920; g_h=1080; g_native=1; g_lfb=1; g_gop_path=1; g_mode_count=12;
gfx_display_status_t s; gfx_display_status(&s);
assert(s.path==GFX_PATH_GOP);
g_gop_path=0; g_lfb=1; g_w=1024; g_h=768;
gfx_display_status(&s); assert(s.path==GFX_PATH_VBE);
g_lfb=0; g_w=640; g_h=480;
gfx_display_status(&s); assert(s.path==GFX_PATH_MODE13H && s.safe_mode==0);
g_w=800; g_h=600; gfx_display_status(&s); assert(s.safe_mode==0);
''')

    def test_req_act_src_from_low_memory(self):
        self.check(r'''
g_w=1920; g_h=1080; g_native=1; g_lfb=1; g_gop_path=1; g_mode_count=12;
g_block.magic=DISP_BOOT_MAGIC; g_block.req_w=1024; g_block.req_h=768;
g_block.src=GFX_SRC_SAVED; g_block.reason=GFX_REASON_NOT_PROVIDED;
gfx_display_status_t s; gfx_display_status(&s);
assert(s.req_w==1024 && s.req_h==768);
assert(s.act_w==1920 && s.act_h==1080);
assert(s.src==GFX_SRC_SAVED && s.reason==GFX_REASON_NOT_PROVIDED);
assert(s.cand_count==12);

g_block.src=GFX_SRC_SHIFT; g_block.reason=GFX_REASON_NO_CANDIDATES_BIOS;
gfx_display_status(&s);
assert(s.src==GFX_SRC_SHIFT && s.reason==GFX_REASON_SAFE);

g_block.magic=0;
gfx_display_status(&s);
assert(s.req_w==1920 && s.req_h==1080);
assert(s.src==GFX_SRC_DEFAULT && s.reason==GFX_REASON_OK);
''')

    def test_report_line_is_stable(self):
        report = extract("void gfx_display_report(void)")
        fields = ['[disp] path=', ' req=', ' act=', ' src=', ' reason=',
                  ' cand=', ' safe=']
        positions = [report.index(field) for field in fields]
        self.assertEqual(positions, sorted(positions))
        self.assertLess(positions[0], report.index("gfx_ser_str(\"\\r\\n\")"))
        self.assertNotIn('gfx_ser_hex', report)

    def test_report_before_boot_sentinel(self):
        init = extract("void gfx_init(void)")
        self.assertGreaterEqual(init.count("gfx_display_report();"), 3)
        # 每个显示路径出口 (LFB / GOP / mode13h) 都在返回前留下 [disp] 行
        for branch in ("gfx_mode_table_init();", "gop path done", "falling back to mode13h"):
            self.assertIn(branch, init)
        self.assertNotIn("FSOS_BOOT_OK", init)

    def test_gop_branch_initializes_table(self):
        init = extract("void gfx_init(void)")
        self.assertIn("gfx_mode_table_init();", init)
        self.assertIn("if (g_mode_count == 0) gfx_mode_add_current();", init)
        self.assertIn("[gfx] mode candidates=", init)
        self.assertLess(init.index("gfx_mode_table_init();"),
                        init.index("[gfx] gop path done"))
        self.assertIn("gfx_ser_dec((uint32_t)g_mode_count)", init)

    def test_src_safe_in_report(self):
        self.check(r'''
g_w=800; g_h=600; g_lfb=1; g_gop_path=0; g_mode_count=2;
g_block.magic=DISP_BOOT_MAGIC; g_block.src=GFX_SRC_SHIFT;
g_block.req_w=640; g_block.req_h=480; g_block.reason=GFX_REASON_OK;
g_out_len=0;
gfx_display_report();
assert(strstr(g_out,"src=safe")!=NULL);
assert(strstr(g_out,"[disp] safe mode: saved preference ignored")!=NULL);
''')

    def test_src_default_no_banner(self):
        self.check(r'''
g_w=1920; g_h=1080; g_lfb=1; g_gop_path=1; g_mode_count=12;
g_block.magic=DISP_BOOT_MAGIC; g_block.src=GFX_SRC_DEFAULT;
g_block.req_w=1920; g_block.req_h=1080; g_block.reason=GFX_REASON_OK;
g_out_len=0;
gfx_display_report();
assert(strstr(g_out,"src=default")!=NULL);
assert(strstr(g_out,"safe mode:")==NULL);
''')

    def test_reason_priority(self):
        self.check(r'''
g_w=1920; g_h=1080; g_lfb=1; g_gop_path=1; g_mode_count=2; g_current_index=0;
gfx_display_status_t s;
/* safe 最高 */
g_block.magic=DISP_BOOT_MAGIC; g_block.src=GFX_SRC_SHIFT;
g_block.reason=GFX_REASON_NO_CANDIDATES_BIOS; g_block.req_w=640; g_block.req_h=480;
gfx_display_status(&s); assert(s.reason==GFX_REASON_SAFE);
/* 无候选次之 */
g_block.src=GFX_SRC_DEFAULT; g_block.reason=GFX_REASON_OK; g_mode_count=0;
gfx_display_status(&s); assert(s.reason==GFX_REASON_NO_CANDIDATES);
/* 当前模式不在候选 */
g_mode_count=2; g_current_index=-1; g_block.req_w=1920; g_block.req_h=1080;
gfx_display_status(&s); assert(s.reason==GFX_REASON_NO_CANDIDATES);
/* saved_invalid 优先于 not_provided */
g_current_index=0; g_w=640; g_h=480; g_block.req_w=1920; g_block.req_h=1080;
g_block.reason=GFX_REASON_SAVED_INVALID;
gfx_display_status(&s); assert(s.reason==GFX_REASON_SAVED_INVALID);
/* 请求不符一般为 not_provided */
g_block.reason=GFX_REASON_OK;
gfx_display_status(&s); assert(s.reason==GFX_REASON_NOT_PROVIDED);
''')

    def test_mismatch_reason_not_ok(self):
        self.check(r'''
g_w=640; g_h=480; g_lfb=1; g_gop_path=0; g_mode_count=2; g_current_index=0;
g_block.magic=DISP_BOOT_MAGIC; g_block.src=GFX_SRC_DEFAULT;
g_block.reason=GFX_REASON_OK; g_block.req_w=1920; g_block.req_h=1080;
gfx_display_status_t s; gfx_display_status(&s);
assert(s.reason!=GFX_REASON_OK);
assert(s.reason==GFX_REASON_NOT_PROVIDED || s.reason==GFX_REASON_SAVED_INVALID);
''')

    def test_safe_flag_matches_src(self):
        self.check(r'''
g_w=640; g_h=480; g_lfb=1; g_gop_path=0; g_mode_count=2; g_current_index=0;
g_block.magic=DISP_BOOT_MAGIC; g_block.reason=GFX_REASON_OK;
g_block.req_w=640; g_block.req_h=480;
g_block.src=GFX_SRC_SHIFT;
gfx_display_status_t s; gfx_display_status(&s);
assert(s.safe_mode==1 && s.reason==GFX_REASON_SAFE);
g_block.src=GFX_SRC_DEFAULT;
gfx_display_status(&s);
assert(s.safe_mode==0);
''')

    def test_src_saved(self):
        self.check(r'''
g_w=1024; g_h=768; g_lfb=1; g_gop_path=0; g_mode_count=3;
g_block.magic=DISP_BOOT_MAGIC; g_block.src=GFX_SRC_SAVED;
g_block.req_w=800; g_block.req_h=600; g_block.reason=GFX_REASON_OK;
g_out_len=0;
gfx_display_report();
assert(strstr(g_out,"src=saved")!=NULL);
assert(strstr(g_out,"safe mode:")==NULL);
''')


if __name__ == "__main__":
    unittest.main()