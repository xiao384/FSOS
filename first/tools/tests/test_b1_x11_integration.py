import unittest
from test_gui_framework import run_c


SYSLOG_STUB = r'''
#include <stdarg.h>
void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }
void linux_epoll_notify_ready(int fd, uint32_t events) { (void)fd; (void)events; }  /* T5.2 */
void syslog_init(void) {}
int  syslog_count(void) { return 0; }
int  syslog_read(int idx, int* lv, char* buf, int n) { (void)idx;(void)lv;(void)buf;(void)n; return 0; }
void syslog_flush(void) {}
void kpanic(const char* msg) { (void)msg; }
'''

GFX_SPY = r'''
static uint8_t g_screen[256][256][3];
void gfx_pixel_rgb(int x, int y, uint8_t r, uint8_t g, uint8_t b) {
    if (x < 0 || x >= 256 || y < 0 || y >= 256) return;
    g_screen[y][x][0] = r; g_screen[y][x][1] = g; g_screen[y][x][2] = b;
}
void gfx_fill_rgb(int x0, int y0, int x1, int y1, uint8_t r, uint8_t g, uint8_t b) {
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++)
            gfx_pixel_rgb(x, y, r, g, b);
}
'''


class TestB1X11Integration(unittest.TestCase):
    def test_full_x11_flow(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
''' + SYSLOG_STUB + GFX_SPY + r'''
#include "x11_resource.c"
#include "x11_server.c"
#include "linux_unix.c"
static void put16(uint8_t* p, uint16_t v) { p[0]=v&0xFF; p[1]=(v>>8)&0xFF; }
static void put32(uint8_t* p, uint32_t v) { p[0]=v&0xFF; p[1]=(v>>8)&0xFF; p[2]=(v>>16)&0xFF; p[3]=(v>>24)&0xFF; }
int main(void){
    x11_server_reset();
    linux_unix_reset();
    memset(g_screen, 0, sizeof(g_screen));

    // 1. Chrome connects via socketpair
    int fds[2];
    assert(linux_unix_socketpair(fds) == 0);

    // 2. CreateWindow (id=0x40000001, parent=0x40000000, 10,20, 100x80)
    uint8_t req[256] = {0};
    req[0] = 1; put16(req+2, 8);
    put32(req+4, 0x40000001); put32(req+8, 0x40000000);
    put16(req+12, 10); put16(req+14, 20); put16(req+16, 100); put16(req+18, 80);
    assert(x11_server_on_data(0, req, 32) == 32);
    assert(x11_server_window_exists(0x40000001));

    // 3. MapWindow
    memset(req, 0, 8);
    req[0] = 8; put16(req+2, 2); put32(req+4, 0x40000001);
    assert(x11_server_on_data(0, req, 8) == 8);
    assert(x11_server_window_mapped(0x40000001));

    // 4. PutImage 4x4 red at (10,20)
    int w=4, h=4, data_bytes=w*h*4, req_len=7+data_bytes/4;
    memset(req, 0, 256);
    req[0] = 72; put16(req+2, req_len); req[4]=2; req[16]=24;
    put16(req+18, w); put16(req+20, h); put16(req+22, 10); put16(req+24, 20);
    for (int i=0; i<w*h; i++) { req[28+i*4+0]=0; req[28+i*4+1]=0; req[28+i*4+2]=0xFF; }
    assert(x11_server_on_data(0, req, req_len*4) == req_len*4);
    // Verify pixel on gfx screen
    assert(g_screen[20][10][0] == 0xFF); // R
    // Verify dirty rect
    int dx0,dy0,dx1,dy1;
    assert(x11_server_get_dirty_rect(&dx0,&dy0,&dx1,&dy1));

    // 5. Inject keyboard event
    // T2.1: MapWindow 现在会先产生 MapNotify(19), 先清空该事件再断言 KeyPress
    uint8_t discard[64];
    x11_server_poll_event(discard, sizeof(discard));
    x11_server_inject_key(65, 1);
    uint8_t evt[64];
    int n = x11_server_poll_event(evt, sizeof(evt));
    assert(n >= 32 && evt[0] == 2 && evt[1] == 65);

    // 6. Inject mouse event
    x11_server_inject_mouse(50, 60, 1, 1);
    n = x11_server_poll_event(evt, sizeof(evt));
    assert(n >= 32 && evt[0] == 4);

    // 7. Unknown request doesn't crash
    memset(req, 0, 8);
    req[0] = 200; put16(req+2, 2);
    assert(x11_server_on_data(0, req, 8) == 8);

    fprintf(stderr, "B1 integration: full X11 flow OK\n");
    return 0;
}
''', [], stub_gfx=True)

    def test_x11_error_resilience(self):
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
    // Malformed: length=0 (should not hang/crash)
    uint8_t bad1[4] = {1, 0, 0, 0};
    int n = x11_server_on_data(0, bad1, 4);
    assert(n >= 0);
    // Partial request (only 2 bytes)
    uint8_t bad2[2] = {1, 0};
    n = x11_server_on_data(0, bad2, 2);
    assert(n >= 0);
    // Large length but insufficient data
    uint8_t bad3[8] = {0};
    bad3[0] = 1; bad3[2] = 100; bad3[3] = 0; // length=100 (400 bytes)
    n = x11_server_on_data(0, bad3, 8);
    assert(n >= 0); // should buffer and wait
    // Continue with valid request after bad ones
    uint8_t req[32] = {0};
    req[0] = 1; req[2] = 8;
    req[4] = 0x01; req[7] = 0x40; req[8] = 0x00; req[11] = 0x40;
    n = x11_server_on_data(0, req, 32);
    assert(n == 32);
    assert(x11_server_window_exists(0x40000001));
    fprintf(stderr, "B1 integration: error resilience OK\n");
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()