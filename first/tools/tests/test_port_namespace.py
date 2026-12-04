"""P0.2 端口句柄编码段排他性测试（5000..13191 与既有四段无交集）。"""
import shutil
import unittest

from test_gui_framework import run_c


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestPortNamespace(unittest.TestCase):

    def test_handle_encoding_exclusive(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include "port.h"
int main(void){
    assert(LINUX_FD_IS_PORT(-5001) == 1);
    assert(LINUX_FD_IS_PORT(-13191) == 1);
    assert(LINUX_FD_IS_PORT(-13192) == 0);
    assert(LINUX_FD_IS_PORT(-5000) == 0);
    assert(PORT_HANDLE_SLOT(-5001) == 0);
    assert(PORT_HANDLE_GEN(-5001) == 1);
    assert(PORT_HANDLE_SLOT(-13191) == 7);
    assert(PORT_HANDLE_GEN(-13191) == 1023);
    assert(PORT_HANDLE_MAKE(0, 1) == -5001);
    assert(PORT_HANDLE_MAKE(7, 1023) == -13191);
    return 0;
}
''', [], stub_gfx=True)

    def test_base_macros_unchanged(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include "port.h"
int main(void){
    /* 既有四段基址不得被本批次修改 */
    assert(LINUX_FD_PIPE_BASE == 1000);
    assert(LINUX_FD_PORT_BASE == 5000);
    assert(PORT_HANDLE_SLOT_MAX == 8);
    assert(PORT_HANDLE_GEN_MAX == 1023);
    assert(PORT_HANDLE_STRIDE == 1024);
    /* 5000 段与 1000 段无交集: 5000 > 1000 + 4*2 */
    assert(LINUX_FD_PORT_BASE > LINUX_FD_PIPE_BASE + LINUX_PIPE_MAX * 2);
    return 0;
}
''', [], stub_gfx=True)

    def test_classify_constants(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include "port.h"
int main(void){
    assert(PORT_CLASS_RESERVED == 0);
    assert(PORT_CLASS_CONTROL == 1);
    assert(PORT_CLASS_NETWORK == 2);
    assert(PORT_CONTROL_MAX == 100);
    assert(SID_TERMINAL == 1);
    assert(PORT_SESSION_RECOVERY_CONSOLE == -100);
    return 0;
}
''', [], stub_gfx=True)

    def test_classify_ranges(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "port.h"
#include "port.c"
int main(void){
    assert(port_classify(0) == PORT_CLASS_RESERVED);
    assert(port_classify(1) == PORT_CLASS_CONTROL);
    assert(port_classify(100) == PORT_CLASS_CONTROL);
    assert(port_classify(101) == PORT_CLASS_NETWORK);
    assert(port_classify(65535) == PORT_CLASS_NETWORK);
    assert(port_classify(65536) == PORT_CLASS_INVALID);
    assert(port_classify(-1) == PORT_CLASS_INVALID);
    assert(strcmp(port_class_name(PORT_CLASS_CONTROL), "control") == 0);
    assert(strcmp(port_class_name(PORT_CLASS_NETWORK), "network") == 0);
    assert(strcmp(port_class_name(PORT_CLASS_RESERVED), "reserved") == 0);
    assert(strcmp(port_class_name(PORT_CLASS_INVALID), "invalid") == 0);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()