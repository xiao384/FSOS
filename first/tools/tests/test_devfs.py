import unittest
from pathlib import Path
from test_gui_framework import run_c


DEV_STUBS = r'''
#include <stdarg.h>
#include <stdint.h>
void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }
''' + Path(__file__).with_name('random_hardware_stubs.inc').read_text()


class TestDevfs(unittest.TestCase):
    def test_urandom_uses_hardware_adapter(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "devfs.h"
''' + DEV_STUBS + r'''
#include "devfs.c"
int main(void){
    devfs_reset();
    devfs_init();
    int idx = devfs_find("/dev/urandom");
    assert(idx >= 0);
    unsigned char buf[4096];
    int n = devfs_read(idx, buf, sizeof(buf));
    assert(n == 4096);
    int same = 1;
    for (int i = 1; i < n; i++) if (buf[i] != buf[0]) { same = 0; break; }
    assert(!same);
    assert(test_rng_successes == 512 && test_rng_sources == 1);
    return 0;
}
''', [], stub_gfx=True)

    def test_urandom_two_reads_differ(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "devfs.h"
''' + DEV_STUBS + r'''
#include "devfs.c"
int main(void){
    devfs_reset();
    devfs_init();
    int idx = devfs_find("/dev/urandom");
    unsigned char a[32], b[32];
    devfs_read(idx, a, 32);
    devfs_read(idx, b, 32);
    assert(memcmp(a, b, 32) != 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_null_and_zero(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "devfs.h"
''' + DEV_STUBS + r'''
#include "devfs.c"
int main(void){
    devfs_reset();
    devfs_init();
    int nul = devfs_find("/dev/null");
    int zer = devfs_find("/dev/zero");
    assert(nul >= 0 && zer >= 0);
    char buf[64];
    assert(devfs_read(nul, buf, 64) == 0);
    assert(devfs_write(nul, "hello", 5) == 5);
    memset(buf, 0xFF, 64);
    assert(devfs_read(zer, buf, 64) == 64);
    for (int i = 0; i < 64; i++) assert(buf[i] == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_ptmx_allocation(self):
        run_c(r'''
#include <assert.h>
#include "devfs.h"
''' + DEV_STUBS + r'''
#include "devfs.c"
int main(void){
    devfs_reset();
    devfs_init();
    assert(devfs_find("/dev/ptmx") >= 0);
    for (int i = 0; i < DEVFS_MAX_PTS; i++) {
        int p = devfs_alloc_ptmx();
        assert(p == i);
    }
    assert(devfs_alloc_ptmx() == -28);
    return 0;
}
''', [], stub_gfx=True)

    def test_register_and_unknown(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "devfs.h"
''' + DEV_STUBS + r'''
static int my_read(void* buf, int len, void* priv) {
    (void)priv; if (len < 0) return 0;
    memset(buf, 'A', (size_t)len); return len;
}
#include "devfs.c"
int main(void){
    devfs_reset();
    devfs_init();
    assert(devfs_is_dev_path("/dev/urandom") == 1);
    assert(devfs_is_dev_path("/proc/cpuinfo") == 0);
    int idx = devfs_register("/dev/mytest", my_read, 0, 0);
    assert(idx >= 0);
    char buf[8];
    assert(devfs_read(idx, buf, 8) == 8);
    assert(buf[0] == 'A');
    assert(devfs_find("/dev/nonexistent") == -1);
    assert(devfs_read(99, buf, 8) == -9);
    return 0;
}
''', [], stub_gfx=True)

    def test_legacy_seed_does_not_replace_hardware_entropy(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "devfs.h"
''' + DEV_STUBS + r'''
#include "devfs.c"
int main(void){
    unsigned char a[32], b[32];
    devfs_set_random_seed(12345);
    devfs_random_bytes(a, 32);
    devfs_set_random_seed(12345);
    devfs_random_bytes(b, 32);
    assert(memcmp(a, b, 32) != 0);
    test_rng_features = 0;
    devfs_set_random_seed(12345);
    devfs_add_entropy(12345);
    assert(devfs_random_bytes(a, 32) == -38);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()
