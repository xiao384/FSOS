import unittest
from test_gui_framework import run_c


UNIX_STUBS = r'''
#include <stdarg.h>
void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }
void linux_epoll_notify_ready(int fd, uint32_t events) { (void)fd; (void)events; }  /* T5.2 */
'''


class TestLinuxUnixFdPassing(unittest.TestCase):
    def test_sendmsg_recvmsg_data(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "linux_unix.h"
''' + UNIX_STUBS + r'''
#include "linux_unix.c"
int main(void){
    linux_unix_reset();
    int fds[2];
    assert(linux_unix_socketpair(fds) == 0);
    const char* msg = "hello fd";
    int sent = linux_unix_sendmsg(fds[0], msg, 9, 0, 0, 0);
    assert(sent == 9);
    char buf[16];
    memset(buf, 0, 16);
    int recvd = linux_unix_recvmsg(fds[1], buf, 16, 0, 0, 0);
    assert(recvd == 9);
    assert(memcmp(buf, "hello fd", 8) == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_sendmsg_with_fds(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "linux_unix.h"
''' + UNIX_STUBS + r'''
#include "linux_unix.c"
int main(void){
    linux_unix_reset();
    int fds[2];
    assert(linux_unix_socketpair(fds) == 0);
    int pass_fds[3] = {5, 7, 9};
    int sent = linux_unix_sendmsg(fds[0], "X", 1, pass_fds, 3, 0);
    assert(sent == 1);
    char buf[16];
    int out_fds[LINUX_UNIX_MAX_FDS];
    int out_fd_count = 0;
    int recvd = linux_unix_recvmsg(fds[1], buf, 16, out_fds, &out_fd_count, 0);
    assert(recvd == 1);
    assert(buf[0] == 'X');
    assert(out_fd_count == 3);
    assert(out_fds[0] == 5 && out_fds[1] == 7 && out_fds[2] == 9);
    return 0;
}
''', [], stub_gfx=True)

    def test_recvmsg_no_fds(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "linux_unix.h"
''' + UNIX_STUBS + r'''
#include "linux_unix.c"
int main(void){
    linux_unix_reset();
    int fds[2];
    assert(linux_unix_socketpair(fds) == 0);
    int sent = linux_unix_sendmsg(fds[0], "Y", 1, 0, 0, 0);
    assert(sent == 1);
    char buf[16];
    int out_fd_count = -1;
    int recvd = linux_unix_recvmsg(fds[1], buf, 16, 0, &out_fd_count, 0);
    assert(recvd == 1);
    assert(out_fd_count == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_sendmsg_epipe(self):
        run_c(r'''
#include <assert.h>
#include "linux_unix.h"
''' + UNIX_STUBS + r'''
#include "linux_unix.c"
int main(void){
    linux_unix_reset();
    int fds[2];
    assert(linux_unix_socketpair(fds) == 0);
    linux_unix_close(fds[1]);
    int rc = linux_unix_sendmsg(fds[0], "Z", 1, 0, 0, 0);
    assert(rc == -32);
    return 0;
}
''', [], stub_gfx=True)

    def test_recvmsg_eof(self):
        run_c(r'''
#include <assert.h>
#include "linux_unix.h"
''' + UNIX_STUBS + r'''
#include "linux_unix.c"
int main(void){
    linux_unix_reset();
    int fds[2];
    assert(linux_unix_socketpair(fds) == 0);
    linux_unix_close(fds[0]);
    char buf[16];
    int rc = linux_unix_recvmsg(fds[1], buf, 16, 0, 0, 0);
    assert(rc == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_sendmsg_eagain_empty(self):
        run_c(r'''
#include <assert.h>
#include "linux_unix.h"
''' + UNIX_STUBS + r'''
#include "linux_unix.c"
int main(void){
    linux_unix_reset();
    int fds[2];
    assert(linux_unix_socketpair(fds) == 0);
    char buf[16];
    int rc = linux_unix_recvmsg(fds[1], buf, 16, 0, 0, 0);
    assert(rc == -11);
    return 0;
}
''', [], stub_gfx=True)

    def test_multiple_fd_batches(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "linux_unix.h"
''' + UNIX_STUBS + r'''
#include "linux_unix.c"
int main(void){
    linux_unix_reset();
    int fds[2];
    assert(linux_unix_socketpair(fds) == 0);
    int fds1[2] = {1, 2};
    int fds2[2] = {3, 4};
    linux_unix_sendmsg(fds[0], "A", 1, fds1, 2, 0);
    linux_unix_sendmsg(fds[0], "B", 1, fds2, 2, 0);
    char buf[16];
    int out_fds[LINUX_UNIX_MAX_FDS];
    int out_fd_count = 0;
    linux_unix_recvmsg(fds[1], buf, 16, out_fds, &out_fd_count, 0);
    assert(out_fd_count == 4);
    assert(out_fds[0] == 1 && out_fds[1] == 2 && out_fds[2] == 3 && out_fds[3] == 4);
    out_fd_count = -1;
    linux_unix_recvmsg(fds[1], buf, 16, out_fds, &out_fd_count, 0);
    assert(out_fd_count == 0);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()