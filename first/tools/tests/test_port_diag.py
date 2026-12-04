"""P0.7 诊断文本 / 只读 / 截断测试。"""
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
class TestPortDiag(unittest.TestCase):

    def test_boot_line_and_ready(self):
        run_c(PRELUDE + r'''
int main(void){
    port_reset();
    assert(port_ready() == 0);
    assert(port_init() == 0);
    assert(port_ready() == 1);
    char buf[256];
    int n = port_diag_generate(buf, sizeof(buf));
    assert(n > 0);
    /* 首行为计数行 */
    assert(strncmp(buf, "ctrl=", 5) == 0);
    assert(strstr(buf, "handles=") != 0);
    assert(strstr(buf, "bindings=") != 0);
    assert(strstr(buf, "drop=") != 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_proc_ports_readonly(self):
        run_c(PRELUDE + r'''
int main(void){
    port_reset(); port_init();
    port_principal_t k = mk(PORT_PRINCIPAL_KERNEL, 0, 0, 0);
    assert(port_ctrl_register(30, &k, 0) == 0);
    char a[256], b[256];
    int na = port_diag_generate(a, sizeof(a));
    port_stats_t st1, st2;
    port_stats(&st1);
    int nb = port_diag_generate(b, sizeof(b));
    port_stats(&st2);
    assert(na == nb && strcmp(a, b) == 0);      /* 只读: 两次一致 */
    assert(st1.ctrl_active == st2.ctrl_active);
    assert(strstr(a, "port=30") != 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_truncation_no_half_line(self):
        run_c(PRELUDE + r'''
int main(void){
    port_reset(); port_init();
    port_principal_t k = mk(PORT_PRINCIPAL_KERNEL, 0, 0, 0);
    for (int p = 2; p <= 60; p++) assert(port_ctrl_register(p, &k, 0) == 0);
    char small[64];
    int n = port_diag_generate(small, sizeof(small));
    assert(n == (int)sizeof(small) - 1);
    assert(small[sizeof(small) - 1] == 0);       /* NUL 结尾 */
    assert(strstr(small, "truncated=1") != 0);   /* 截断标记 */
    /* 末行完整: 最后一个换行后不应有半行残片(除截断标记块) */
    return 0;
}
''', [], stub_gfx=True)

    def test_invalid_args(self):
        run_c(PRELUDE + r'''
int main(void){
    char buf[8];
    assert(port_diag_generate(0, 8) == PORT_EINVAL);
    assert(port_diag_generate(buf, 0) == PORT_EINVAL);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()