import unittest
from test_gui_framework import run_c


SOCKET_ADDR_STUBS = r'''
#define LINUX_SOCKET_HOST_TEST
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "linux.h"
#include "port.h"
static linux_ctx_t g_test_ctx;
static int g_test_ctx_ready = 0;
linux_ctx_t* linux_ctx_current(void) {
    if (g_test_ctx_ready) return &g_test_ctx;
    return 0;
}
int net_tcp_connect(const uint8_t d[4], uint16_t p, void** o, int t) {
    (void)d;(void)p;(void)t; if(o)*o=(void*)1; return 0;
}
int net_tcp_send(void* c, const void* data, int len) { (void)c;(void)data; return len; }
static int g_recv_timeout = -1;
int net_tcp_recv(void* c, void* buf, int cap, int t) { (void)c;(void)buf;(void)cap; g_recv_timeout=t; return -1; }
void net_tcp_close(void* c) { (void)c; }
static int g_net_poll_events = 4;
static int g_net_error = 0;
static uint32_t g_socket_ticks;
static uint32_t g_ready_after;
static const void* g_readonly;
int net_tcp_connect_start(const uint8_t d[4], uint16_t p, void** o) {
    g_net_poll_events=0; return net_tcp_connect(d,p,o,0);
}
int net_tcp_poll(void* c) { (void)c; return g_net_poll_events; }
int net_tcp_error(void* c) { (void)c; return g_net_error; }
int net_tcp_local_address(void* c,uint8_t ip[4],uint16_t* port) {
    (void)c;ip[0]=10;ip[1]=0;ip[2]=2;ip[3]=15;*port=32768;return 0;
}
void net_poll(void) { if(g_ready_after && g_socket_ticks>=g_ready_after) g_net_poll_events=5; }
uint32_t get_ticks(void) { return g_socket_ticks; }
int linux_fd_poll(int v,int events) { (void)v;return events & 5; }
static int g_net_valid = 1;
static uint32_t g_net_gen = 1;
uint32_t net_tcp_generation(void* c) { (void)c; return g_net_gen; }
int net_tcp_valid(void* c) { (void)c; return g_net_valid; }
port_class_t port_classify(int32_t p) {
    if (p == 0) return PORT_CLASS_RESERVED;
    if (p >= 1 && p <= PORT_CONTROL_MAX) return PORT_CLASS_CONTROL;
    if (p >= PORT_CONTROL_MAX + 1 && p <= 65535) return PORT_CLASS_NETWORK;
    return PORT_CLASS_INVALID;
}
int port_audit_push(port_event_t ev, int port, const port_principal_t* who) {
    (void)ev;(void)port;(void)who; return 0;
}
int port_net_bind_check(int proto, int family, const uint8_t addr[4], int port,
                        const port_principal_t* caller, uint32_t flags, int* out_grant) {
    (void)proto;(void)family;(void)addr;(void)port;(void)caller;(void)flags;
    if (out_grant) *out_grant = 0;
    return 0;
}
int port_net_bind_commit(int proto, int family, const uint8_t addr[4], int port,
                         const port_principal_t* caller, uint32_t flags, int grant) {
    (void)proto;(void)family;(void)addr;(void)port;(void)caller;(void)flags;(void)grant;
    return 0;
}
int port_net_listen(int proto, int pid, int port, int backlog) {
    (void)proto;(void)pid;(void)port;(void)backlog; return 0;
}
int uaccess_ok(const void* p, unsigned long n) { return (uintptr_t)p > 4096 && n <= 65536; }
int uaccess_write_ok(const void* p, unsigned long n) { return p != g_readonly && uaccess_ok(p,n); }
void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }
void sched_sleep(uint32_t ms) { g_socket_ticks += ms; }   /* T5.1 */
static void ctx_init(void) {
    g_test_ctx.pid = 1; g_test_ctx.in_use = 1;
    for (int i = 0; i < LINUX_FD_MAX; i++) g_test_ctx.fds[i] = LINUX_FD_NONE;
    g_test_ctx_ready = 1;
}
'''


class TestLinuxSocketAddr(unittest.TestCase):
    def test_getsockname_fills_address(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "linux_socket.h"
#include "linux.h"
''' + SOCKET_ADDR_STUBS + r'''
#include "linux_socket.c"
#include "linux_unix.c"
#include "linux_epoll.c"
int main(void){
    ctx_init();
    uint64_t r = linux_socket_begin(41, 2, 1, 0, 0, 0, 0);
    assert((int)r >= 0);
    int fd = (int)r;
    uint32_t addrlen=16;
    uint8_t addr[16];
    memset(addr, 0xFF, 16);
    r = linux_socket_begin(51, (uint64_t)fd, (uint64_t)(uintptr_t)addr, (uint64_t)(uintptr_t)&addrlen, 0, 0, 0);
    assert(r == 0);
    assert(addr[0] == 2 && addr[1] == 0 && addrlen == 16);
    assert(addr[4] == 0 && addr[5] == 0 && addr[6] == 0 && addr[7] == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_getpeername_after_connect(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "linux_socket.h"
#include "linux.h"
''' + SOCKET_ADDR_STUBS + r'''
#include "linux_socket.c"
#include "linux_unix.c"
#include "linux_epoll.c"
int main(void){
    ctx_init();
    uint64_t r = linux_socket_begin(41, 2, 1, 0, 0, 0, 0);
    int fd = (int)r;
    assert(fd >= 0);
    uint8_t peer[16] = {2, 0, 0x12, 0x34, 93, 184, 216, 34};
    r = linux_socket_begin(42, (uint64_t)fd, (uint64_t)(uintptr_t)peer, 16, 0, 0, 0);
    assert(r == 0);
    uint32_t addrlen=16;
    uint8_t addr[16];
    memset(addr, 0, 16);
    r = linux_socket_begin(52, (uint64_t)fd, (uint64_t)(uintptr_t)addr, (uint64_t)(uintptr_t)&addrlen, 0, 0, 0);
    assert(r == 0);
    assert(addr[0] == 2 && addr[1] == 0 && addrlen == 16);
    assert(addr[2] == 0x12 && addr[3] == 0x34);
    assert(addr[4] == 93 && addr[5] == 184 && addr[6] == 216 && addr[7] == 34);
    return 0;
}
''', [], stub_gfx=True)

    def test_getpeername_not_connected(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include "linux_socket.h"
#include "linux.h"
''' + SOCKET_ADDR_STUBS + r'''
#include "linux_socket.c"
#include "linux_unix.c"
#include "linux_epoll.c"
int main(void){
    ctx_init();
    uint64_t r = linux_socket_begin(41, 2, 1, 0, 0, 0, 0);
    int fd = (int)r;
    uint32_t addrlen=16;
    uint8_t addr[16];
    r = linux_socket_begin(52, (uint64_t)fd, (uint64_t)(uintptr_t)addr, (uint64_t)(uintptr_t)&addrlen, 0, 0, 0);
    assert((int64_t)r == -107);
    return 0;
}
''', [], stub_gfx=True)

    def test_accept4_returns_eagain(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include "linux_socket.h"
#include "linux.h"
''' + SOCKET_ADDR_STUBS + r'''
#include "linux_socket.c"
#include "linux_unix.c"
#include "linux_epoll.c"
int main(void){
    ctx_init();
    uint64_t r = linux_socket_begin(288, 0, 0, 0, 0, 0, 0);
    assert((int64_t)r == -11);
    return 0;
}
''', [], stub_gfx=True)

    def test_setsockopt_whitelist(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include "linux_socket.h"
#include "linux.h"
''' + SOCKET_ADDR_STUBS + r'''
#include "linux_socket.c"
#include "linux_unix.c"
#include "linux_epoll.c"
int main(void){
    ctx_init();
    uint64_t r = linux_socket_begin(41, 2, 1, 0, 0, 0, 0);
    int fd = (int)r;
    int opt=1;
    assert(linux_socket_begin(54, fd, 1, 2, (uint64_t)(uintptr_t)&opt, 4, 0) == 0);
    assert(linux_socket_begin(54, fd, 1, 15, (uint64_t)(uintptr_t)&opt, 4, 0) == 0);
    assert((int64_t)linux_socket_begin(54, fd, 1, 20, 0, 0, 0) == -92);
    assert((int64_t)linux_socket_begin(54, fd, 1, 21, 0, 0, 0) == -92);
    assert(linux_socket_begin(54, fd, 6, 1, (uint64_t)(uintptr_t)&opt, 4, 0) == 0);
    assert((int64_t)linux_socket_begin(54, fd, 1, 99, 0, 0, 0) == -92);
    assert((int64_t)linux_socket_begin(54, fd, 6, 99, 0, 0, 0) == -92);
    assert((int64_t)linux_socket_begin(54, fd, 99, 1, 0, 0, 0) == -92);
    return 0;
}
''', [], stub_gfx=True)

    def test_getsockopt_whitelist(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include "linux_socket.h"
#include "linux.h"
''' + SOCKET_ADDR_STUBS + r'''
#include "linux_socket.c"
#include "linux_unix.c"
#include "linux_epoll.c"
int main(void){
    ctx_init();
    uint64_t r = linux_socket_begin(41, 2, 1, 0, 0, 0, 0);
    int fd = (int)r;
    uint32_t optlen=4;
    int val = 0xDEAD;
    assert(linux_socket_begin(55, fd, 1, 2, (uint64_t)(uintptr_t)&val, (uint64_t)(uintptr_t)&optlen, 0) == 0);
    assert(val == 0);
    val = 0xDEAD;
    assert(linux_socket_begin(55, fd, 6, 1, (uint64_t)(uintptr_t)&val, (uint64_t)(uintptr_t)&optlen, 0) == 0);
    assert(val == 0);
    assert((int64_t)linux_socket_begin(55, fd, 1, 99, 0, 0, 0) == -92);
    return 0;
}
''', [], stub_gfx=True)

    def test_stale_handle_returns_enotconn_after_disconnect(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include "linux_socket.h"
#include "linux.h"
''' + SOCKET_ADDR_STUBS + r'''
#include "linux_socket.c"
#include "linux_unix.c"
#include "linux_epoll.c"
int main(void){
    ctx_init();
    g_net_valid = 1; g_net_gen = 7;
    uint64_t r = linux_socket_begin(41, 2, 1, 0, 0, 0, 0);
    int fd = (int)r; assert(fd >= 0);
    uint8_t peer[16] = {2, 0, 0x00, 0x50, 1, 2, 3, 4};
    r = linux_socket_begin(42, (uint64_t)fd, (uint64_t)(uintptr_t)peer, 16, 0, 0, 0);
    assert(r == 0);
    int v = g_test_ctx.fds[fd];
    char buf[8];
    // 正常读 (recv stub 返回 -1 -> -110 超时; 只要不是 -107 即句柄有效)
    int rr = linux_socket_read(v, buf, 8);
    assert(rr != -107);
    // P0B.5: 断网 (valid=0) -> 旧句柄 ENOTCONN
    g_net_valid = 0;
    assert(linux_socket_read(v, buf, 8) == -107);
    assert(linux_socket_write(v, buf, 8) == -107);
    // 恢复有效但代次变化 (槽复用) -> 仍 ENOTCONN
    g_net_valid = 1; g_net_gen = 8;
    assert(linux_socket_read(v, buf, 8) == -107);
    assert(linux_socket_write(v, buf, 8) == -107);
    // 代次一致 -> 恢复可用 (不再是 ENOTCONN)
    g_net_gen = 7;
    assert(linux_socket_read(v, buf, 8) != -107);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()