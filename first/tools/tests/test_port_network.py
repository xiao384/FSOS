"""P1.1 socket 身份字段与选项落值测试。"""
import shutil
import unittest

from test_gui_framework import run_c
from test_linux_socket_addr import SOCKET_ADDR_STUBS


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestPortNetwork(unittest.TestCase):

    def test_identity_and_option_roundtrip(self):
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
    int fd = (int)r; assert(fd >= 0);
    int v = g_test_ctx.fds[fd];
    assert(g_sockets[LINUX_SOCKET_IDX(v)].proto == 1);        /* TCP */
    int opt = 1;
    assert(linux_socket_begin(54, fd, 1, 2, (uint64_t)(uintptr_t)&opt, 4, 0) == 0);
    assert(g_sockets[LINUX_SOCKET_IDX(v)].reuseaddr == 1);
    uint32_t optlen=4;
    int out = 0;
    assert(linux_socket_begin(55, fd, 1, 2, (uint64_t)(uintptr_t)&out, (uint64_t)(uintptr_t)&optlen, 0) == 0);
    assert(out == 1);                                         /* 回读真实值 */

    r = linux_socket_begin(41, 2, 2, 0, 0, 0, 0);             /* UDP */
    int fd2 = (int)r; assert(fd2 >= 0);
    int v2 = g_test_ctx.fds[fd2];
    assert(g_sockets[LINUX_SOCKET_IDX(v2)].proto == 2);
    return 0;
}
''', [], stub_gfx=True)

    def test_tcp_nodelay_roundtrip(self):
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
    int fd = (int)r; assert(fd >= 0);
    int v = g_test_ctx.fds[fd];
    int opt = 1;
    assert(linux_socket_begin(54, fd, 6, 1, (uint64_t)(uintptr_t)&opt, 4, 0) == 0);
    assert(g_sockets[LINUX_SOCKET_IDX(v)].nodelay == 1);
    uint32_t optlen=4;
    int out = 0;
    assert(linux_socket_begin(55, fd, 6, 1, (uint64_t)(uintptr_t)&out, (uint64_t)(uintptr_t)&optlen, 0) == 0);
    assert(out == 1);
    return 0;
}
''', [], stub_gfx=True)

    def test_field_order_append_only(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include "linux_socket.h"
#include "linux.h"
''' + SOCKET_ADDR_STUBS + r'''
#include "linux_socket.c"
#include "linux_unix.c"
#include "linux_epoll.c"
int main(void){
    /* P1.1: 旧字段 offset 不变（尾部追加） */
    assert(offsetof(linux_socket_t, in_use) == 0);
    assert(offsetof(linux_socket_t, conn_gen) > offsetof(linux_socket_t, conn));
    assert(sizeof(linux_socket_t) >= (int)(sizeof(void*) + 40));
    return 0;
}
''', [], stub_gfx=True)

    # ==================== P1.2 绑定表与四元组冲突 ====================
    _BIND_PRELUDE = r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#define PORT_HOST_TEST
#include "port.h"
#include "port.c"
static port_principal_t mk(int pid) {
    port_principal_t p; p.kind = PORT_PRINCIPAL_PROCESS; p.sid = 0; p.pid = pid; p.session = 0; return p;
}
static const uint8_t LO[4] = {127,0,0,1};
'''

    def test_bind_conflict_and_shared_space(self):
        run_c(self._BIND_PRELUDE + r'''
int main(void){
    port_reset(); port_init();
    port_principal_t caller = mk(9);
    int g = 0;
    assert(port_net_bind_check(PORT_PROTO_TCP, 2, LO, 8080, &caller, 0, &g) == 0);
    assert(port_net_bind_commit(PORT_PROTO_TCP, 2, LO, 8080, &caller, 0, g) == 0);
    assert(port_net_bind_commit(PORT_PROTO_UDP, 2, LO, 8080, &caller, 0, 0) == 0);   /* UDP 同号不冲突 */
    assert(port_net_bind_check(PORT_PROTO_TCP, 2, LO, 8080, &caller, 0, &g) == PORT_EADDRINUSE);
    port_bind_view_t v;
    assert(port_net_binding_lookup(PORT_PROTO_TCP, 2, LO, 8080, &v) == 0);
    assert(v.port_number == 8080 && v.family == 2 && v.state == PORT_NET_BOUND && v.pid == 9 && v.rx_ok == 0);
    assert(port_net_binding_release(9, PORT_PROTO_TCP, 8080) == 0);
    assert(port_net_binding_lookup(PORT_PROTO_TCP, 2, LO, 8080, &v) == PORT_ENOENT);
    assert(port_net_binding_release(9, PORT_PROTO_TCP, 8080) == PORT_ENOENT);       /* 重复释放 no-op */
    return 0;
}
''', [], stub_gfx=True)

    def test_bind_check_is_pure(self):
        run_c(self._BIND_PRELUDE + r'''
int main(void){
    port_reset(); port_init();
    port_principal_t caller = mk(9);
    int g = 0;
    port_stats_t s1, s2;
    port_stats(&s1);
    assert(port_net_bind_check(PORT_PROTO_TCP, 2, LO, 8080, &caller, 0, &g) == 0);
    assert(port_net_bind_check(PORT_PROTO_TCP, 2, LO, 8080, &caller, 0, &g) == 0);
    port_stats(&s2);
    assert(s1.bindings_open == s2.bindings_open);          /* 纯校验不写状态 */
    assert(port_net_bind_commit(PORT_PROTO_TCP, 2, LO, 8080, &caller, 0, g) == 0);
    port_stats(&s2);
    assert(s2.bindings_open == s1.bindings_open + 1);
    return 0;
}
''', [], stub_gfx=True)

    def test_listen_requires_bound(self):
        run_c(self._BIND_PRELUDE + r'''
int main(void){
    port_reset(); port_init();
    assert(port_net_listen(PORT_PROTO_TCP, 9, 8080, 4) == PORT_EINVAL);   /* 未 bind */
    port_principal_t caller = mk(9);
    int g = 0;
    assert(port_net_bind_commit(PORT_PROTO_TCP, 2, LO, 8080, &caller, 0, g) == 0);
    assert(port_net_listen(PORT_PROTO_TCP, 9, 8080, 4) == 0);
    assert(port_net_listen(PORT_PROTO_TCP, 9, 8080, 4) == PORT_EINVAL);   /* 重复 listen */
    port_bind_view_t v;
    assert(port_net_binding_lookup(PORT_PROTO_TCP, 2, LO, 8080, &v) == 0);
    assert(v.state == PORT_NET_LISTENING && v.backlog == 4);
    return 0;
}
''', [], stub_gfx=True)

    def test_table_full_and_control_reject(self):
        run_c(self._BIND_PRELUDE + r'''
int main(void){
    port_reset(); port_init();
    port_principal_t caller = mk(9);
    int g = 0;
    assert(port_net_bind_check(PORT_PROTO_TCP, 2, LO, 80, &caller, 0, &g) == PORT_EACCES);  /* 1..100 */
    assert(port_net_bind_check(PORT_PROTO_TCP, 2, LO, 0, &caller, 0, &g) == PORT_EINVAL);
    for (int i = 0; i < PORT_BIND_TABLE_MAX; i++) {
        assert(port_net_bind_commit(PORT_PROTO_TCP, 2, LO, 9000 + i, &caller, 0, 0) == 0);
    }
    assert(port_net_bind_check(PORT_PROTO_TCP, 2, LO, 9100, &caller, 0, &g) == PORT_ENOSPC);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()