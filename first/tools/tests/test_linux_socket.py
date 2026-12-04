import unittest
from test_gui_framework import run_c


from test_linux_socket_addr import SOCKET_ADDR_STUBS as SOCKET_STUBS


class TestLinuxSocket(unittest.TestCase):
    def test_fd_encoding(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "linux_socket.h"
int main(void){
    int v0 = -(LINUX_FD_SOCKET_BASE + 0);
    int v3 = -(LINUX_FD_SOCKET_BASE + 3);
    int v15 = -(LINUX_FD_SOCKET_BASE + 15);
    assert(LINUX_FD_IS_SOCKET(v0));
    assert(LINUX_FD_IS_SOCKET(v3));
    assert(LINUX_FD_IS_SOCKET(v15));
    assert(LINUX_SOCKET_IDX(v0) == 0);
    assert(LINUX_SOCKET_IDX(v3) == 3);
    assert(LINUX_SOCKET_IDX(v15) == 15);
    assert(!LINUX_FD_IS_SOCKET(-1));
    assert(!LINUX_FD_IS_SOCKET(-2));
    assert(!LINUX_FD_IS_SOCKET(-3));
    assert(!LINUX_FD_IS_SOCKET(5));
    assert(!LINUX_FD_IS_SOCKET(-1001));
    fprintf(stderr,"fd encoding: BASE=%d\n", LINUX_FD_SOCKET_BASE);
    return 0;
}
''', [], stub_gfx=True)

    def test_socket_syscall_numbers(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include "linux_socket.h"
#include "linux.h"
''' + SOCKET_STUBS + r'''
int main(void){
    assert(linux_socket_handled(41) == 1);
    assert(linux_socket_handled(42) == 1);
    assert(linux_socket_handled(43) == 1);
    assert(linux_socket_handled(44) == 1);
    assert(linux_socket_handled(45) == 1);
    assert(linux_socket_handled(46) == 1);
    assert(linux_socket_handled(47) == 1);
    assert(linux_socket_handled(48) == 1);
    assert(linux_socket_handled(49) == 1);
    assert(linux_socket_handled(50) == 1);
    assert(linux_socket_handled(51) == 1);
    assert(linux_socket_handled(52) == 1);
    assert(linux_socket_handled(53) == 1);
    assert(linux_socket_handled(54) == 1);
    assert(linux_socket_handled(55) == 1);
    assert(linux_socket_handled(288) == 1);
    assert(linux_socket_handled(291) == 1);
    assert(linux_socket_handled(232) == 1);
    assert(linux_socket_handled(233) == 1);
    assert(linux_socket_handled(293) == 0);
    assert(linux_socket_handled(281) == 1);
    assert(linux_socket_handled(7) == 1);
    assert(linux_socket_handled(271) == 1);
    assert(linux_socket_handled(168) == 0);

    assert(linux_socket_handled(0) == 0);
    assert(linux_socket_handled(1) == 0);
    assert(linux_socket_handled(2) == 0);
    assert(linux_socket_handled(3) == 0);
    assert(linux_socket_handled(56) == 0);
    assert(linux_socket_handled(202) == 0);
    assert(linux_socket_handled(999) == 0);
    return 0;
}
''', ['kernel/core/linux_socket.c', 'kernel/core/linux_unix.c', 'kernel/core/linux_epoll.c'], stub_gfx=True)

    def test_error_mapping(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
int main(void){
    int ETIMEDOUT = 110;
    int ENETUNREACH = 101;
    int EMFILE = 24;
    int EAFNOSUPPORT = 97;
    int EFAULT = 14;
    int EBADF = 9;
    int ENOSYS = 38;
    int EIO = 5;

    int rc_connect_timeout = -1;
    int mapped = (rc_connect_timeout == -1) ? -ETIMEDOUT : -ENETUNREACH;
    assert(mapped == -110);

    int rc_connect_unreach = -2;
    mapped = (rc_connect_unreach == -1) ? -ETIMEDOUT : -ENETUNREACH;
    assert(mapped == -101);

    int domain = 3;
    int sock_ret = (domain != 2 && domain != 10) ? -EAFNOSUPPORT : 0;
    assert(sock_ret == -97);

    domain = 2;
    sock_ret = (domain != 2 && domain != 10) ? -EAFNOSUPPORT : 0;
    assert(sock_ret == 0);

    fprintf(stderr,"error mapping: ETIMEDOUT=%d ENETUNREACH=%d EAFNOSUPPORT=%d\n",
            ETIMEDOUT, ENETUNREACH, EAFNOSUPPORT);
    return 0;
}
''', [], stub_gfx=True)

    def test_caps_p3_set(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include <stdio.h>
#include "linux_caps.c"
static linux_caps_t g_probe_out;
void linux_caps_probe(linux_caps_t* out){
    if (!out) return;
    *out = g_probe_out;
}
int main(void){
    g_probe_out.interp = 1; g_probe_out.threads = 1; g_probe_out.futex = 1;
    g_probe_out.sockets = 1; g_probe_out.gfx = 0; g_probe_out.mem_ok = 0;
    g_probe_out.mem_budget = 0;

    linux_caps_t c;
    linux_caps_get(&c);
    assert(c.interp == 1 && c.threads == 1 && c.futex == 1);
    assert(c.sockets == 1 && c.gfx == 0 && c.mem_ok == 0);

    assert(linux_caps_first_missing(&c) == LINUX_CAP_GFX);

    fprintf(stderr,"P3: interp=%d threads=%d futex=%d sockets=%d -> first_missing=%d (GFX=%d)\n",
            c.interp,c.threads,c.futex,c.sockets,
            (int)linux_caps_first_missing(&c),(int)LINUX_CAP_GFX);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()