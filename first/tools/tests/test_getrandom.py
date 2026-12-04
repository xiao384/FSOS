import unittest
from pathlib import Path
from test_gui_framework import run_c


GETRANDOM_STUBS = r'''
#include <stdarg.h>
#include <stdint.h>
void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }
''' + Path(__file__).with_name('random_hardware_stubs.inc').read_text()


class TestGetrandom(unittest.TestCase):
    def test_getrandom_32_bytes(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "devfs.h"
''' + GETRANDOM_STUBS + r'''
#include "devfs.c"
int main(void){
    unsigned char buf[32];
    memset(buf, 0, 32);
    int n = devfs_getrandom(buf, 32, 0);
    assert(n == 32);
    int nz = 0;
    for (int i = 0; i < 32; i++) if (buf[i]) nz++;
    assert(nz > 8);
    return 0;
}
''', [], stub_gfx=True)

    def test_getrandom_edge_cases(self):
        run_c(r'''
#include <assert.h>
#include "devfs.h"
''' + GETRANDOM_STUBS + r'''
#include "devfs.c"
int main(void){
    unsigned char buf[16];
    assert(devfs_getrandom(buf, 0, 0) == 0);
    assert(devfs_getrandom(buf, -1, 0) == -22);
    assert(devfs_getrandom(0, 16, 0) == -14);
    assert(devfs_getrandom(buf, 16, 1) == 16);
    return 0;
}
''', [], stub_gfx=True)

    def test_getrandom_large_transfer_preserves_hardware_words(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "devfs.h"
''' + GETRANDOM_STUBS + r'''
#include "devfs.c"
int main(void){
    static unsigned char buf[1 << 20];
    int n = devfs_getrandom(buf, (int)sizeof(buf), 0);
    assert(n == (1 << 20));
    assert(test_rng_successes == sizeof(buf) / 8);
    for (unsigned i = 0; i < sizeof(buf) / 8; i++) {
        uint64_t got; memcpy(&got, buf + i * 8, 8);
        assert(got == 0x8877665544332211ULL + i);
    }
    return 0;
}
''', [], stub_gfx=True)

    def test_getrandom_matches_urandom(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "devfs.h"
''' + GETRANDOM_STUBS + r'''
#include "devfs.c"
int main(void){
    devfs_reset();
    devfs_init();
    int idx = devfs_find("/dev/urandom");
    unsigned char a[64], b[64];
    devfs_read(idx, a, 64);
    devfs_getrandom(b, 64, 0);
    /* 两个独立序列均非零且不同 */
    int za = 0, zb = 0;
    for (int i = 0; i < 64; i++) { if (a[i]) za++; if (b[i]) zb++; }
    assert(za > 16 && zb > 16);
    assert(memcmp(a, b, 64) != 0);
    return 0;
}
''', [], stub_gfx=True)


    def test_missing_or_exhausted_hardware_never_falls_back(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "devfs.h"
''' + GETRANDOM_STUBS + r'''
#include "devfs.c"
int main(void){
    unsigned char b[17]; memset(b, 0xA5, sizeof(b));
    test_rng_features = 0;
    devfs_set_random_seed(12345); devfs_add_entropy(999);
    assert(devfs_getrandom(b, sizeof(b), 0) == -38);
    assert(test_rng_calls == 0 && b[0] == 0xA5);
    test_rng_features = 3; test_rng_limit = 0;
    assert(devfs_getrandom(b, sizeof(b), 1) == -11);
    assert(test_rng_calls == 2 * DEVFS_RNG_RETRIES);
    assert(b[0] == 0xA5 && b[16] == 0xA5);
    test_rng_limit = 1;
    assert(devfs_getrandom(b, sizeof(b), 0) == 8);
    assert(b[8] == 0xA5 && b[16] == 0xA5);
    return 0;
}
''', [], stub_gfx=True)

    def test_feature_gating_retry_and_buffer_bounds(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "devfs.h"
''' + GETRANDOM_STUBS + r'''
#include "devfs.c"
int main(void){
    unsigned char b[18]; memset(b, 0xA5, sizeof(b));
    test_rng_features = 2; test_rng_failures = 3;
    assert(devfs_getrandom(b + 1, 15, 0) == 15);
    assert(test_rng_calls == 5 && test_rng_sources == 2);
    assert(b[0] == 0xA5 && b[16] == 0xA5 && b[17] == 0xA5);
    assert(b[1] == 0x11 && b[8] == 0x88 && b[9] == 0x12);
    assert(devfs_getrandom(b, 1, 8) == -22);
    assert(devfs_getrandom(b, 1, 6) == -22);
    assert(devfs_getrandom(b, 1, 4) == 1);
    assert(devfs_getrandom(0, 0, 0) == 0);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()
