"""P0.5 终端端口 1：归属 / 焦点迁移 / 队列仲裁测试。"""
import shutil
import unittest

from test_gui_framework import run_c

PRELUDE = r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#define PORT_HOST_TEST
#include "port.h"
#include "port.c"
static port_principal_t mk(int kind, int sid, int pid, int session) {
    port_principal_t p;
    p.kind = (port_principal_kind_t)kind; p.sid = sid; p.pid = pid; p.session = session;
    return p;
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestPortTerminal(unittest.TestCase):

    def test_port1_immutable_owner(self):
        run_c(PRELUDE + r'''
int main(void){
    port_reset(); port_init();
    port_principal_t k = mk(PORT_PRINCIPAL_KERNEL, 0, 0, 0);
    port_principal_t proc = mk(PORT_PRINCIPAL_PROCESS, 0, 8, 0);
    assert(port_ctrl_register(1, &k, 0) == PORT_EPERM);
    assert(port_ctrl_unregister(1) == PORT_EPERM);
    assert(port_authorize(&proc, 1, 0) == PORT_EACCES);
    assert(port_authorize(&k, 1, 0) == 0);
    assert(port_tty_focus() == PORT_SESSION_RECOVERY_CONSOLE);
    assert(port_tty_set_focus(7) == 0);
    assert(port_tty_focus() == 7);
    assert(port_tty_ready() == 0);
    assert(port_tty_session_closed(7) == 0);
    assert(port_tty_focus() == PORT_SESSION_RECOVERY_CONSOLE);
    return 0;
}
''', [], stub_gfx=True)

    def test_owner_migration(self):
        run_c(PRELUDE + r'''
int main(void){
    port_reset(); port_init();
    assert(port_tty_set_focus(7) == 0);
    assert(port_tty_owner() == 7);
    assert(port_tty_set_focus(8) == 0);
    assert(port_tty_owner() == 8);
    char msg[2] = "x";
    port_principal_t old = mk(PORT_PRINCIPAL_PROCESS, 0, 70, 7);
    assert(port_send(1, &old, msg, 1) == PORT_EACCES);   /* 旧会话被拒 */
    port_principal_t nw = mk(PORT_PRINCIPAL_PROCESS, 0, 80, 8);
    assert(port_send(1, &nw, msg, 1) == 1);              /* 新会话可发 */
    return 0;
}
''', [], stub_gfx=True)

    def test_priority_and_reserve(self):
        run_c(PRELUDE + r'''
int main(void){
    port_reset(); port_init();
    assert(port_tty_set_focus(7) == 0);
    port_principal_t term = mk(PORT_PRINCIPAL_KERNEL, SID_TERMINAL, 0, 0);
    port_principal_t nrm = mk(PORT_PRINCIPAL_PROCESS, 0, 80, 7);
    char m[2] = "A";
    for (int i = 0; i < PORT_MSG_NORMAL_MAX; i++)
        assert(port_send(1, &nrm, m, 1) == 1);
    assert(port_send(1, &nrm, m, 1) == PORT_ENOBUFS);    /* 普通上限 8 */
    assert(port_send(1, &term, m, 1) == 1);              /* TERMINAL 仍可投 */
    assert(port_poll(1) == PORT_MSG_NORMAL_MAX + 1);     /* 只读不消费 */
    char buf[2];
    for (int i = 0; i < PORT_MSG_NORMAL_MAX + 1; i++)
        assert(port_recv(1, buf, 2) == 1);
    assert(port_recv(1, buf, 2) == -11);                 /* EAGAIN */
    return 0;
}
''', [], stub_gfx=True)

    def test_len_limit(self):
        run_c(PRELUDE + r'''
int main(void){
    port_reset(); port_init();
    port_principal_t term = mk(PORT_PRINCIPAL_KERNEL, SID_TERMINAL, 0, 0);
    char big[PORT_MSG_MAX_LEN + 1];
    for (int i = 0; i < (int)sizeof(big); i++) big[i] = 'x';
    assert(port_send(1, &term, big, PORT_MSG_MAX_LEN + 1) == PORT_EMSGSIZE);
    assert(port_send(1, &term, big, PORT_MSG_MAX_LEN) == PORT_MSG_MAX_LEN);
    char buf[PORT_MSG_MAX_LEN];
    assert(port_recv(1, buf, PORT_MSG_MAX_LEN) == PORT_MSG_MAX_LEN);
    return 0;
}
''', [], stub_gfx=True)

    def test_session_closed_clears_queue(self):
        run_c(PRELUDE + r'''
int main(void){
    port_reset(); port_init();
    assert(port_tty_set_focus(7) == 0);
    port_principal_t term = mk(PORT_PRINCIPAL_KERNEL, SID_TERMINAL, 0, 0);
    char m[2] = "A";
    assert(port_send(1, &term, m, 1) == 1);
    assert(port_tty_ready() == 1);
    assert(port_tty_session_closed(7) == 0);             /* 当前前台关闭 */
    assert(port_tty_ready() == 0);                       /* 队列被清空 */
    assert(port_tty_focus() == PORT_SESSION_RECOVERY_CONSOLE);
    /* 非当前会话关闭为 no-op */
    assert(port_tty_set_focus(9) == 0);
    assert(port_tty_session_closed(10) == 0);
    assert(port_tty_focus() == 9);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()