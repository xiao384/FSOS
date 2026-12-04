import unittest
from test_gui_framework import run_c


class TestLinuxCaps(unittest.TestCase):
    def test_caps_defaults_and_first_missing(self):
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
    linux_caps_t c;

    g_probe_out.interp = 0; g_probe_out.threads = 0; g_probe_out.futex = 0;
    g_probe_out.sockets = 0; g_probe_out.gfx = 0; g_probe_out.mem_ok = 0;
    g_probe_out.mem_budget = 0;
    linux_caps_get(&c);
    fprintf(stderr,"P0: interp=%d threads=%d futex=%d sockets=%d gfx=%d mem_ok=%d budget=%llu\n",
            c.interp,c.threads,c.futex,c.sockets,c.gfx,c.mem_ok,(unsigned long long)c.mem_budget);
    assert(c.interp == 0 && c.threads == 0 && c.futex == 0);
    assert(c.sockets == 0 && c.gfx == 0 && c.mem_ok == 0);
    assert(c.mem_budget == ((uint64_t)256*1024*1024));
    assert(linux_caps_first_missing(&c) == LINUX_CAP_INTERP);

    g_probe_out.interp = 1;
    linux_caps_get(&c);
    assert(linux_caps_first_missing(&c) == LINUX_CAP_THREADS);

    g_probe_out.threads = 1;
    linux_caps_get(&c);
    assert(linux_caps_first_missing(&c) == LINUX_CAP_FUTEX);

    g_probe_out.futex = 1;
    linux_caps_get(&c);
    assert(linux_caps_first_missing(&c) == LINUX_CAP_SOCKETS);

    g_probe_out.sockets = 1;
    linux_caps_get(&c);
    assert(linux_caps_first_missing(&c) == LINUX_CAP_GFX);

    g_probe_out.gfx = 1;
    linux_caps_get(&c);
    assert(linux_caps_first_missing(&c) == LINUX_CAP_MEM);

    g_probe_out.mem_ok = 1;
    linux_caps_get(&c);
    assert(linux_caps_first_missing(&c) == LINUX_CAP_OK);

    linux_caps_t c2;
    linux_caps_get(&c2);
    assert(memcmp(&c, &c2, sizeof(c)) == 0);

    assert(linux_caps_first_missing(0) == LINUX_CAP_INTERP);
    linux_caps_get(0);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()