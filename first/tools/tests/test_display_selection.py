#!/usr/bin/env python3
"""test_display_selection.py - 保存前候选存在性校验 (P0.6)

抽取 gfx.c::gfx_mode_find 与 settings.c::display_save 真实函数体执行,
验证候选外模式不会写入 sysconf。
"""
import pathlib
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]
GFX_C = (ROOT / "kernel/drivers/gfx.c").read_text(encoding="utf-8")
SETTINGS_C = (ROOT / "user/settings.c").read_text(encoding="utf-8")


def extract(source, signature):
    start = source.index(signature)
    opening = source.index("{", start)
    depth, end = 1, opening + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


SELECTION = r'''
#include <assert.h>
#include <string.h>

static gfx_mode_t g_mode_table[GFX_MODE_MAX];
static int g_mode_count;
static int g_disp_sel;
static const char* g_disp_msg;
static int save_calls, last_w, last_h, last_bpp, save_rc;
static int current_index;
static gfx_mode_t fake_get;
static int force_fake;
static int g_w, g_h, g_bpp;

#define DISP_ENTRY_MAX 34
enum { DISP_CURRENT = 1, DISP_RECOMMENDED = 2, DISP_UNAVAILABLE = 4 };
typedef struct {
    gfx_mode_t mode;
    uint8_t state;
    gfx_reason_t reason;
} display_entry_t;
static display_entry_t g_disp_entries[DISP_ENTRY_MAX];
static int g_disp_entry_count;
static uint16_t g_saved_w, g_saved_h;
static uint8_t g_saved_bpp;
static int g_disp_pending;
static uint16_t g_disp_saved_w, g_disp_saved_h;
static uint8_t g_disp_saved_bpp;
static char g_disp_msg_buf[64];
static void settings_fmt_mode(uint16_t w, uint16_t h, uint8_t bpp, char* buf) {
    (void)w; (void)h; (void)bpp; buf[0] = 'M'; buf[1] = 0;
}

int gfx_width(void) { return g_w; }
int gfx_height(void) { return g_h; }
int gfx_is_lfb(void) { return 1; }
int gfx_mode_count(void) { return g_mode_count; }
uint16_t sysconf_disp_w(void) { return g_saved_w; }
uint16_t sysconf_disp_h(void) { return g_saved_h; }
uint8_t sysconf_disp_bpp(void) { return g_saved_bpp; }

#undef GFX_MODE_TABLE_ADDR
#undef GFX_MODE_COUNT_ADDR
static gfx_mode_t g_src_table[GFX_MODE_MAX];
static uint16_t g_src_count;
#define GFX_MODE_TABLE_ADDR ((uintptr_t)g_src_table)
#define GFX_MODE_COUNT_ADDR ((uintptr_t)&g_src_count)

int gfx_mode_get(int idx, gfx_mode_t* out) {
    if (force_fake) { *out = fake_get; return 0; }
    if (idx < 0 || idx >= g_mode_count || !out) return -1;
    *out = g_mode_table[idx];
    return 0;
}
int gfx_mode_current(void) { return current_index; }
static void display_visible(void) {}
int sysconf_save_disp(uint16_t w, uint16_t h, uint8_t bpp) {
    save_calls++; last_w = w; last_h = h; last_bpp = bpp;
    return save_rc;
}
static int runtime_rc, runtime_calls;
int gfx_mode_runtime_switchable(void) { return 1; }
int gfx_set_mode_runtime(uint16_t w, uint16_t h) {
    (void)w; (void)h; runtime_calls++; return runtime_rc;
}
void wm_relayout(void) {}
void compositor_invalidate_all(void) {}

''' + extract(GFX_C, "static void gfx_mode_sort(") + "\n\n" \
    + extract(GFX_C, "static void gfx_mode_table_init(") + "\n\n" \
    + extract(GFX_C, "int gfx_mode_add_current(") + "\n\n" \
    + extract(GFX_C, "int gfx_mode_find(") + "\n\n" \
    + extract(GFX_C, "int gfx_mode_pick_smallest(") + "\n\n" \
    + extract(GFX_C, "int gfx_mode_recommend(") + "\n\n" \
    + extract(GFX_C, "int gfx_mode_target_missing(") + "\n\n" \
    + extract(SETTINGS_C, "static void display_set_pending_msg(") + "\n\n" \
    + extract(SETTINGS_C, "static int display_entry_has(") + "\n\n" \
    + extract(SETTINGS_C, "static void display_entries_build(") + "\n\n" \
    + extract(SETTINGS_C, "static void display_save(") + "\n\n" \
    + extract(SETTINGS_C, "static void display_safe(") + "\n\n" \
    + extract(SETTINGS_C, "static void display_undo(") + "\n"


def recommend_ref(modes):
    """G-D 参考实现: 与 gfx_mode_recommend 同规则, 用于交叉比对。"""
    if not modes:
        return -1
    for index, (w, h) in enumerate(modes):
        if (w, h) == (1920, 1080):
            return index
    largest, largest_area, largest_169 = -1, -1, False
    for index, (w, h) in enumerate(modes):
        if w > 1920 or h > 1080:
            continue
        area = w * h
        is_169 = abs(w * 9 - h * 16) <= 8
        if area > largest_area:
            largest, largest_area, largest_169 = index, area, is_169
        elif area == largest_area and is_169 and not largest_169:
            largest, largest_169 = index, True
    if largest >= 0:
        return largest
    return min(range(len(modes)),
               key=lambda i: (modes[i][0] * modes[i][1], modes[i][0], modes[i][1]))


class DisplaySelectionTests(unittest.TestCase):

    def check(self, body):
        run_c(SELECTION + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_find_returns_exact_index(self):
        self.check(r'''
g_mode_table[0]=(gfx_mode_t){0,640,480,32,0};
g_mode_table[1]=(gfx_mode_t){1,1024,768,32,0};
g_mode_table[2]=(gfx_mode_t){2,1920,1080,32,0};
g_mode_count=3;
assert(gfx_mode_find(640,480)==0);
assert(gfx_mode_find(1024,768)==1);
assert(gfx_mode_find(1920,1080)==2);
''')

    def test_find_rejects_non_candidate(self):
        self.check(r'''
g_mode_table[0]=(gfx_mode_t){0,1024,768,32,0};
g_mode_table[1]=(gfx_mode_t){1,1920,1080,32,0};
g_mode_count=2;
assert(gfx_mode_find(1024,800)==-1);
assert(gfx_mode_find(1280,768)==-1);
assert(gfx_mode_find(640,480)==-1);
g_mode_count=0; assert(gfx_mode_find(1024,768)==-1);
''')

    def test_save_non_candidate_keeps_preference(self):
        self.check(r'''
g_mode_table[0]=(gfx_mode_t){0,1024,768,32,0};
g_mode_count=1; g_disp_sel=0; current_index=-1;
/* 候选列表已被替换: get 仍返回旧组合, 但 find 在现表中找不到 */
fake_get=(gfx_mode_t){0,1024,800,32,0}; force_fake=1;
display_save();
assert(save_calls==0);
assert(strcmp(g_disp_msg,"该模式不在当前可用列表")==0);
/* 校验只读: 未写入 sysconf, 原偏好保持不变 */
assert(last_w==0 && last_h==0);
''')

    def test_save_io_failure_rolls_back(self):
        self.check(r'''
g_mode_table[0]=(gfx_mode_t){0,1024,768,32,0};
g_mode_count=1; g_disp_sel=0; current_index=0; save_rc=-1;
g_w=1024; g_h=768; g_bpp=32;
display_save();
assert(save_calls==1 && last_w==1024 && last_h==768 && last_bpp==32);
assert(strcmp(g_disp_msg,"保存失败，请重试")==0);

save_rc=0; current_index=0;
display_save();
assert(save_calls==2);
assert(strcmp(g_disp_msg,"已是当前分辨率")==0);

runtime_rc=-1;            /* 运行时切换不可用 -> 保存后重启生效 */
g_w=800; g_h=600;
display_save();
assert(strstr(g_disp_msg,"重启后生效")!=NULL);
assert(g_disp_pending==1);
''')

    def test_save_rejects_missing_index(self):
        self.check(r'''
g_mode_table[0]=(gfx_mode_t){0,640,480,32,0};
g_mode_count=1; g_disp_sel=3;
display_save();
assert(save_calls==0);
assert(g_disp_msg==0);
''')

    def test_zero_candidates_adds_current(self):
        self.check(r'''
g_mode_count=0; g_w=2560; g_h=1600; g_bpp=32; current_index=0;
int idx=gfx_mode_add_current();
assert(g_mode_count==1);
assert(g_mode_table[0].width==2560 && g_mode_table[0].height==1600);
assert(g_mode_table[0].bpp==32);
assert(idx==0);
gfx_mode_add_current();
assert(g_mode_count==1);
''')

    def test_candidates_ascending_and_unique(self):
        self.check(r'''
g_src_table[0]=(gfx_mode_t){0,1920,1080,32,0};
g_src_table[1]=(gfx_mode_t){1,800,600,32,0};
g_src_table[2]=(gfx_mode_t){2,1024,768,32,0};
g_src_table[3]=(gfx_mode_t){3,1024,768,32,0};
g_src_table[4]=(gfx_mode_t){4,320,200,32,0};
g_src_count=5;
g_mode_count=0;
gfx_mode_table_init();
assert(g_mode_count==3);
assert(g_mode_table[0].width==800 && g_mode_table[0].height==600);
assert(g_mode_table[1].width==1024 && g_mode_table[1].height==768);
assert(g_mode_table[2].width==1920 && g_mode_table[2].height==1080);
for(int i=1;i<g_mode_count;i++) {
    assert(g_mode_table[i-1].width<=g_mode_table[i].width);
}
''')

    def test_bios_candidate_count_not_reduced(self):
        self.check(r'''
g_src_table[0]=(gfx_mode_t){0,1920,1080,32,0};
g_src_table[1]=(gfx_mode_t){1,1280,720,32,0};
g_src_table[2]=(gfx_mode_t){2,1024,768,32,0};
g_src_table[3]=(gfx_mode_t){3,800,600,32,0};
g_src_count=4;
g_mode_count=0;
gfx_mode_table_init();
assert(g_mode_count==4);
for(int i=0;i<g_mode_count;i++) {
    gfx_mode_t m=g_mode_table[i];
    assert((m.width==800&&m.height==600)||(m.width==1024&&m.height==768)||
           (m.width==1280&&m.height==720)||(m.width==1920&&m.height==1080));
}
assert(gfx_mode_find(1920,1080)>=0);
assert(gfx_mode_find(1280,720)>=0);
''')

    def test_recommend_prefers_1920x1080(self):
        self.check(r'''
g_mode_table[0]=(gfx_mode_t){0,640,480,32,0};
g_mode_table[1]=(gfx_mode_t){1,1024,768,32,0};
g_mode_table[2]=(gfx_mode_t){2,1920,1080,32,0};
g_mode_count=3;
assert(gfx_mode_recommend()==2);
assert(gfx_mode_pick_smallest()==0);
''')

    def test_recommend_1280x720_when_only_option(self):
        self.check(r'''
g_mode_table[0]=(gfx_mode_t){0,1280,720,32,0};
g_mode_count=1;
assert(gfx_mode_recommend()==0);
assert(gfx_mode_pick_smallest()==0);
''')

    def test_recommend_area_then_16_9(self):
        self.check(r'''
g_mode_table[0]=(gfx_mode_t){0,768,768,32,0};   /* 589824, 1:1 */
g_mode_table[1]=(gfx_mode_t){1,1024,576,32,0};  /* 589824, 16:9 */
g_mode_count=2;
assert(gfx_mode_recommend()==1);
''')

    def test_recommend_never_above_target(self):
        self.check(r'''
g_mode_table[0]=(gfx_mode_t){0,2560,1440,32,0};
g_mode_table[1]=(gfx_mode_t){1,1920,1200,32,0};
g_mode_table[2]=(gfx_mode_t){2,1280,720,32,0};
g_mode_count=3;
assert(gfx_mode_recommend()==2);
assert(gfx_mode_recommend()!=0);
''')

    def test_pick_smallest_deterministic_on_equal_area(self):
        self.check(r'''
g_mode_table[0]=(gfx_mode_t){0,1200,400,32,0};  /* 480000 */
g_mode_table[1]=(gfx_mode_t){1,800,600,32,0};   /* 480000 */
g_mode_count=2;
assert(gfx_mode_pick_smallest()==1);
''')

    def test_pick_smallest_empty_returns_minus_one(self):
        self.check(r'''
g_mode_count=0;
assert(gfx_mode_pick_smallest()==-1);
assert(gfx_mode_recommend()==-1);
''')

    def test_recommend_matches_reference(self):
        cases = [
            [(640, 480), (800, 600), (1024, 768), (1920, 1080)],
            [(1280, 720)],
            [(768, 768), (1024, 576)],
            [(2560, 1440), (1280, 720)],
            [(2560, 1440)],
            [(1600, 900), (1920, 1080)],
            [],
        ]
        lines = []
        for case in cases:
            lines.append(f"g_mode_count={len(case)};")
            for index, (w, h) in enumerate(case):
                lines.append(f"g_mode_table[{index}]=(gfx_mode_t){{0,{w},{h},32,0}};")
            lines.append(f"assert(gfx_mode_recommend()=={recommend_ref(case)});")
            smallest = (min(range(len(case)),
                            key=lambda i: (case[i][0] * case[i][1], case[i][0], case[i][1]))
                        if case else -1)
            lines.append(f"assert(gfx_mode_pick_smallest()=={smallest});")
        self.check("\n".join(lines))

    def test_safe_picks_smallest_candidate(self):
        self.check(r'''
g_mode_table[0]=(gfx_mode_t){0,1920,1080,32,0};
g_mode_table[1]=(gfx_mode_t){1,800,600,32,0};
g_mode_table[2]=(gfx_mode_t){2,1024,768,32,0};
g_mode_count=3; g_disp_sel=0; save_rc=0;
display_safe();
assert(g_disp_sel==1);
assert(save_calls==1 && last_w==800 && last_h==600);
''')

    def test_safe_empty_does_not_save(self):
        self.check(r'''
g_mode_count=0; g_disp_sel=0;
display_safe();
assert(save_calls==0);
assert(strcmp(g_disp_msg,"未获得可切换模式，显示保持不变")==0);
''')

    def test_safe_result_always_in_candidate_set(self):
        self.check(r'''
struct { int n; gfx_mode_t modes[3]; } cases[] = {
    {3,{{0,1920,1080,32,0},{1,640,480,32,0},{2,1280,720,32,0}}},
    {2,{{0,2560,1440,32,0},{1,1024,768,32,0}}},
    {1,{{0,800,600,32,0}}},
};
for(unsigned c=0;c<sizeof(cases)/sizeof(cases[0]);c++) {
    g_mode_count=cases[c].n;
    for(int i=0;i<g_mode_count;i++)g_mode_table[i]=cases[c].modes[i];
    g_disp_sel=0; save_calls=0;
    display_safe();
    assert(g_disp_sel>=0 && g_disp_sel<g_mode_count);
    assert(save_calls==1);
    gfx_mode_t chosen; gfx_mode_get(g_disp_sel,&chosen);
    int area=chosen.width*chosen.height;
    for(int i=0;i<g_mode_count;i++)assert(area<=cases[c].modes[i].width*cases[c].modes[i].height);
}
''')

    def test_entries_candidate_order(self):
        self.check(r'''
g_mode_table[0]=(gfx_mode_t){0,640,480,32,0};
g_mode_table[1]=(gfx_mode_t){1,800,600,32,0};
g_mode_table[2]=(gfx_mode_t){2,1024,768,32,0};
g_mode_count=3; current_index=0; g_w=640; g_h=480; g_saved_w=0; g_saved_h=0;
display_entries_build();
assert(g_disp_entry_count==4);
assert(g_disp_entries[0].mode.width==640 && g_disp_entries[0].state&DISP_CURRENT);
assert(g_disp_entries[1].mode.width==800 && g_disp_entries[2].mode.width==1024);
assert(g_disp_entries[3].mode.width==1920 && g_disp_entries[3].mode.height==1080);
assert(g_disp_entries[3].state&DISP_UNAVAILABLE);
assert(g_disp_entries[3].reason==GFX_REASON_NOT_PROVIDED);
''')

    def test_current_and_recommended_can_coexist(self):
        self.check(r'''
g_mode_table[0]=(gfx_mode_t){0,1920,1080,32,0};
g_mode_count=1; current_index=0; g_w=1920; g_h=1080; g_saved_w=0; g_saved_h=0;
display_entries_build();
assert(g_disp_entry_count==1);
assert((g_disp_entries[0].state&DISP_CURRENT)!=0);
assert((g_disp_entries[0].state&DISP_RECOMMENDED)!=0);
assert(!(g_disp_entries[0].state&DISP_UNAVAILABLE));
''')

    def test_saved_invalid_entry_appended(self):
        self.check(r'''
g_mode_table[0]=(gfx_mode_t){0,1024,768,32,0};
g_mode_count=1; current_index=0; g_w=1024; g_h=768;
g_saved_w=1280; g_saved_h=1024;
display_entries_build();
assert(g_disp_entry_count==3);
assert(g_disp_entries[1].mode.width==1280 && g_disp_entries[1].mode.height==1024);
assert(g_disp_entries[1].state&DISP_UNAVAILABLE);
assert(g_disp_entries[1].reason==GFX_REASON_SAVED_INVALID);
assert(g_disp_entries[2].reason==GFX_REASON_NOT_PROVIDED);
''')

    def test_not_provided_single_entry(self):
        self.check(r'''
g_mode_table[0]=(gfx_mode_t){0,640,480,32,0};
g_mode_table[1]=(gfx_mode_t){1,1920,1080,32,0};
g_mode_count=2; current_index=1; g_w=1920; g_h=1080; g_saved_w=0; g_saved_h=0;
display_entries_build();
assert(g_disp_entry_count==2);
int n=0; for(int i=0;i<g_disp_entry_count;i++)
    if(g_disp_entries[i].mode.width==1920 && g_disp_entries[i].mode.height==1080)n++;
assert(n==1);
''')

    def test_empty_candidates_reason_no_candidates(self):
        self.check(r'''
g_mode_count=0; current_index=-1; g_w=640; g_h=480; g_saved_w=0; g_saved_h=0;
display_entries_build();
assert(g_disp_entry_count==2);
assert(g_disp_entries[0].mode.width==640 && g_disp_entries[0].mode.height==480);
assert(g_disp_entries[0].state&DISP_UNAVAILABLE);
assert(g_disp_entries[0].reason==GFX_REASON_NO_CANDIDATES);
assert(g_disp_entries[1].reason==GFX_REASON_NOT_PROVIDED);
''')

    def test_render_keeps_footer_rows(self):
        settings = (ROOT / "user/settings.c").read_text(encoding="utf-8")
        self.assertIn("int yy=y+h-3*row,half=cw/2;", settings)
        self.assertIn('"应用"', settings)
        self.assertIn('"恢复安全"', settings)
        self.assertIn("int rows=display_rows();", settings)

    def test_save_different_enters_pending(self):
        self.check(r'''
g_mode_table[0]=(gfx_mode_t){0,640,480,32,0};
g_mode_table[1]=(gfx_mode_t){1,1024,768,32,0};
g_mode_count=2; g_disp_sel=1; g_w=640; g_h=480;
g_saved_w=640; g_saved_h=480; save_rc=0; g_disp_pending=0;
runtime_rc=0; runtime_calls=0;
display_save();
assert(save_calls==1 && last_w==1024 && last_h==768);
assert(runtime_calls==1);                 /* 运行时立即切换 */
assert(g_disp_pending==0);
assert(strcmp(g_disp_msg,"已切换分辨率")==0);
''')

    def test_save_different_runtime_fail_enters_pending(self):
        self.check(r'''
g_mode_table[0]=(gfx_mode_t){0,640,480,32,0};
g_mode_table[1]=(gfx_mode_t){1,1024,768,32,0};
g_mode_count=2; g_disp_sel=1; g_w=640; g_h=480;
g_saved_w=640; g_saved_h=480; save_rc=0; g_disp_pending=0;
runtime_rc=-1; runtime_calls=0;
display_save();
assert(runtime_calls==1);
assert(g_disp_pending==1);                /* 切换失败 -> 重启生效 */
assert(strstr(g_disp_msg,"重启后生效")!=NULL);
''')

    def test_save_same_no_pending(self):
        self.check(r'''
g_mode_table[0]=(gfx_mode_t){0,640,480,32,0};
g_mode_count=1; g_disp_sel=0; g_w=640; g_h=480;
g_saved_w=640; g_saved_h=480; save_rc=0; g_disp_pending=1;
runtime_calls=0;
display_save();
assert(g_disp_pending==0);
assert(runtime_calls==0);                 /* 同分辨率不触发切换 */
assert(strcmp(g_disp_msg,"已是当前分辨率")==0);
''')

    def test_undo_restores_snapshot(self):
        self.check(r'''
g_disp_saved_w=640; g_disp_saved_h=480; g_disp_saved_bpp=32;
g_disp_pending=1; save_rc=0; save_calls=0;
display_undo();
assert(save_calls==1 && last_w==640 && last_h==480 && last_bpp==32);
assert(g_disp_pending==0);
assert(strcmp(g_disp_msg,"已撤销，未更改分辨率")==0);
''')

    def test_undo_failure_keeps_value(self):
        self.check(r'''
g_disp_saved_w=800; g_disp_saved_h=600; g_disp_saved_bpp=32;
g_disp_pending=1; save_rc=-1; save_calls=0;
display_undo();
assert(save_calls==1);
assert(g_disp_pending==1);
assert(strcmp(g_disp_msg,"撤销失败，请重试")==0);
''')


    def test_ui_reason_matches_serial(self):
        gfx = (ROOT / "kernel/drivers/gfx.c").read_text(encoding="utf-8")
        for name in ("not_provided", "no_candidates", "saved_invalid", "safe"):
            self.assertIn('"%s"' % name, gfx)
        self.assertIn("固件未提供", SETTINGS_C)
        self.assertIn("未发布候选", SETTINGS_C)
        self.assertIn("已保存值不可用", SETTINGS_C)
        self.assertIn("gfx_display_status(&ds)", SETTINGS_C)


if __name__ == "__main__":
    unittest.main()