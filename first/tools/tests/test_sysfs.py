import unittest
from test_gui_framework import run_c


SYS_STUBS = r'''
#include <stdarg.h>
#include <stdint.h>
void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }
'''


class TestSysfs(unittest.TestCase):
    def test_online_format(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "sysfs.h"
''' + SYS_STUBS + r'''
#include "sysfs.c"
int main(void){
    sysfs_reset();
    sysfs_set_cpu_count(4);
    char buf[SYSFS_BUF_SIZE];
    int n = sysfs_generate("/sys/devices/system/cpu/online", buf, sizeof(buf));
    assert(n > 0);
    assert(strcmp(buf, "0-3\n") == 0);
    sysfs_set_cpu_count(1);
    sysfs_generate("/sys/devices/system/cpu/online", buf, sizeof(buf));
    assert(strcmp(buf, "0\n") == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_cpufreq(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "sysfs.h"
''' + SYS_STUBS + r'''
#include "sysfs.c"
int main(void){
    sysfs_reset();
    sysfs_set_cpu_count(2);
    sysfs_set_cpu_mhz(2000);
    char buf[SYSFS_BUF_SIZE];
    int n = sysfs_generate("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_cur_freq", buf, sizeof(buf));
    assert(n > 0);
    assert(strcmp(buf, "2000000\n") == 0);
    n = sysfs_generate("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq", buf, sizeof(buf));
    assert(n > 0);
    assert(strcmp(buf, "3000000\n") == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_topology(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "sysfs.h"
''' + SYS_STUBS + r'''
#include "sysfs.c"
int main(void){
    sysfs_reset();
    sysfs_set_cpu_count(4);
    char buf[SYSFS_BUF_SIZE];
    int n = sysfs_generate("/sys/devices/system/cpu/cpu2/topology/core_id", buf, sizeof(buf));
    assert(n > 0 && strcmp(buf, "2\n") == 0);
    n = sysfs_generate("/sys/devices/system/cpu/cpu2/topology/physical_package_id", buf, sizeof(buf));
    assert(n > 0 && strcmp(buf, "0\n") == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_invalid(self):
        run_c(r'''
#include <assert.h>
#include "sysfs.h"
''' + SYS_STUBS + r'''
#include "sysfs.c"
int main(void){
    sysfs_reset();
    sysfs_set_cpu_count(2);
    char buf[SYSFS_BUF_SIZE];
    assert(sysfs_generate("/sys/devices/system/cpu/cpu9/topology/core_id", buf, sizeof(buf)) == -2);
    assert(sysfs_generate("/proc/cpuinfo", buf, sizeof(buf)) == -2);
    assert(sysfs_is_sys_path("/sys/devices/system/cpu/online") == 1);
    assert(sysfs_is_sys_path("/proc/cpuinfo") == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_open_read(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "sysfs.h"
''' + SYS_STUBS + r'''
#include "sysfs.c"
int main(void){
    sysfs_reset();
    sysfs_set_cpu_count(8);
    int h = sysfs_open("/sys/devices/system/cpu/online");
    assert(h >= 0);
    char buf[64];
    int n = sysfs_read(h, buf, 63);
    assert(n > 0);
    buf[n] = 0;
    assert(strcmp(buf, "0-7\n") == 0);
    assert(sysfs_read(h, buf, 63) == 0);
    assert(sysfs_close(h) == 0);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()