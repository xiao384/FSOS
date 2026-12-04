import unittest
from test_gui_framework import run_c


GFX_STUBS = r'''
int gfx_width(void) { return 1024; }
int gfx_height(void) { return 768; }
static unsigned char g_gfx_buf[256];
void* kmalloc(size_t sz) { (void)sz; return g_gfx_buf; }
void kfree(void* p) { (void)p; }
'''


class TestLinuxGfx(unittest.TestCase):
    def test_gfx_available(self):
        run_c(r'''
#include <assert.h>
#include "linux_gfx.h"
int main(void){
    assert(linux_gfx_available() == 1);
    return 0;
}
''' + GFX_STUBS, ['kernel/core/linux_gfx.c'], stub_gfx=True)

    def test_create_surface(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include "linux_gfx.h"
int main(void){
    void* s = 0;
    int rc = linux_gfx_create_surface(100, 100, &s);
    assert(rc == 0);
    assert(s != 0);

    rc = linux_gfx_create_surface(0, 100, &s);
    assert(rc == -22);

    rc = linux_gfx_create_surface(100, 0, &s);
    assert(rc == -22);

    rc = linux_gfx_create_surface(-1, 100, &s);
    assert(rc == -22);

    rc = linux_gfx_create_surface(100, 100, 0);
    assert(rc == -22);

    rc = linux_gfx_create_surface(2000, 2000, &s);
    assert(rc == -22);

    rc = linux_gfx_create_surface(2048, 100, &s);
    assert(rc == -22);

    linux_gfx_destroy(s);
    return 0;
}
''' + GFX_STUBS, ['kernel/core/linux_gfx.c'], stub_gfx=True)

    def test_present_no_crash(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "linux_gfx.h"
int main(void){
    void* s = 0;
    int rc = linux_gfx_create_surface(10, 10, &s);
    assert(rc == 0);

    uint8_t pixels[10 * 10 * 4];
    memset(pixels, 128, sizeof(pixels));
    linux_gfx_present(s, pixels, 10, 10);
    linux_gfx_present(0, pixels, 10, 10);
    linux_gfx_present(s, 0, 10, 10);
    linux_gfx_destroy(s);
    return 0;
}
''' + GFX_STUBS, ['kernel/core/linux_gfx.c'], stub_gfx=True)

    def test_caps_p4_set(self):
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
    g_probe_out.sockets = 1; g_probe_out.gfx = 1; g_probe_out.mem_ok = 0;
    g_probe_out.mem_budget = 0;

    linux_caps_t c;
    linux_caps_get(&c);
    assert(c.interp == 1 && c.threads == 1 && c.futex == 1);
    assert(c.sockets == 1 && c.gfx == 1 && c.mem_ok == 0);

    assert(linux_caps_first_missing(&c) == LINUX_CAP_MEM);

    fprintf(stderr,"P4: gfx=%d -> first_missing=%d (MEM=%d)\n",
            c.gfx,(int)linux_caps_first_missing(&c),(int)LINUX_CAP_MEM);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()