#!/usr/bin/env python3
"""test_driver_state.py - K0-T7 驱动四态与故障隔离契约。"""
import pathlib
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]
PROCFS_C = (ROOT / "kernel/core/procfs.c").read_text(encoding="utf-8")


def extract(source, signature):
    start = source.index(signature)
    opening = source.index("{", start)
    depth, end = 1, opening + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


HARNESS = r'''
#include <assert.h>
#include <string.h>
#include <stdint.h>
#define DRV_HOST_TEST 1
#define DRV_TEST_FAIL 1
#include "kernel/drivers/driver.c"

static uint32_t g_ticks = 1;
static int g_ata_rc = 0;
uint32_t get_ticks(void) { return g_ticks++; }
void vga_init(void) {}
void kb_init(void) {}
void mouse_init(void) {}
int ata_probe(void) { return g_ata_rc; }
int net_e1000_init(void) { return 0; }
void idt_init(void) {}
void pic_init(void) {}
void pit_init(uint32_t hz) { (void)hz; }
int lapic_init(void) { return 0; }
'''


class DriverStateTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_all_ready_and_stable_order(self):
        self.check(r'''
drv_init_all();
int n = drv_count();
assert(n == 11);   /* 10 内置(含 lapic 探测) + DRV_TEST_FAIL 注入项 */
const char* first[16];
for (int i = 0; i < n; i++) {
    driver_t* d = drv_get(i);
    if (strcmp(d->name, "testfail") == 0) {
        assert(d->state == DRV_STATE_FAILED && d->err == -5);
        first[i] = d->name;
        continue;
    }
    assert(d && d->state == DRV_STATE_READY && d->status == 1 && d->err == 0);
    assert(d->init_ms == 1);
    first[i] = d->name;
}
for (int i = 0; i < n; i++) assert(strcmp(drv_get(i)->name, first[i]) == 0);
assert(strcmp(drv_state_str(DRV_STATE_READY), "ready") == 0);
assert(strcmp(drv_state_str(DRV_STATE_TIMEOUT), "timeout") == 0);
''')

    def test_failure_isolated_and_continues(self):
        self.check(r'''
g_ata_rc = -5;
drv_init_all();
assert(drv_state("ata") == DRV_STATE_FAILED);
assert(drv_last_error("ata") == -5);
assert(drv_find("ata")->status == -1);
assert(drv_state("serial") == DRV_STATE_READY);
assert(drv_state("e1000") == DRV_STATE_READY);
assert(drv_count() == 11);
''')

    def test_legacy_status_semantics(self):
        self.check(r'''
assert(strcmp(drv_status_str(1), "active") == 0);
assert(strcmp(drv_status_str(-1), "failed") == 0);
assert(strcmp(drv_status_str(0), "unloaded") == 0);
drv_init_all();
assert(drv_find("vga")->status == 1);
''')

    def test_diag_callback_order(self):
        self.check(r'''
drv_init_all();
static char names[16][16]; static int count;
void cb(const driver_t* d, void* arg) { (void)arg; strcpy(names[count++], d->name); }
drv_diag(cb, 0);
assert(count == drv_count());
for (int i = 0; i < count; i++) assert(strcmp(names[i], drv_get(i)->name) == 0);
''')

    def test_injected_failure_registered_only_in_test_build(self):
        self.check(r'''
drv_init_all();
driver_t* injected = drv_find("testfail");
assert(injected != 0);
assert(injected->state == DRV_STATE_FAILED && injected->err == -5);
assert(drv_find("vga")->state == DRV_STATE_READY);
''')

    def test_procfs_drivers_route(self):
        self.assertIn('if (strcmp(p, "drivers") == 0)', PROCFS_C)
        self.assertIn("drv_state_str", PROCFS_C)


if __name__ == "__main__":
    unittest.main()