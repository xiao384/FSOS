/* K0-T3~T10: include procfs.c 的宿主测试需要的新增依赖桩。 */
#include <stddef.h>
#include <stdint.h>
#include "pmm.h"
#include "paging.h"
#include "kheap.h"
#include "diag_perf.h"
#include "syslog.h"
#include "diag_syscall_stat.h"
#include "driver.h"

uint64_t pmm_total_frames(void) { return 65536; }
uint64_t pmm_free_frames(void) { return 60000; }
uint64_t paging_table_bytes(void) { return 8192; }
size_t kheap_used(void) { return 1024; }
uint64_t perf_read(int pid, perf_key_t key) { (void)pid; (void)key; return 0; }
int syslog_count(void) { return 0; }
int syslog_read(int idx, int* level, char* buf, int bufsz) {
    (void)idx; (void)level; (void)buf; (void)bufsz; return -1;
}
int syscall_stat_export(char* buf, int cap) { if (buf && cap > 0) buf[0] = 0; return 0; }
int drv_count(void) { return 0; }
driver_t* drv_get(int i) { (void)i; return 0; }
const char* drv_state_str(drv_state_t state) { (void)state; return "unknown"; }

size_t selftest_export(char* buf, size_t cap) {
    const char* s = "[selftest] name=memtopo status=ok reason=ok";
    size_t n = 0;
    while (s[n] && n + 1 < cap) { buf[n] = s[n]; n++; }
    buf[n] = 0;
    return n;
}
/* K1-T2/T4/T5: procfs 新增依赖 */
uint64_t mm_watermark_frames(void) { return 0; }
uint64_t mm_oom_count(void) { return 0; }
int sched_starve_pending(void) { return 0; }
uint32_t sched_longest_wait_ms(void) { return 0; }
int sched_sleep_drift(uint32_t* permille) { if (permille) *permille = 0; return -1; }
size_t trace_export(char* buf, size_t cap) { if (buf && cap) buf[0] = 0; return 0; }
/* K3-T3: /proc/kallsyms 依赖 */
uint64_t kptr_mask(uint64_t addr) { return addr; }
int kptr_restrict(void) { return 0; }
int kptr_privileged(void) { return 1; }
void paging_init(void) { }
uint64_t sched_tick_isr(uint64_t rsp) { (void)rsp; return 0; }
/* K4-T4: /proc/mounts 依赖 */
int vfs_mount_list(char* out, int cap) { if (out && cap) out[0] = 0; return 0; }