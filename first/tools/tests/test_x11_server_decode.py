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


class TestX11ServerDecode(unittest.TestCase):
    def test_create_window_and_map(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
''' + SYSLOG_STUB + r'''
#include "x11_resource.c"
#include "x11_server.c"
static void mk_create_window(uint8_t* r, uint32_t win, uint32_t parent, int x, int y, int w, int h) {
    memset(r, 0, 32);
    r[0] = 1; r[2] = 8; // opcode=CreateWindow, length=8 (32 bytes)
    r[4]=win&0xFF; r[5]=(win>>8)&0xFF; r[6]=(win>>16)&0xFF; r[7]=(win>>24)&0xFF;
    r[8]=parent&0xFF; r[9]=(parent>>8)&0xFF; r[10]=(parent>>16)&0xFF; r[11]=(parent>>24)&0xFF;
    r[12]=x&0xFF; r[13]=(x>>8)&0xFF; r[14]=y&0xFF; r[15]=(y>>8)&0xFF;
    r[16]=w&0xFF; r[17]=(w>>8)&0xFF; r[18]=h&0xFF; r[19]=(h>>8)&0xFF;
}
static void mk_map_window(uint8_t* r, uint32_t win) {
    memset(r, 0, 8);
    r[0] = 8; r[2] = 2; // opcode=MapWindow, length=2
    r[4]=win&0xFF; r[5]=(win>>8)&0xFF; r[6]=(win>>16)&0xFF; r[7]=(win>>24)&0xFF;
}
int main(void){
    x11_server_reset();
    uint8_t req[32];
    mk_create_window(req, 0x40000001, 0x40000000, 10, 20, 800, 600);
    int n = x11_server_on_data(0, req, 32);
    assert(n == 32);
    assert(x11_server_window_exists(0x40000001));
    assert(!x11_server_window_mapped(0x40000001));
    int x, y, w, h;
    assert(x11_server_window_geometry(0x40000001, &x, &y, &w, &h));
    assert(x == 10 && y == 20 && w == 800 && h == 600);
    mk_map_window(req, 0x40000001);
    n = x11_server_on_data(0, req, 8);
    assert(n == 8);
    assert(x11_server_window_mapped(0x40000001));
    fprintf(stderr, "x11_server: create+map OK\n");
    return 0;
}
''', [], stub_gfx=True)

    def test_intern_atom(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
''' + SYSLOG_STUB + r'''
#include "x11_resource.c"
#include "x11_server.c"
int main(void){
    x11_server_reset();
    // InternAtom "WM_PROTOCOLS"
    const char* name = "WM_PROTOCOLS";
    int name_len = 12;
    int req_len = 2 + (name_len + 3) / 4; // 2 + 3 = 5 (20 bytes)
    uint8_t req[32] = {0};
    req[0] = 16; // opcode=InternAtom
    req[2] = (uint8_t)(req_len & 0xFF);
    req[3] = (uint8_t)((req_len >> 8) & 0xFF);
    req[4] = (uint8_t)(name_len & 0xFF);
    req[5] = (uint8_t)((name_len >> 8) & 0xFF);
    req[6] = 1; // only_if_exists = true
    memcpy(req + 8, name, name_len);
    int n = x11_server_on_data(0, req, req_len * 4);
    assert(n == req_len * 4);
    // Check reply in event buffer
    uint8_t reply[64];
    int rn = x11_server_poll_event(reply, sizeof(reply));
    assert(rn >= 32);
    assert(reply[0] == 1); // success
    uint32_t atom_id = reply[8] | (reply[9]<<8) | (reply[10]<<16) | ((uint32_t)reply[11]<<24);
    assert(atom_id != 0);
    // Same atom returns same ID
    uint32_t atom2 = x11_server_intern_atom("WM_PROTOCOLS");
    assert(atom2 == atom_id);
    fprintf(stderr, "x11_server: intern_atom OK (atom=0x%x)\n", atom_id);
    return 0;
}
''', [], stub_gfx=True)

    def test_put_image(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
''' + SYSLOG_STUB + r'''
#include "x11_resource.c"
#include "x11_server.c"
int main(void){
    x11_server_reset();
    // PutImage 4x4 RGBA
    int w = 4, h = 4;
    int data_bytes = w * h * 4; // 64
    int req_len = 7 + data_bytes / 4; // header 28 bytes = 7 units, data 64 bytes = 16 units
    uint8_t req[256] = {0};
    req[0] = 72; // opcode=PutImage
    req[2] = (uint8_t)(req_len & 0xFF);
    req[3] = (uint8_t)((req_len >> 8) & 0xFF);
    req[4] = 2; // format=ZPixmap
    // drawable at 8-11
    // gc at 12-15
    req[16] = 24; // depth
    req[18] = (uint8_t)w; req[20] = (uint8_t)h;
    req[22] = 100; req[24] = 200; // dst_x=100, dst_y=200
    // Fill pixel data (RGBA)
    for (int i = 0; i < w * h; i++) {
        req[28 + i*4 + 0] = 0xFF; // R
        req[28 + i*4 + 1] = 0x00; // G
        req[28 + i*4 + 2] = 0x00; // B
        req[28 + i*4 + 3] = 0xFF; // A
    }
    int total = req_len * 4;
    int n = x11_server_on_data(0, req, total);
    assert(n == total);
    // Check PutImage cached
    uint32_t px, py, pw, ph;
    uint8_t buf[512*512*4];
    assert(x11_server_get_putimage(&px, &py, &pw, &ph, buf, sizeof(buf)));
    assert(px == 100 && py == 200 && pw == 4 && ph == 4);
    assert(buf[0] == 0xFF && buf[1] == 0x00 && buf[2] == 0x00);
    // Check dirty rect
    int dx0, dy0, dx1, dy1;
    assert(x11_server_get_dirty_rect(&dx0, &dy0, &dx1, &dy1));
    assert(dx0 == 100 && dy0 == 200);
    fprintf(stderr, "x11_server: put_image OK\n");
    return 0;
}
''', [], stub_gfx=True)

    def test_unknown_request_skip(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
''' + SYSLOG_STUB + r'''
#include "x11_resource.c"
#include "x11_server.c"
int main(void){
    x11_server_reset();
    // Unknown opcode 200, length=2 (8 bytes)
    uint8_t req[8] = {0};
    req[0] = 200; req[2] = 2;
    int n = x11_server_on_data(0, req, 8);
    assert(n == 8); // processed without crash
    // PolyText8 (opcode 74) - known but not implemented
    req[0] = 74; req[2] = 2;
    n = x11_server_on_data(0, req, 8);
    assert(n == 8);
    fprintf(stderr, "x11_server: unknown request skip OK\n");
    return 0;
}
''', [], stub_gfx=True)

    def test_event_encoding(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
''' + SYSLOG_STUB + r'''
#include "x11_resource.c"
#include "x11_server.c"
int main(void){
    x11_server_reset();
    // Key press
    x11_server_inject_key(65, 1);
    uint8_t evt[64];
    int n = x11_server_poll_event(evt, sizeof(evt));
    assert(n >= 32);
    assert(evt[0] == 2);  // KeyPress
    assert(evt[1] == 65); // keycode
    // Key release
    x11_server_inject_key(65, 0);
    n = x11_server_poll_event(evt, sizeof(evt));
    assert(n >= 32);
    assert(evt[0] == 3);  // KeyRelease
    // Mouse button press
    x11_server_inject_mouse(100, 200, 1, 1);
    n = x11_server_poll_event(evt, sizeof(evt));
    assert(n >= 32);
    assert(evt[0] == 4);  // ButtonPress
    assert(evt[1] == 1);  // button
    // Mouse motion
    x11_server_inject_mouse(150, 250, 0, 0);
    n = x11_server_poll_event(evt, sizeof(evt));
    assert(n >= 32);
    assert(evt[0] == 6);  // MotionNotify
    int x = evt[16] | (evt[17] << 8);
    int y = evt[18] | (evt[19] << 8);
    assert(x == 150 && y == 250);
    fprintf(stderr, "x11_server: event encoding OK\n");
    return 0;
}
''', [], stub_gfx=True)

    def test_gc_pixmap_lifecycle(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
''' + SYSLOG_STUB + r'''
#include "x11_resource.c"
#include "x11_server.c"
int main(void){
    x11_server_reset();
    // CreateGC: opcode=55, length=4, gc_id, drawable, mask=0
    uint8_t req[32] = {0};
    req[0] = 55; req[2] = 4;
    req[4] = 0x01; req[5] = 0x00; req[6] = 0x00; req[7] = 0x40; // gc_id=0x40000001
    req[8] = 0x02; req[9] = 0x00; req[10] = 0x00; req[11] = 0x40; // drawable
    int n = x11_server_on_data(0, req, 16);
    assert(n == 16);
    assert(x11_server_gc_exists(0x40000001));
    // FreeGC: opcode=60, length=2, gc_id
    memset(req, 0, 16);
    req[0] = 60; req[2] = 2;
    req[4] = 0x01; req[5] = 0x00; req[6] = 0x00; req[7] = 0x40;
    n = x11_server_on_data(0, req, 8);
    assert(n == 8);
    assert(!x11_server_gc_exists(0x40000001));
    // CreatePixmap: opcode=53, length=4, px_id, drawable, depth, w, h
    memset(req, 0, 32);
    req[0] = 53; req[2] = 4;
    req[4] = 0x03; req[7] = 0x40; // px_id
    req[8] = 0x02; req[11] = 0x40; // drawable
    req[12] = 24; // depth
    req[14] = 64; req[16] = 64; // w=64, h=64
    n = x11_server_on_data(0, req, 16);
    assert(n == 16);
    assert(x11_server_pixmap_exists(0x40000003));
    fprintf(stderr, "x11_server: gc/pixmap lifecycle OK\n");
    return 0;
}
''', [], stub_gfx=True)

    def test_map_window_emits_map_notify_and_first_window_flag(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
''' + SYSLOG_STUB + r'''
#include "x11_resource.c"
#include "x11_server.c"
static void mk_create_window(uint8_t* r, uint32_t win, uint32_t parent, int x, int y, int w, int h) {
    memset(r, 0, 32);
    r[0] = 1; r[2] = 8;
    r[4]=win&0xFF; r[5]=(win>>8)&0xFF; r[6]=(win>>16)&0xFF; r[7]=(win>>24)&0xFF;
    r[8]=parent&0xFF; r[9]=(parent>>8)&0xFF; r[10]=(parent>>16)&0xFF; r[11]=(parent>>24)&0xFF;
    r[12]=x&0xFF; r[13]=(x>>8)&0xFF; r[14]=y&0xFF; r[15]=(y>>8)&0xFF;
    r[16]=w&0xFF; r[17]=(w>>8)&0xFF; r[18]=h&0xFF; r[19]=(h>>8)&0xFF;
}
static void mk_map_window(uint8_t* r, uint32_t win) {
    memset(r, 0, 8);
    r[0] = 8; r[2] = 2;
    r[4]=win&0xFF; r[5]=(win>>8)&0xFF; r[6]=(win>>16)&0xFF; r[7]=(win>>24)&0xFF;
}
int main(void){
    x11_server_reset();
    x11_server_on_client_connect(0);
    assert(x11_server_first_window_flag(0) == 0);
    uint8_t req[32];
    mk_create_window(req, 0x40000001, 0x40000000, 10, 20, 800, 600);
    x11_server_on_data(0, req, 32);
    mk_map_window(req, 0x40000001);
    x11_server_on_data(0, req, 8);
    assert(x11_server_first_window_flag(0) == 1);
    uint8_t evt[64];
    int n = x11_server_poll_event(evt, sizeof(evt));
    assert(n >= 32);
    assert(evt[0] == 19);                 // MapNotify
    assert(evt[4] == 0x01);               // window id 低字节
    return 0;
}
''', [], stub_gfx=True)

    def test_put_image_fallback_first_window_flag(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
''' + SYSLOG_STUB + r'''
#include "x11_resource.c"
#include "x11_server.c"
int main(void){
    x11_server_reset();
    x11_server_on_client_connect(0);
    assert(x11_server_first_window_flag(0) == 0);
    // PutImage 4x4, 无 MapWindow -> 兜底置首窗标志
    int w = 4, h = 4;
    int data_bytes = w * h * 4;
    int req_len = 7 + data_bytes / 4;
    uint8_t req[256] = {0};
    req[0] = 72; req[2] = (uint8_t)req_len;
    req[4] = 2; req[16] = 24;
    req[18] = (uint8_t)w; req[20] = (uint8_t)h;
    req[22] = 10; req[24] = 20;
    int total = req_len * 4;
    assert(x11_server_on_data(0, req, total) == total);
    assert(x11_server_first_window_flag(0) == 1);
    return 0;
}
''', [], stub_gfx=True)

    def test_on_client_connect_resets_first_window_flag(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
''' + SYSLOG_STUB + r'''
#include "x11_resource.c"
#include "x11_server.c"
int main(void){
    x11_server_reset();
    x11_server_on_client_connect(0);
    // 首次 PutImage 置位
    int w = 2, h = 2, data_bytes = w*h*4, req_len = 7 + data_bytes/4;
    uint8_t req[256] = {0};
    req[0] = 72; req[2] = (uint8_t)req_len; req[18] = w; req[20] = h;
    x11_server_on_data(0, req, req_len*4);
    assert(x11_server_first_window_flag(0) == 1);
    // 重连重置
    x11_server_on_client_connect(0);
    assert(x11_server_first_window_flag(0) == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_emit_expose_event_encoding(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
''' + SYSLOG_STUB + r'''
#include "x11_resource.c"
#include "x11_server.c"
int main(void){
    x11_server_reset();
    x11_server_on_client_connect(0);
    x11_server_emit_expose(0, 0x40000002, 5, 10, 100, 50);
    uint8_t evt[64];
    int n = x11_server_poll_event(evt, sizeof(evt));
    assert(n >= 32);
    assert(evt[0] == 12);                 // Expose
    int x = evt[8] | (evt[9] << 8);
    int y = evt[10] | (evt[11] << 8);
    int w = evt[12] | (evt[13] << 8);
    int h = evt[14] | (evt[15] << 8);
    assert(x == 5 && y == 10 && w == 100 && h == 50);
    return 0;
}
''', [], stub_gfx=True)

    def test_inject_scroll_up_produces_button_press(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
''' + SYSLOG_STUB + r'''
#include "x11_resource.c"
#include "x11_server.c"
int main(void){
    x11_server_reset();
    x11_server_on_client_connect(0);
    x11_server_inject_scroll(120, 240, 4);   // 上滚
    uint8_t evt[64];
    int n = x11_server_poll_event(evt, 32);  // 只取第一个事件
    assert(n == 32);
    assert(evt[0] == 4);                     // ButtonPress
    assert(evt[1] == 4);                     // button 4
    n = x11_server_poll_event(evt, 32);
    assert(n == 32);
    assert(evt[0] == 5);                     // ButtonRelease
    assert(evt[1] == 4);
    return 0;
}
''', [], stub_gfx=True)

    def test_inject_scroll_down_button5(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
''' + SYSLOG_STUB + r'''
#include "x11_resource.c"
#include "x11_server.c"
int main(void){
    x11_server_reset();
    x11_server_on_client_connect(0);
    x11_server_inject_scroll(10, 20, 5);     // 下滚
    uint8_t evt[64];
    int n = x11_server_poll_event(evt, sizeof(evt));
    assert(n >= 32);
    assert(evt[0] == 4 && evt[1] == 5);      // ButtonPress button 5
    return 0;
}
''', [], stub_gfx=True)

    def test_focus_set_get_roundtrip(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
''' + SYSLOG_STUB + r'''
#include "x11_resource.c"
#include "x11_server.c"
int main(void){
    x11_server_reset();
    x11_server_on_client_connect(2);
    uint32_t w = 0;
    assert(x11_server_get_focus(2, &w) == 0);        // 初始无焦点
    x11_server_set_focus(2, 0x40000009);
    assert(x11_server_get_focus(2, &w) == 1);
    assert(w == 0x40000009);
    // 重连重置
    x11_server_on_client_connect(2);
    assert(x11_server_get_focus(2, &w) == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_get_geometry_reply(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
''' + SYSLOG_STUB + r'''
#include "x11_resource.c"
#include "x11_server.c"
static void mk_create_window(uint8_t* r, uint32_t win, uint32_t parent, int x, int y, int w, int h) {
    memset(r, 0, 32);
    r[0] = 1; r[2] = 8;
    r[4]=win&0xFF; r[5]=(win>>8)&0xFF; r[6]=(win>>16)&0xFF; r[7]=(win>>24)&0xFF;
    r[8]=parent&0xFF; r[9]=(parent>>8)&0xFF; r[10]=(parent>>16)&0xFF; r[11]=(parent>>24)&0xFF;
    r[12]=x&0xFF; r[13]=(x>>8)&0xFF; r[14]=y&0xFF; r[15]=(y>>8)&0xFF;
    r[16]=w&0xFF; r[17]=(w>>8)&0xFF; r[18]=h&0xFF; r[19]=(h>>8)&0xFF;
}
int main(void){
    x11_server_reset();
    x11_server_on_client_connect(0);
    uint8_t req[32];
    mk_create_window(req, 0x40000001, 0x40000000, 10, 20, 800, 600);
    x11_server_on_data(0, req, 32);
    // GetGeometry(14): drawable at offset 4
    memset(req, 0, 32);
    req[0] = 14; req[2] = 2;
    req[4] = 0x01; req[5] = 0x00; req[6] = 0x00; req[7] = 0x40;
    assert(x11_server_on_data(0, req, 8) == 8);
    uint8_t reply[64];
    int n = x11_server_poll_event(reply, 32);
    assert(n == 32);
    assert(reply[0] == 1);                        // Reply
    int gx = reply[12] | (reply[13] << 8);
    int gy = reply[14] | (reply[15] << 8);
    int gw = reply[16] | (reply[17] << 8);
    int gh = reply[18] | (reply[19] << 8);
    assert(gx == 10 && gy == 20 && gw == 800 && gh == 600);
    return 0;
}
''', [], stub_gfx=True)

    def test_get_property_minimal_reply(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
''' + SYSLOG_STUB + r'''
#include "x11_resource.c"
#include "x11_server.c"
int main(void){
    x11_server_reset();
    x11_server_on_client_connect(0);
    // GetProperty(20) 请求
    uint8_t req[32] = {0};
    req[0] = 20; req[2] = 6;
    req[4] = 0x01; req[5] = 0x00; req[6] = 0x00; req[7] = 0x40;  // window
    assert(x11_server_on_data(0, req, 24) == 24);
    uint8_t reply[64];
    int n = x11_server_poll_event(reply, 32);
    assert(n == 32);
    assert(reply[0] == 1);                        // Reply
    assert(reply[1] == 0);                        // format None
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()