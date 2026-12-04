"""T4: gfx_scroll_idx/gfx_scroll_rgb 后台缓冲像素平移原语单元测试.

验证 desktop_perf_fix T4 的平移正确性:
  - dy>0 内容下移 (顶部空出), dy<0 内容上移 (底部空出)
  - 重叠安全 (memmove + 方向正确)
  - 边界钳制 / 非法参数空操作 / g_scale!=1 退化
  - idx 走调色板, rgb 走直接颜色
"""
import pathlib
import re
import shutil
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]


def extract_function(source: str, name: str) -> str:
    """从 C 源码中按花括号深度匹配提取完整函数定义."""
    m = re.search(r"\b" + re.escape(name) + r"\s*\(", source)
    if not m:
        raise AssertionError(f"function {name} not found in gfx.c")
    start = source.rfind("\n", 0, m.start()) + 1
    depth = 0
    i = source.index("{", m.start())
    depth = 1
    i += 1
    while depth and i < len(source):
        c = source[i]
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
        i += 1
    return source[start:i]


def build_scroll_sources() -> str:
    """提取 gfx.c 中平移相关的函数文本."""
    source = (ROOT / "kernel/drivers/gfx.c").read_text(encoding="utf-8")
    return "\n".join(extract_function(source, n) for n in (
        "pack_rgb", "scroll_fill_row", "scroll_copy_row", "gfx_scroll_core",
        "gfx_scroll_idx", "gfx_scroll_rgb",
    ))


SCROLL_FUNCS = build_scroll_sources()

GFX_ENV = r'''
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include "gfx.h"

static uint8_t  g_back_mem[64*64*4];
static uint8_t* g_back = g_back_mem;
static int      g_buf_w = 64, g_buf_h = 64, g_buf_pitch = 64*4;
static int      g_bpp_bytes = 4;
static int      g_scale = 1;
static uint8_t  g_rshift = 16, g_gshift = 8, g_bshift = 0, g_rsize = 8;

const uint32_t gfx_palette[GFX_COLORS] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
};

static void put_px(int x, int y, uint32_t v) {
    *(uint32_t*)(g_back + (size_t)y * g_buf_pitch + (size_t)x * 4) = v;
}
static uint32_t get_px(int x, int y) {
    return *(uint32_t*)(g_back + (size_t)y * g_buf_pitch + (size_t)x * 4);
}
static void fill_rect(int x, int y, int w, int h, uint32_t v) {
    for (int yy = 0; yy < h; yy++)
        for (int xx = 0; xx < w; xx++)
            put_px(x + xx, y + yy, v);
}
''' + SCROLL_FUNCS


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestGfxScroll(unittest.TestCase):

    def test_dy_zero_is_noop(self):
        run_c(GFX_ENV + r'''
int main(void){
    fill_rect(0,0,64,64,0x112233);
    gfx_scroll_rgb(0,0,64,64,0,0,0,0);
    for(int y=0;y<64;y++)for(int x=0;x<64;x++) assert(get_px(x,y)==0x112233);
    return 0;
}
''', [])

    def test_w_zero_is_noop(self):
        run_c(GFX_ENV + r'''
int main(void){
    fill_rect(0,0,64,64,0x445566);
    gfx_scroll_rgb(0,0,0,64,5,0,0,0);
    for(int y=0;y<64;y++)for(int x=0;x<64;x++) assert(get_px(x,y)==0x445566);
    return 0;
}
''', [])

    def test_h_zero_is_noop(self):
        run_c(GFX_ENV + r'''
int main(void){
    fill_rect(0,0,64,64,0x778899);
    gfx_scroll_rgb(0,0,64,0,5,0,0,0);
    for(int y=0;y<64;y++)for(int x=0;x<64;x++) assert(get_px(x,y)==0x778899);
    return 0;
}
''', [])

    def test_dy_ge_h_fills_all(self):
        run_c(GFX_ENV + r'''
int main(void){
    fill_rect(0,0,64,64,0xAAAAAA);
    gfx_scroll_rgb(0,0,64,10,10,0x11,0x22,0x33);
    for(int y=0;y<10;y++)for(int x=0;x<64;x++) assert(get_px(x,y)==0x112233);
    return 0;
}
''', [])

    def test_dy_neg_le_neg_h_fills_all(self):
        run_c(GFX_ENV + r'''
int main(void){
    fill_rect(0,0,64,64,0xBBBBBB);
    gfx_scroll_rgb(0,0,64,10,-10,0x44,0x55,0x66);
    for(int y=0;y<10;y++)for(int x=0;x<64;x++) assert(get_px(x,y)==0x445566);
    return 0;
}
''', [])

    def test_scroll_down_basic(self):
        run_c(GFX_ENV + r'''
int main(void){
    memset(g_back_mem,0,sizeof(g_back_mem));
    for(int y=0;y<10;y++)for(int x=0;x<64;x++) put_px(x,y,0x100000+y);
    gfx_scroll_rgb(0,0,64,10,3,0,0,0);
    for(int y=0;y<3;y++)for(int x=0;x<64;x++) assert(get_px(x,y)==0);
    for(int y=3;y<10;y++)for(int x=0;x<64;x++) assert(get_px(x,y)==0x100000+(y-3));
    return 0;
}
''', [])

    def test_scroll_up_basic(self):
        run_c(GFX_ENV + r'''
int main(void){
    memset(g_back_mem,0,sizeof(g_back_mem));
    for(int y=0;y<10;y++)for(int x=0;x<64;x++) put_px(x,y,0x200000+y);
    gfx_scroll_rgb(0,0,64,10,-3,0,0,0);
    for(int y=0;y<7;y++)for(int x=0;x<64;x++) assert(get_px(x,y)==0x200000+(y+3));
    for(int y=7;y<10;y++)for(int x=0;x<64;x++) assert(get_px(x,y)==0);
    return 0;
}
''', [])

    def test_overlap_safe_down(self):
        run_c(GFX_ENV + r'''
int main(void){
    memset(g_back_mem,0,sizeof(g_back_mem));
    for(int y=0;y<8;y++) put_px(0,y,0x300000+y);
    gfx_scroll_rgb(0,0,1,8,2,0,0,0);
    assert(get_px(0,0)==0);
    assert(get_px(0,1)==0);
    assert(get_px(0,2)==0x300000);
    assert(get_px(0,3)==0x300001);
    assert(get_px(0,4)==0x300002);
    assert(get_px(0,5)==0x300003);
    assert(get_px(0,6)==0x300004);
    assert(get_px(0,7)==0x300005);
    return 0;
}
''', [])

    def test_overlap_safe_up(self):
        run_c(GFX_ENV + r'''
int main(void){
    memset(g_back_mem,0,sizeof(g_back_mem));
    for(int y=0;y<8;y++) put_px(0,y,0x400000+y);
    gfx_scroll_rgb(0,0,1,8,-2,0,0,0);
    assert(get_px(0,0)==0x400002);
    assert(get_px(0,1)==0x400003);
    assert(get_px(0,2)==0x400004);
    assert(get_px(0,3)==0x400005);
    assert(get_px(0,4)==0x400006);
    assert(get_px(0,5)==0x400007);
    assert(get_px(0,6)==0);
    assert(get_px(0,7)==0);
    return 0;
}
''', [])

    def test_clamp_to_buffer(self):
        run_c(GFX_ENV + r'''
int main(void){
    fill_rect(0,0,64,64,0xCCCCCC);
    gfx_scroll_rgb(-10,-10,100,100,5,0x12,0x34,0x56);
    return 0;
}
''', [])

    def test_idx_uses_palette(self):
        run_c(GFX_ENV + r'''
int main(void){
    fill_rect(0,0,64,64,0xDDDDDD);
    gfx_scroll_idx(0,0,64,8,8,1);
    uint32_t c = gfx_palette[1];
    uint8_t r = (uint8_t)(((c >> 16) & 0x3F) * 255 / 63);
    uint8_t g = (uint8_t)(((c >> 8) & 0x3F) * 255 / 63);
    uint8_t b = (uint8_t)((c & 0x3F) * 255 / 63);
    uint32_t expect = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
    for(int y=0;y<8;y++)for(int x=0;x<64;x++) assert(get_px(x,y)==expect);
    return 0;
}
''', [])

    def test_rgb_uses_direct_color(self):
        run_c(GFX_ENV + r'''
int main(void){
    fill_rect(0,0,64,64,0xEEEEEE);
    gfx_scroll_rgb(0,0,64,8,8,0x12,0x34,0x56);
    for(int y=0;y<8;y++)for(int x=0;x<64;x++) assert(get_px(x,y)==0x123456);
    return 0;
}
''', [])

    def test_scale_ne_1_is_noop(self):
        run_c(GFX_ENV + r'''
int main(void){
    g_scale = 2;
    fill_rect(0,0,64,64,0xF1F2F3);
    gfx_scroll_rgb(0,0,64,64,5,0,0,0);
    for(int y=0;y<64;y++)for(int x=0;x<64;x++) assert(get_px(x,y)==0xF1F2F3);
    return 0;
}
''', [])

    def test_partial_region_scroll(self):
        run_c(GFX_ENV + r'''
int main(void){
    fill_rect(0,0,64,64,0);
    for(int y=10;y<30;y++)for(int x=20;x<50;x++) put_px(x,y,0x00FF00);
    gfx_scroll_rgb(20,10,30,20,5,0,0,0);
    for(int y=10;y<15;y++)for(int x=20;x<50;x++) assert(get_px(x,y)==0);
    for(int y=15;y<30;y++)for(int x=20;x<50;x++) assert(get_px(x,y)==0x00FF00);
    for(int y=0;y<10;y++)for(int x=0;x<20;x++) assert(get_px(x,y)==0);
    return 0;
}
''', [])

    def test_16bpp_path(self):
        run_c(GFX_ENV + r'''
int main(void){
    g_bpp_bytes = 2;
    g_buf_pitch = 64 * 2;
    g_rsize = 5; g_rshift = 11; g_gshift = 5; g_bshift = 0;
    memset(g_back_mem,0,sizeof(g_back_mem));
    uint16_t* p = (uint16_t*)g_back_mem;
    for(int y=0;y<8;y++) p[y*64] = (uint16_t)(0x8000 | (y & 0x1F));
    gfx_scroll_rgb(0,0,1,8,2,0,0,0);
    assert(p[0*64]==0);
    assert(p[1*64]==0);
    assert(p[2*64]==0x8000);
    assert(p[3*64]==0x8001);
    return 0;
}
''', [])

    def test_8bpp_path(self):
        run_c(GFX_ENV + r'''
int main(void){
    g_bpp_bytes = 1;
    g_buf_pitch = 64;
    g_rsize = 6; g_rshift = 0; g_gshift = 0; g_bshift = 0;
    memset(g_back_mem,0,sizeof(g_back_mem));
    for(int y=0;y<8;y++) g_back_mem[y*64] = (uint8_t)(100+y);
    gfx_scroll_rgb(0,0,1,8,2,0,0,0);
    assert(g_back_mem[0*64]==0);
    assert(g_back_mem[1*64]==0);
    assert(g_back_mem[2*64]==100);
    assert(g_back_mem[3*64]==101);
    return 0;
}
''', [])


if __name__ == "__main__":
    unittest.main()