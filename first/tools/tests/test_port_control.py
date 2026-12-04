"""P0.4 控制端口注册表 / ACL / 状态机 / 配额测试。"""
import shutil
import unittest

from test_gui_framework import run_c

PRELUDE = r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "port.h"
#include "port.c"
static port_principal_t mk(int kind, int sid, int pid) {
    port_principal_t p;
    p.kind = (port_principal_kind_t)kind; p.sid = sid; p.pid = pid; p.session = 0;
    return p;
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestPortControl(unittest.TestCase):

    def test_class_mismatch(self):
        run_c(PRELUDE + r'''
int main(void){
    port_principal_t k = mk(PORT_PRINCIPAL_KERNEL, 0, 0);
    assert(port_ctrl_register(101, &k, 0) == PORT_EPROTOTYPE);  /* NETWORK 非 CONTROL */
    assert(port_ctrl_register(65536, &k, 0) == PORT_EPROTOTYPE);
    assert(port_ctrl_register(0, &k, 0) == PORT_EPROTOTYPE);
    return 0;
}
''', [], stub_gfx=True)

    def test_acl_and_role_decoupled(self):
        run_c(PRELUDE + r'''
int main(void){
    port_reset(); port_init();
    port_principal_t k = mk(PORT_PRINCIPAL_KERNEL, 0, 0);
    port_principal_t svc = mk(PORT_PRINCIPAL_SERVICE, 7, 0);
    port_principal_t proc = mk(PORT_PRINCIPAL_PROCESS, 0, 8);
    port_principal_t other = mk(PORT_PRINCIPAL_PROCESS, 0, 9);
    assert(port_ctrl_register(1, &k, 0) == PORT_EPERM);       /* 端口 1 不可变 */
    assert(port_ctrl_register(30, &proc, 0) == PORT_EACCES);  /* PROCESS 不可注册 */
    assert(port_ctrl_register(30, &svc, 0) == 0);             /* SERVICE 可注册 */
    assert(port_authorize(&svc, 30, 0) == 0);                 /* owner 可访问 */
    assert(port_authorize(&other, 30, 0) == PORT_EACCES);     /* 非 owner 拒绝 */
    assert(port_authorize(&k, 30, 0) == 0);                   /* 内核直通 */
    assert(port_ctrl_unregister(30) == 0);
    assert(port_ctrl_find(30) == PORT_ENOENT);
    assert(port_ctrl_unregister(1) == PORT_EPERM);
    return 0;
}
''', [], stub_gfx=True)

    def test_quota_limit(self):
        run_c(PRELUDE + r'''
int main(void){
    port_reset(); port_init();
    port_principal_t k = mk(PORT_PRINCIPAL_KERNEL, 0, 0);
    for (int p = 2; p <= 100; p++) assert(port_ctrl_register(p, &k, 0) == 0);
    assert(port_ctrl_count() == 99);                          /* 2..100 共 99 个 */
    assert(port_quota_check(0) == 0);
    /* 已占用端口再次注册 -> EADDRINUSE，且失败后 count 不变 */
    assert(port_ctrl_register(2, &k, 0) == PORT_EADDRINUSE);
    assert(port_ctrl_count() == 99);
    return 0;
}
''', [], stub_gfx=True)

    def test_state_machine_validity(self):
        run_c(PRELUDE + r'''
int main(void){
    port_reset(); port_init();
    port_principal_t k = mk(PORT_PRINCIPAL_KERNEL, 0, 0);
    assert(port_ctrl_register(40, &k, 0) == 0);
    int st = -1;
    assert(port_ctrl_state(40, &st) == 0 && st == PORT_CTRL_REGISTERED);
    assert(port_ctrl_suspend(40) == PORT_EINVAL);             /* 仅 ACTIVE 可挂起 */
    assert(port_state_valid(PORT_CLASS_CONTROL, PORT_CTRL_ACTIVE) == 1);
    assert(port_state_valid(PORT_CLASS_NETWORK, PORT_CTRL_ACTIVE) == 0);
    assert(port_state_valid(PORT_CLASS_NETWORK, PORT_NET_LISTENING) == 1);
    return 0;
}
''', [], stub_gfx=True)

    def test_audit_records_deny(self):
        run_c(PRELUDE + r'''
int main(void){
    port_reset(); port_init();
    port_principal_t svc = mk(PORT_PRINCIPAL_SERVICE, 7, 0);
    port_principal_t other = mk(PORT_PRINCIPAL_PROCESS, 0, 9);
    assert(port_ctrl_register(30, &svc, 0) == 0);
    uint64_t stats[4] = {0};
    assert(port_stats_get(stats, 4) == 0);
    uint64_t before = stats[2];                               /* deny_count */
    assert(port_authorize(&other, 30, 0) == PORT_EACCES);
    assert(port_stats_get(stats, 4) == 0);
    assert(stats[2] == before + 1);                           /* 拒绝被审计 */
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()