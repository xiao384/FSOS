"""chrome_browser_complete T2.5: X11 显示通道泵 x11_channel 单元测试."""
import shutil
import unittest

from test_gui_framework import run_c


STUBS = r'''
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdarg.h>
void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }
void kpanic(const char* msg) { (void)msg; }
void linux_epoll_notify_ready(int fd, uint32_t events) { (void)fd; (void)events; }
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestX11Channel(unittest.TestCase):

    def _prelude(self):
        return STUBS + r'''
#include "x11_resource.c"
#include "x11_server.c"
#include "linux_unix.c"
#include "x11_channel.c"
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
'''

    def test_request_pump_creates_window(self):
        run_c(self._prelude() + r'''
int main(void){
    x11_channel_reset();
    int fds[2];
    assert(linux_unix_socketpair(fds) == 0);
    int ci = x11_channel_accept(fds[0]);
    assert(ci == 0);
    assert(x11_channel_has_client() == 1);
    uint8_t req[32];
    mk_create_window(req, 0x40000001, 0x40000000, 10, 20, 800, 600);
    assert(linux_unix_write(fds[1], req, 32) == 32);
    x11_channel_pump(ci);
    assert(x11_server_window_exists(0x40000001));
    return 0;
}
''', [], stub_gfx=True)

    def test_event_pump_back_to_socket(self):
        run_c(self._prelude() + r'''
int main(void){
    x11_channel_reset();
    int fds[2];
    assert(linux_unix_socketpair(fds) == 0);
    int ci = x11_channel_accept(fds[0]);
    x11_server_inject_key(65, 1);            // 服务器产生 KeyPress
    x11_channel_pump(ci);                    // 泵到 socket
    uint8_t evt[64];
    int n = linux_unix_read(fds[1], evt, sizeof(evt));
    assert(n >= 32);
    assert(evt[0] == 2);                     // KeyPress
    assert(evt[1] == 65);
    return 0;
}
''', [], stub_gfx=True)

    def test_first_window_seen_after_map(self):
        run_c(self._prelude() + r'''
int main(void){
    x11_channel_reset();
    int fds[2];
    assert(linux_unix_socketpair(fds) == 0);
    int ci = x11_channel_accept(fds[0]);
    assert(x11_channel_first_window_seen(ci) == 0);
    uint8_t req[40];
    mk_create_window(req, 0x40000001, 0x40000000, 0, 0, 400, 300);
    mk_map_window(req + 32, 0x40000001);
    assert(linux_unix_write(fds[1], req, 40) == 40);
    x11_channel_pump(ci);
    assert(x11_channel_first_window_seen(ci) == 1);
    return 0;
}
''', [], stub_gfx=True)

    def test_close_on_peer_eof_reclaims_client(self):
        run_c(self._prelude() + r'''
int main(void){
    x11_channel_reset();
    int fds[2];
    assert(linux_unix_socketpair(fds) == 0);
    int ci = x11_channel_accept(fds[0]);
    assert(x11_channel_has_client() == 1);
    linux_unix_close(fds[1]);                // 对端关闭
    int rc = x11_channel_pump(ci);
    assert(rc == -1);                        // EOF
    x11_channel_close(ci);
    assert(x11_channel_has_client() == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_accept_rejects_non_unix_fd(self):
        run_c(self._prelude() + r'''
int main(void){
    x11_channel_reset();
    assert(x11_channel_accept(5) == -9);
    assert(x11_channel_accept(-1) == -9);
    assert(x11_channel_has_client() == 0);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()