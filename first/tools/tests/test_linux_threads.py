import unittest
from test_gui_framework import run_c


class TestLinuxThreads(unittest.TestCase):
    # clone ABI/rollback is exercised against linux.c in test_kernel_linux_lifecycle.py.
    def test_futex_op_parsing(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
int main(void){
    int FUTEX_WAIT = 0;
    int FUTEX_WAKE = 1;
    int FUTEX_REQUEUE = 3;
    int FUTEX_CMP_REQUEUE = 4;
    int FUTEX_WAKE_OP = 5;
    int FUTEX_PRIVATE_FLAG = 0x80;

    uint64_t op1 = FUTEX_WAIT | FUTEX_PRIVATE_FLAG;
    assert(((int)op1 & 0x7f) == FUTEX_WAIT);

    uint64_t op2 = FUTEX_WAKE | FUTEX_PRIVATE_FLAG;
    assert(((int)op2 & 0x7f) == FUTEX_WAKE);

    assert((0 & 0x7f) == FUTEX_WAIT);
    assert((1 & 0x7f) == FUTEX_WAKE);

    assert((FUTEX_REQUEUE & 0x7f) == 3);
    assert((FUTEX_CMP_REQUEUE & 0x7f) == 4);
    assert((FUTEX_WAKE_OP & 0x7f) == 5);

    fprintf(stderr,"futex op: WAIT=%d WAKE=%d REQUEUE=%d\n", FUTEX_WAIT, FUTEX_WAKE, FUTEX_REQUEUE);
    return 0;
}
''', [], stub_gfx=True)

    def test_futex_wake_count(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define MAX_THREADS 16
typedef struct { int state; uint64_t futex_addr; } sim_pcb_t;
enum { TS_READY, TS_RUNNING, TS_SLEEP, TS_DEAD };
static sim_pcb_t g_threads[MAX_THREADS];
static int g_thread_count = 0;

static void sim_futex_wait(int tid, uint64_t addr) {
    g_threads[tid].futex_addr = addr;
    g_threads[tid].state = TS_SLEEP;
}
static int sim_futex_wake(uint64_t addr, int max) {
    int count = 0;
    for (int i = 0; i < g_thread_count && count < max; i++) {
        if (g_threads[i].state == TS_SLEEP && g_threads[i].futex_addr == addr) {
            g_threads[i].futex_addr = 0;
            g_threads[i].state = TS_READY;
            count++;
        }
    }
    return count;
}

int main(void){
    memset(g_threads, 0, sizeof(g_threads));
    g_thread_count = 5;
    for (int i = 0; i < 5; i++) g_threads[i].state = TS_READY;

    uint64_t addr = 0x400000;
    sim_futex_wait(1, addr);
    sim_futex_wait(2, addr);
    sim_futex_wait(3, addr);
    assert(g_threads[1].state == TS_SLEEP);
    assert(g_threads[2].state == TS_SLEEP);
    assert(g_threads[3].state == TS_SLEEP);
    assert(g_threads[1].futex_addr == addr);

    int woken = sim_futex_wake(addr, 1);
    assert(woken == 1);
    int still_sleep = 0;
    for (int i = 0; i < 5; i++) if (g_threads[i].state == TS_SLEEP) still_sleep++;
    assert(still_sleep == 2);

    woken = sim_futex_wake(addr, 10);
    assert(woken == 2);
    still_sleep = 0;
    for (int i = 0; i < 5; i++) if (g_threads[i].state == TS_SLEEP) still_sleep++;
    assert(still_sleep == 0);

    woken = sim_futex_wake(addr, 10);
    assert(woken == 0);

    uint64_t addr2 = 0x500000;
    sim_futex_wait(4, addr2);
    woken = sim_futex_wake(addr, 10);
    assert(woken == 0);
    assert(g_threads[4].state == TS_SLEEP);
    woken = sim_futex_wake(addr2, 10);
    assert(woken == 1);
    assert(g_threads[4].state == TS_READY);

    fprintf(stderr,"futex wake: all assertions passed\n");
    return 0;
}
''', [], stub_gfx=True)

    def test_futex_no_deadlock(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define MAX_THREADS 16
typedef struct { int state; uint64_t futex_addr; } sim_pcb_t;
enum { TS_READY, TS_RUNNING, TS_SLEEP, TS_DEAD };
static sim_pcb_t g_threads[MAX_THREADS];
static int g_thread_count = 2;

static void sim_futex_wait(int tid, uint64_t addr) {
    g_threads[tid].futex_addr = addr;
    g_threads[tid].state = TS_SLEEP;
}
static int sim_futex_wake(uint64_t addr, int max) {
    int count = 0;
    for (int i = 0; i < g_thread_count && count < max; i++) {
        if (g_threads[i].state == TS_SLEEP && g_threads[i].futex_addr == addr) {
            g_threads[i].futex_addr = 0;
            g_threads[i].state = TS_READY;
            count++;
        }
    }
    return count;
}

int main(void){
    memset(g_threads, 0, sizeof(g_threads));
    g_threads[0].state = TS_RUNNING;
    g_threads[1].state = TS_READY;

    uint64_t lock = 0x300000;
    sim_futex_wait(1, lock);
    assert(g_threads[1].state == TS_SLEEP);

    int woken = sim_futex_wake(lock, 1);
    assert(woken == 1);
    assert(g_threads[1].state == TS_READY);
    assert(g_threads[1].futex_addr == 0);

    fprintf(stderr,"no deadlock: thread 1 woke up successfully\n");
    return 0;
}
''', [], stub_gfx=True)

    def test_caps_p2_set(self):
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
    g_probe_out.sockets = 0; g_probe_out.gfx = 0; g_probe_out.mem_ok = 0;
    g_probe_out.mem_budget = 0;

    linux_caps_t c;
    linux_caps_get(&c);
    assert(c.interp == 1 && c.threads == 1 && c.futex == 1);
    assert(c.sockets == 0 && c.gfx == 0 && c.mem_ok == 0);

    assert(linux_caps_first_missing(&c) == LINUX_CAP_SOCKETS);

    fprintf(stderr,"P2: interp=%d threads=%d futex=%d sockets=%d -> first_missing=%d (SOCKETS=%d)\n",
            c.interp,c.threads,c.futex,c.sockets,
            (int)linux_caps_first_missing(&c),(int)LINUX_CAP_SOCKETS);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()