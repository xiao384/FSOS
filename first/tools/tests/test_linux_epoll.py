import unittest
from test_gui_framework import run_c


EPOLL_STUBS = r'''
#include <stdarg.h>
void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }
void sched_sleep(uint32_t ms) { (void)ms; }   /* T5.1: host 无调度器, no-op */
'''


class TestLinuxEpoll(unittest.TestCase):
    def test_fd_encoding(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include "linux_epoll.h"
int main(void){
    int v0 = -(LINUX_FD_EPOLL_BASE + 0);
    int v5 = -(LINUX_FD_EPOLL_BASE + 5);
    int v15 = -(LINUX_FD_EPOLL_BASE + 15);
    assert(LINUX_FD_IS_EPOLL(v0));
    assert(LINUX_FD_IS_EPOLL(v5));
    assert(LINUX_FD_IS_EPOLL(v15));
    assert(LINUX_EPOLL_IDX(v0) == 0);
    assert(LINUX_EPOLL_IDX(v5) == 5);
    assert(LINUX_EPOLL_IDX(v15) == 15);
    assert(!LINUX_FD_IS_EPOLL(-1));
    assert(!LINUX_FD_IS_EPOLL(-2000));
    assert(!LINUX_FD_IS_EPOLL(-3999));
    assert(!LINUX_FD_IS_EPOLL(5));
    return 0;
}
''', [], stub_gfx=True)

    def test_create_and_close(self):
        run_c(r'''
#include <assert.h>
#include "linux_epoll.h"
''' + EPOLL_STUBS + r'''
#include "linux_epoll.c"
int main(void){
    linux_epoll_reset();
    int ep0 = linux_epoll_create1(0);
    assert(ep0 == 0);
    int ep1 = linux_epoll_create1(0);
    assert(ep1 == 1);
    linux_epoll_close(0);
    int ep2 = linux_epoll_create1(0);
    assert(ep2 == 0);
    linux_epoll_close(1);
    linux_epoll_close(2);
    return 0;
}
''', [], stub_gfx=True)

    def test_ctl_add_and_wait(self):
        run_c(r'''
#include <assert.h>
#include "linux_epoll.h"
''' + EPOLL_STUBS + r'''
#include "linux_epoll.c"
int main(void){
    linux_epoll_reset();
    int epfd = linux_epoll_create1(0);
    assert(epfd >= 0);
    epoll_event_t ev = {EPOLLIN, 42};
    int rc = linux_epoll_ctl(epfd, EPOLL_CTL_ADD, -2000, &ev);
    assert(rc == 0);
    epoll_event_t out[4];
    int n = linux_epoll_wait(epfd, out, 4, 0);
    assert(n == 0);
    linux_epoll_notify_ready(-2000, EPOLLIN);
    n = linux_epoll_wait(epfd, out, 4, 0);
    assert(n == 1);
    assert(out[0].events == EPOLLIN);
    assert(out[0].data == 42);
    n = linux_epoll_wait(epfd, out, 4, 0);
    assert(n == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_ctl_del(self):
        run_c(r'''
#include <assert.h>
#include "linux_epoll.h"
''' + EPOLL_STUBS + r'''
#include "linux_epoll.c"
int main(void){
    linux_epoll_reset();
    int epfd = linux_epoll_create1(0);
    epoll_event_t ev = {EPOLLIN, 100};
    assert(linux_epoll_ctl(epfd, EPOLL_CTL_ADD, -2000, &ev) == 0);
    assert(linux_epoll_ctl(epfd, EPOLL_CTL_DEL, -2000, 0) == 0);
    linux_epoll_notify_ready(-2000, EPOLLIN);
    epoll_event_t out[4];
    int n = linux_epoll_wait(epfd, out, 4, 0);
    assert(n == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_ctl_mod(self):
        run_c(r'''
#include <assert.h>
#include "linux_epoll.h"
''' + EPOLL_STUBS + r'''
#include "linux_epoll.c"
int main(void){
    linux_epoll_reset();
    int epfd = linux_epoll_create1(0);
    epoll_event_t ev = {EPOLLIN, 1};
    assert(linux_epoll_ctl(epfd, EPOLL_CTL_ADD, -2000, &ev) == 0);
    epoll_event_t ev2 = {EPOLLOUT, 2};
    assert(linux_epoll_ctl(epfd, EPOLL_CTL_MOD, -2000, &ev2) == 0);
    linux_epoll_notify_ready(-2000, EPOLLIN);
    epoll_event_t out[4];
    int n = linux_epoll_wait(epfd, out, 4, 0);
    assert(n == 0);
    linux_epoll_notify_ready(-2000, EPOLLOUT);
    n = linux_epoll_wait(epfd, out, 4, 0);
    assert(n == 1);
    assert(out[0].events == EPOLLOUT);
    assert(out[0].data == 2);
    return 0;
}
''', [], stub_gfx=True)

    def test_notify_matching_events(self):
        run_c(r'''
#include <assert.h>
#include "linux_epoll.h"
''' + EPOLL_STUBS + r'''
#include "linux_epoll.c"
int main(void){
    linux_epoll_reset();
    int epfd = linux_epoll_create1(0);
    epoll_event_t ev = {EPOLLIN | EPOLLOUT, 7};
    assert(linux_epoll_ctl(epfd, EPOLL_CTL_ADD, -2000, &ev) == 0);
    linux_epoll_notify_ready(-2000, EPOLLOUT);
    epoll_event_t out[4];
    int n = linux_epoll_wait(epfd, out, 4, 0);
    assert(n == 1);
    assert(out[0].events == EPOLLOUT);
    assert(out[0].data == 7);
    return 0;
}
''', [], stub_gfx=True)

    def test_multiple_instances_independent(self):
        run_c(r'''
#include <assert.h>
#include "linux_epoll.h"
''' + EPOLL_STUBS + r'''
#include "linux_epoll.c"
int main(void){
    linux_epoll_reset();
    int ep0 = linux_epoll_create1(0);
    int ep1 = linux_epoll_create1(0);
    assert(ep0 != ep1);
    epoll_event_t ev = {EPOLLIN, 10};
    assert(linux_epoll_ctl(ep0, EPOLL_CTL_ADD, -2000, &ev) == 0);
    epoll_event_t ev2 = {EPOLLIN, 20};
    assert(linux_epoll_ctl(ep1, EPOLL_CTL_ADD, -2000, &ev2) == 0);
    linux_epoll_notify_ready(-2000, EPOLLIN);
    epoll_event_t out0[4], out1[4];
    int n0 = linux_epoll_wait(ep0, out0, 4, 0);
    int n1 = linux_epoll_wait(ep1, out1, 4, 0);
    assert(n0 == 1 && out0[0].data == 10);
    assert(n1 == 1 && out1[0].data == 20);
    return 0;
}
''', [], stub_gfx=True)

    def test_error_cases(self):
        run_c(r'''
#include <assert.h>
#include "linux_epoll.h"
''' + EPOLL_STUBS + r'''
#include "linux_epoll.c"
int main(void){
    linux_epoll_reset();
    assert(linux_epoll_ctl(0, EPOLL_CTL_ADD, -2000, 0) == -9);
    int epfd = linux_epoll_create1(0);
    assert(epfd >= 0);
    epoll_event_t ev = {EPOLLIN, 1};
    assert(linux_epoll_ctl(epfd, EPOLL_CTL_ADD, -2000, &ev) == 0);
    assert(linux_epoll_ctl(epfd, EPOLL_CTL_ADD, -2000, &ev) == -17);
    assert(linux_epoll_ctl(epfd, EPOLL_CTL_DEL, -2001, 0) == -2);
    assert(linux_epoll_ctl(epfd, 99, -2000, &ev) == -22);
    epoll_event_t out[4];
    assert(linux_epoll_wait(99, out, 4, 0) == -9);
    assert(linux_epoll_wait(epfd, 0, 4, 0) == -22);
    assert(linux_epoll_wait(epfd, out, 0, 0) == -22);
    return 0;
}
''', [], stub_gfx=True)

    def test_maxinstances_limit(self):
        run_c(r'''
#include <assert.h>
#include "linux_epoll.h"
''' + EPOLL_STUBS + r'''
#include "linux_epoll.c"
int main(void){
    linux_epoll_reset();
    int count = 0;
    for (int i = 0; i < LINUX_EPOLL_MAX_INSTANCES + 1; i++) {
        int epfd = linux_epoll_create1(0);
        if (epfd >= 0) count++;
        else assert(epfd == -9);
    }
    assert(count == LINUX_EPOLL_MAX_INSTANCES);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()