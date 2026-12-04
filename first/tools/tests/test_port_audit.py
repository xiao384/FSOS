"""P0.6 审计环 / 统计快照 / 不变量测试。"""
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
class TestPortAudit(unittest.TestCase):

    def test_audit_never_off(self):
        run_c(PRELUDE + r'''
int main(void){
    port_reset(); port_init();
    port_audit_emit(PORT_EV_CREATE, 10, 0, 0);
    port_audit_emit(PORT_EV_FREE,   10, 0, 0);
    port_audit_emit(PORT_EV_BIND,   200, 0, 0);
    port_audit_emit(PORT_EV_LISTEN, 200, 0, 0);
    port_audit_emit(PORT_EV_CONNECT, 1, 0, 0);
    port_audit_emit(PORT_EV_ACCEPT, 1, 0, 0);
    port_audit_emit(PORT_EV_CLOSE,  1, 0, 0);
    port_audit_emit(PORT_EV_DENY,   30, 9, PORT_EACCES);
    port_audit_emit(PORT_EV_QUOTA,  2, 0, PORT_ENOSPC);
    port_audit_rec_t recs[16];
    int n = port_audit_snapshot(recs, 16);
    assert(n == 9);
    int seen[9] = {0};
    for (int i = 0; i < n; i++) seen[(int)recs[i].ev] = 1;
    for (int i = 0; i < 9; i++) assert(seen[i] == 1);
    assert(recs[7].result == PORT_EACCES);
    assert(port_audit_snapshot(recs, 0) == PORT_EINVAL);
    assert(port_audit_snapshot(0, 16) == PORT_EINVAL);
    return 0;
}
''', [], stub_gfx=True)

    def test_ring_overflow_keeps_latest(self):
        run_c(PRELUDE + r'''
int main(void){
    port_reset(); port_init();
    for (int i = 0; i < PORT_AUDIT_RING + 10; i++)
        port_audit_emit(PORT_EV_CREATE, 10, i, 0);
    port_audit_rec_t recs[PORT_AUDIT_RING];
    int n = port_audit_snapshot(recs, PORT_AUDIT_RING);
    assert(n == PORT_AUDIT_RING);
    assert(recs[n - 1].pid == PORT_AUDIT_RING + 9);   /* 最新在末尾 */
    return 0;
}
''', [], stub_gfx=True)

    def test_stats_and_invariants(self):
        run_c(PRELUDE + r'''
int main(void){
    port_reset(); port_init();
    port_principal_t k = mk(PORT_PRINCIPAL_KERNEL, 0, 0, 0);
    assert(port_ctrl_register(30, &k, 0) == 0);
    port_stats_t st;
    assert(port_stats(&st) == 0);
    assert(st.ctrl_orphan == 1);       /* REGISTERED 计 orphan */
    assert(port_invariant_endpoints() == 0);
    assert(port_invariant_handles() == 0);
    assert(port_invariant_bindings() == 0);
    assert(port_stats(0) == PORT_EINVAL);
    return 0;
}
''', [], stub_gfx=True)

    def test_record_has_no_payload(self):
        run_c(PRELUDE + r'''
int main(void){
    port_audit_rec_t r;
    memset(&r, 0, sizeof(r));
    assert(sizeof(r) <= 64);           /* 无 payload 缓冲 */
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()