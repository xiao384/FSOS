import unittest
from test_gui_framework import run_c


SYSLOG_STUB = r'''
#include <stdarg.h>
void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }
void syslog_init(void) {}
int  syslog_count(void) { return 0; }
int  syslog_read(int idx, int* lv, char* buf, int n) { (void)idx;(void)lv;(void)buf;(void)n; return 0; }
void syslog_flush(void) {}
void kpanic(const char* msg) { (void)msg; }
'''

GFX_SPY = r'''
static uint8_t g_screen[256][256][3];
static int g_screen_w = 256, g_screen_h = 256;
static int g_fill_count = 0;
void gfx_pixel_rgb(int x, int y, uint8_t r, uint8_t g, uint8_t b) {
    if (x < 0 || x >= g_screen_w || y < 0 || y >= g_screen_h) return;
    g_screen[y][x][0] = r; g_screen[y][x][1] = g; g_screen[y][x][2] = b;
}
void gfx_fill_rgb(int x0, int y0, int x1, int y1, uint8_t r, uint8_t g, uint8_t b) {
    g_fill_count++;
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++)
            gfx_pixel_rgb(x, y, r, g, b);
}
'''


class TestX11PutImage(unittest.TestCase):
    def test_putimage_pixels_to_gfx(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
''' + SYSLOG_STUB + GFX_SPY + r'''
#include "x11_resource.c"
#include "x11_server.c"
int main(void){
    x11_server_reset();
    memset(g_screen, 0, sizeof(g_screen));
    // PutImage 4x4 at (10, 20), red pixels
    int w = 4, h = 4;
    int data_bytes = w * h * 4;
    int req_len = 7 + data_bytes / 4;
    uint8_t req[256] = {0};
    req[0] = 72; req[2] = (uint8_t)(req_len & 0xFF);
    req[4] = 2; req[16] = 24;
    req[18] = (uint8_t)w; req[20] = (uint8_t)h;
    req[22] = 10; req[24] = 20;
    for (int i = 0; i < w * h; i++) {
        req[28 + i*4 + 0] = 0x00; // B
        req[28 + i*4 + 1] = 0x00; // G
        req[28 + i*4 + 2] = 0xFF; // R
        req[28 + i*4 + 3] = 0xFF;
    }
    x11_server_on_data(0, req, req_len * 4);
    // Verify pixels written to gfx screen
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int sx = 10 + x, sy = 20 + y;
            assert(g_screen[sy][sx][0] == 0xFF); // R
            assert(g_screen[sy][sx][1] == 0x00); // G
            assert(g_screen[sy][sx][2] == 0x00); // B
        }
    }
    fprintf(stderr, "x11_putimage: pixels to gfx OK\n");
    return 0;
}
''', [], stub_gfx=True)

    def test_copyarea_marks_dirty(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
''' + SYSLOG_STUB + GFX_SPY + r'''
#include "x11_resource.c"
#include "x11_server.c"
int main(void){
    x11_server_reset();
    // CopyArea: opcode=62, length=7
    // src_drawable(4) + dst_drawable(4) + gc(4) + src_x(2) + src_y(2) + dst_x(2) + dst_y(2) + w(2) + h(2)
    uint8_t req[28] = {0};
    req[0] = 62; req[2] = 7;
    req[20] = 50; req[22] = 60; // dst_x=50, dst_y=60
    req[24] = 100; req[26] = 80; // w=100, h=80
    x11_server_on_data(0, req, 28);
    int x0, y0, x1, y1;
    assert(x11_server_get_dirty_rect(&x0, &y0, &x1, &y1));
    assert(x0 == 50 && y0 == 60);
    assert(x1 == 149 && y1 == 139);
    fprintf(stderr, "x11_putimage: copyarea dirty OK\n");
    return 0;
}
''', [], stub_gfx=True)

    def test_poly_fill_rect(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
''' + SYSLOG_STUB + GFX_SPY + r'''
#include "x11_resource.c"
#include "x11_server.c"
int main(void){
    x11_server_reset();
    memset(g_screen, 0, sizeof(g_screen));
    // CreateGC with foreground=0x0000FF (blue in RGB)
    uint8_t gc_req[16] = {0};
    gc_req[0] = 55; gc_req[2] = 4;
    gc_req[4] = 0x01; gc_req[7] = 0x40; // gc_id
    gc_req[8] = 0x02; gc_req[11] = 0x40; // drawable
    // value_mask bit 0 = foreground
    gc_req[12] = 0x01; // mask=1 (foreground)
    gc_req[16] = 0xFF; gc_req[17] = 0x00; gc_req[18] = 0x00; gc_req[19] = 0x00; // fg=0x000000FF
    x11_server_on_data(0, gc_req, 20);
    x11_server_gc_set_colors(0x40000001, 0x0000FF, 0);
    // PolyFillRectangle: opcode=70
    // drawable(4) + gc(4) + rect(x(2)+y(2)+w(2)+h(2))
    uint8_t req[32] = {0};
    req[0] = 70; req[2] = 5; // length=5 (20 bytes)
    req[8] = 0x01; req[11] = 0x40; // gc_id
    req[12] = 10; req[14] = 10; // x=10, y=10
    req[16] = 20; req[18] = 20; // w=20, h=20
    g_fill_count = 0;
    x11_server_on_data(0, req, 20);
    assert(g_fill_count > 0);
    // Check some pixels filled
    assert(g_screen[15][15][2] == 0xFF); // B
    fprintf(stderr, "x11_putimage: poly_fill_rect OK (fills=%d)\n", g_fill_count);
    return 0;
}
''', [], stub_gfx=True)

    def test_bad_drawable_silent(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
''' + SYSLOG_STUB + GFX_SPY + r'''
#include "x11_resource.c"
#include "x11_server.c"
int main(void){
    x11_server_reset();
    // PutImage with non-existent drawable - should not crash
    int w = 2, h = 2;
    int req_len = 7 + w * h;
    uint8_t req[64] = {0};
    req[0] = 72; req[2] = (uint8_t)(req_len & 0xFF);
    req[4] = 2; req[16] = 24;
    req[18] = (uint8_t)w; req[20] = (uint8_t)h;
    req[22] = 0; req[24] = 0;
    // drawable=0xDEADBEEF (non-existent)
    req[8] = 0xEF; req[9] = 0xBE; req[10] = 0xAD; req[11] = 0xDE;
    int n = x11_server_on_data(0, req, req_len * 4);
    assert(n > 0); // processed without crash
    fprintf(stderr, "x11_putimage: bad drawable silent OK\n");
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()