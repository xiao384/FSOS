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


class TestLinuxUnix(unittest.TestCase):
    def test_socketpair_bidirectional(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
''' + SYSLOG_STUB + r'''
#include "linux_unix.c"
int main(void){
    linux_unix_reset();
    int fds[2];
    int rc = linux_unix_socketpair(fds);
    assert(rc == 0);
    assert(fds[0] != fds[1]);
    assert(LINUX_FD_IS_UNIX(fds[0]));
    assert(LINUX_FD_IS_UNIX(fds[1]));
    // A write -> B read
    const char* msg = "hello";
    int n = linux_unix_write(fds[0], msg, 5);
    assert(n == 5);
    char buf[16] = {0};
    n = linux_unix_read(fds[1], buf, 16);
    assert(n == 5);
    assert(memcmp(buf, "hello", 5) == 0);
    // B write -> A read
    const char* msg2 = "world";
    n = linux_unix_write(fds[1], msg2, 5);
    assert(n == 5);
    memset(buf, 0, sizeof(buf));
    n = linux_unix_read(fds[0], buf, 16);
    assert(n == 5);
    assert(memcmp(buf, "world", 5) == 0);
    fprintf(stderr, "linux_unix: socketpair bidirectional OK\n");
    return 0;
}
''', [], stub_gfx=True)

    def test_peer_close_epipe_eof(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
''' + SYSLOG_STUB + r'''
#include "linux_unix.c"
int main(void){
    linux_unix_reset();
    int fds[2];
    assert(linux_unix_socketpair(fds) == 0);
    // A write before close
    const char* msg = "data";
    assert(linux_unix_write(fds[0], msg, 4) == 4);
    // Close A
    linux_unix_close(fds[0]);
    // B can still read buffered data
    char buf[16] = {0};
    int n = linux_unix_read(fds[1], buf, 16);
    assert(n == 4);
    // B read again -> EOF (A closed, no more data)
    n = linux_unix_read(fds[1], buf, 16);
    assert(n == 0);
    // B write to closed A -> EPIPE (-32)
    n = linux_unix_write(fds[1], msg, 4);
    assert(n == -32);
    linux_unix_close(fds[1]);
    fprintf(stderr, "linux_unix: peer close EPIPE/EOF OK\n");
    return 0;
}
''', [], stub_gfx=True)

    def test_buffer_full_eagain(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
''' + SYSLOG_STUB + r'''
#include "linux_unix.c"
int main(void){
    linux_unix_reset();
    int fds[2];
    assert(linux_unix_socketpair(fds) == 0);
    // Fill buffer to capacity (BUF_SIZE - 1 due to ring design)
    uint8_t big[LINUX_UNIX_BUF_SIZE];
    int n = linux_unix_write(fds[0], big, LINUX_UNIX_BUF_SIZE - 1);
    assert(n == LINUX_UNIX_BUF_SIZE - 1);
    // Next write should return -EAGAIN (-11) since buffer is full
    n = linux_unix_write(fds[0], big, 1);
    assert(n == -11);
    // Drain some, then write succeeds
    uint8_t drain[100];
    n = linux_unix_read(fds[1], drain, 100);
    assert(n == 100);
    n = linux_unix_write(fds[0], big, 50);
    assert(n == 50);
    linux_unix_close(fds[0]);
    linux_unix_close(fds[1]);
    fprintf(stderr, "linux_unix: buffer full EAGAIN OK\n");
    return 0;
}
''', [], stub_gfx=True)

    def test_connect_x11_path(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
''' + SYSLOG_STUB + r'''
#include "linux_unix.c"
int main(void){
    linux_unix_reset();
    int v = linux_unix_alloc_endpoint();
    assert(v != 0);
    assert(LINUX_FD_IS_UNIX(v));
    assert(linux_unix_is_connected(v) == 0);
    // Connect to X11 display
    int rc = linux_unix_connect(v, "/tmp/.X11-unix/X0");
    assert(rc == 0);
    assert(linux_unix_is_connected(v) == 1);
    // Unknown path
    int v2 = linux_unix_alloc_endpoint();
    assert(v2 != 0);
    rc = linux_unix_connect(v2, "/tmp/unknown");
    assert(rc == -2);
    assert(linux_unix_is_connected(v2) == 0);
    fprintf(stderr, "linux_unix: connect X11 path OK\n");
    return 0;
}
''', [], stub_gfx=True)

    def test_fd_encoding(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
''' + SYSLOG_STUB + r'''
#include "linux_unix.c"
int main(void){
    linux_unix_reset();
    int fds[2];
    assert(linux_unix_socketpair(fds) == 0);
    // fd encoding: v = -(3000 + idx)
    assert(fds[0] <= -3000);
    assert(fds[1] <= -3000);
    assert(LINUX_FD_IS_UNIX(fds[0]));
    assert(LINUX_FD_IS_UNIX(fds[1]));
    assert(LINUX_UNIX_IDX(fds[0]) < LINUX_UNIX_MAX_ENDPOINTS);
    assert(LINUX_UNIX_IDX(fds[1]) < LINUX_UNIX_MAX_ENDPOINTS);
    // Non-unix values
    assert(!LINUX_FD_IS_UNIX(-1));
    assert(!LINUX_FD_IS_UNIX(-2000));
    assert(!LINUX_FD_IS_UNIX(5));
    fprintf(stderr, "linux_unix: fd encoding OK\n");
    return 0;
}
''', [], stub_gfx=True)

    def test_pending_matches_written_bytes(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
''' + SYSLOG_STUB + r'''
#include "linux_unix.c"
int main(void){
    linux_unix_reset();
    int fds[2];
    assert(linux_unix_socketpair(fds) == 0);
    assert(linux_unix_pending(fds[1]) == 0);     // 初始无数据
    const char* msg = "hello";
    assert(linux_unix_write(fds[0], msg, 5) == 5);
    assert(linux_unix_pending(fds[1]) == 5);     // 对端可读 5 字节
    char buf[8];
    assert(linux_unix_read(fds[1], buf, 8) == 5);
    assert(linux_unix_pending(fds[1]) == 0);     // 读空后为 0
    return 0;
}
''', [], stub_gfx=True)

    def test_server_endpoint_and_peer_connected(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
''' + SYSLOG_STUB + r'''
#include "linux_unix.c"
int main(void){
    linux_unix_reset();
    int sv = linux_unix_alloc_server_endpoint();
    assert(sv < 0);
    assert(LINUX_FD_IS_UNIX(sv));
    assert(linux_unix_peer_connected(sv) == 1);   // 服务端视为可通信
    // socketpair 对端连接
    int fds[2];
    assert(linux_unix_socketpair(fds) == 0);
    assert(linux_unix_peer_connected(fds[0]) == 1);
    assert(linux_unix_peer_connected(fds[1]) == 1);
    // 对端关闭后 -> 0
    linux_unix_close(fds[1]);
    assert(linux_unix_peer_connected(fds[0]) == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_socketpair_connected_bidirectional(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
''' + SYSLOG_STUB + r'''
#include "linux_unix.c"
int main(void){
    linux_unix_reset();
    int fds[2];
    assert(linux_unix_socketpair(fds) == 0);
    assert(linux_unix_socketpair_connected(fds) == 1);
    // 两端可互读
    assert(linux_unix_write(fds[0], "AB", 2) == 2);
    assert(linux_unix_write(fds[1], "CD", 2) == 2);
    char b[4];
    assert(linux_unix_read(fds[1], b, 2) == 2 && b[0]=='A' && b[1]=='B');
    assert(linux_unix_read(fds[0], b, 2) == 2 && b[0]=='C' && b[1]=='D');
    // 非 socketpair -> 0
    int bad[2] = {5, 6};
    assert(linux_unix_socketpair_connected(bad) == 0);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()