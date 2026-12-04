"""Exercise the actual socket dispatcher with x86-64 Linux ABI values."""
import unittest

from test_gui_framework import run_c
from test_linux_socket_addr import SOCKET_ADDR_STUBS


ADAPTER = r'''
#include <assert.h>
#include <stddef.h>
''' + SOCKET_ADDR_STUBS + r'''
#include "linux_socket.c"
#include "linux_unix.c"
#include "linux_epoll.c"
static uint64_t ptr(const void* p) { return (uint64_t)(uintptr_t)p; }
static void no_unix_allocations(void) {
    for (int i=0;i<LINUX_UNIX_MAX_ENDPOINTS;i++) assert(!g_endpoints[i].in_use);
    for (int i=0;i<LINUX_UNIX_MAX_PAIRS;i++) assert(!g_pairs[i].in_use);
}
'''


class TestLinuxSocketABI(unittest.TestCase):
    def test_socketpair_distinct_fds_and_bidirectional_data(self):
        run_c(ADAPTER + r'''
int main(void) {
    ctx_init();
    for (int attempt=0;attempt<100;attempt++) {
        int pair[2]={-1,-1};
        assert(linux_socket_begin(53,1,1,0,ptr(pair),0,0)==0);
        assert(pair[0]==0 && pair[1]==1);
        char out[4]={0};
        assert(linux_socket_write(g_test_ctx.fds[pair[0]],"A\0B",3)==3);
        assert(linux_socket_read(g_test_ctx.fds[pair[1]],out,4)==3);
        assert(!memcmp(out,"A\0B",3));
        assert(linux_socket_write(g_test_ctx.fds[pair[1]],"Y",1)==1);
        assert(linux_socket_read(g_test_ctx.fds[pair[0]],out,4)==1 && out[0]=='Y');
        for (int i=0;i<2;i++) {
            linux_socket_close(g_test_ctx.fds[pair[i]]);
            g_test_ctx.fds[pair[i]]=LINUX_FD_NONE;
        }
        no_unix_allocations();
    }
    return 0;
}
''', [], stub_gfx=False)

    def test_socketpair_fd_exhaustion_rolls_back_both_endpoints(self):
        run_c(ADAPTER + r'''
int main(void) {
    ctx_init();
    for (int available=0;available<=1;available++) {
        for (int i=0;i<LINUX_FD_MAX;i++) g_test_ctx.fds[i]=LINUX_FD_TTY;
        if (available) g_test_ctx.fds[17]=LINUX_FD_NONE;
        for (int attempt=0;attempt<100;attempt++) {
            int pair[2]={123,456};
            assert((int64_t)linux_socket_begin(53,1,1,0,ptr(pair),0,0)==-24);
            assert(pair[0]==123 && pair[1]==456);
            for (int i=0;i<LINUX_FD_MAX;i++)
                assert(g_test_ctx.fds[i]==(available && i==17 ? LINUX_FD_NONE : LINUX_FD_TTY));
            no_unix_allocations();
        }
    }
    ctx_init();
    int pair[2];
    assert(linux_socket_begin(53,1,1,0,ptr(pair),0,0)==0 && pair[0]!=pair[1]);
    return 0;
}
''', [], stub_gfx=False)

    def test_epoll_linux_numbers_packed_event_and_literal_operations(self):
        run_c(ADAPTER + r'''
int main(void) {
    ctx_init();
    assert(sizeof(epoll_event_t)==12 && offsetof(epoll_event_t,data)==4);
    assert(linux_socket_handled(232) && linux_socket_handled(233));
    assert(!linux_socket_handled(293) && !linux_socket_handled(168));
    assert(linux_socket_handled(271));
    assert((int64_t)linux_socket_begin(293,0,0,0,0,0,0)==-38);
    int ep=(int)linux_socket_begin(291,0,0,0,0,0,0);
    int fd=(int)linux_socket_begin(41,2,1,0,0,0,0);
    assert(ep>=0 && fd>=0 && ep!=fd);
    unsigned char event[12], output[25];
    uint32_t events=1; uint64_t tag=0x123456789abcdef0ull;
    memcpy(event,&events,4);memcpy(event+4,&tag,8);
    assert(linux_socket_begin(233,ep,1,fd,ptr(event),0,0)==0); // ADD=1
    linux_epoll_notify_ready(g_test_ctx.fds[fd],1);
    linux_epoll_notify_ready(g_test_ctx.fds[fd],1);
    memset(output,0xa5,sizeof(output));
    assert(linux_socket_begin(232,ep,ptr(output),2,0,0,0)==2);
    assert(!memcmp(output,event,12) && !memcmp(output+12,event,12) && output[24]==0xa5);
    events=4;tag=0xfedcba9876543210ull;
    memcpy(event,&events,4);memcpy(event+4,&tag,8);
    assert(linux_socket_begin(233,ep,3,fd,ptr(event),0,0)==0); // MOD=3
    linux_epoll_notify_ready(g_test_ctx.fds[fd],1);
    assert(linux_socket_begin(232,ep,ptr(output),1,0,0,0)==0);
    linux_epoll_notify_ready(g_test_ctx.fds[fd],4);
    assert(linux_socket_begin(232,ep,ptr(output),1,0,0,0)==1);
    assert(!memcmp(output,event,12));
    assert(linux_socket_begin(233,ep,2,fd,1,0,0)==0); // DEL=2 ignores event pointer
    linux_epoll_notify_ready(g_test_ctx.fds[fd],4);
    assert(linux_socket_begin(232,ep,ptr(output),1,0,0,0)==0);
    return 0;
}
''', [], stub_gfx=False)

    def test_epoll_rejects_invalid_descriptors_buffers_and_mask(self):
        run_c(ADAPTER + r'''
int main(void) {
    ctx_init();
    int ep=(int)linux_socket_begin(291,0,0,0,0,0,0);
    int fd=(int)linux_socket_begin(41,2,1,0,0,0,0);
    epoll_event_t event={1,77};
    assert((int64_t)linux_socket_begin(233,ep,1,LINUX_FD_MAX,ptr(&event),0,0)==-9);
    assert((int64_t)linux_socket_begin(233,ep,1,63,ptr(&event),0,0)==-9);
    assert((int64_t)linux_socket_begin(233,ep,1,ep,ptr(&event),0,0)==-22);
    assert((int64_t)linux_socket_begin(233,ep,1,fd,0,0,0)==-14);
    assert((int64_t)linux_socket_begin(233,ep,99,fd,ptr(&event),0,0)==-22);
    assert((int64_t)linux_socket_begin(232,ep,ptr(&event),0,0,0,0)==-22);
    assert((int64_t)linux_socket_begin(232,ep,ptr(&event),0x7fffffff,0,0,0)==-22);
    assert((int64_t)linux_socket_begin(232,ep,0,1,0,0,0)==-14);
    uint64_t mask=0;
    assert(linux_socket_begin(281,ep,ptr(&event),1,0,0,0)==0);
    assert((int64_t)linux_socket_begin(281,ep,ptr(&event),1,0,ptr(&mask),4)==-22);
    assert((int64_t)linux_socket_begin(281,ep,ptr(&event),1,0,ptr(&mask),8)==-95);
    // epoll_wait has no signal mask arguments and must not inspect a5/a6.
    assert(linux_socket_begin(232,ep,ptr(&event),1,0,1,4)==0);
    return 0;
}
''', [], stub_gfx=False)

    def test_repeated_connect_cannot_leak_previous_tcp_handle(self):
        run_c(ADAPTER + r'''
int main(void) {
    ctx_init();int fd=(int)linux_socket_begin(41,2,1,0,0,0,0);
    uint8_t peer[16]={2,0,0,80,10,0,2,2};
    assert(linux_socket_begin(42,fd,ptr(peer),16,0,0,0)==0);
    assert((int64_t)linux_socket_begin(42,fd,ptr(peer),16,0,0,0)==-106);
    linux_socket_close(g_test_ctx.fds[fd]);
    assert(!g_sockets[0].conn && !g_sockets[0].connected && !g_sockets[0].in_use);
    return 0;
}
''', [], stub_gfx=False)

    def test_socketpair_100_cycles_no_leak(self):
        run_c(ADAPTER + r'''
int main(void) {
    for (int i = 0; i < 100; i++) {
        int fds[2];
        assert(linux_unix_socketpair(fds) == 0);
        assert(fds[0] != fds[1]);           /* A05: 两端 fd 必须不同 */
        char buf[2];
        assert(linux_unix_write(fds[0], "A", 1) == 1);
        assert(linux_unix_read(fds[1], buf, 1) == 1 && buf[0] == 'A');
        linux_unix_close(fds[0]);
        linux_unix_close(fds[1]);
    }
    for (int e = 0; e < LINUX_UNIX_MAX_ENDPOINTS; e++)
        assert(!g_endpoints[e].in_use);      /* 无端点泄漏 */
    for (int p = 0; p < LINUX_UNIX_MAX_PAIRS; p++)
        assert(!g_pairs[p].in_use);          /* 无 pair 泄漏 */
    return 0;
}
''', [], stub_gfx=False)


if __name__ == "__main__":
    unittest.main()
