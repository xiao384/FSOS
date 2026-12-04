"""Run the real heap, PMM bookkeeping, page tables and scheduler with mock CPU registers.

两部分, 因为真实 PMM 改变了宿主可测范围:

* 宿主安全部分 (默认运行): 内核堆生命周期、PMM 的"拒绝/账目"语义、
  调度器槽位复用 —— 全部只用 kmalloc 或只读账目, 不触碰任何物理帧内容。
* 真实物理帧部分 (默认跳过): pmm_alloc_frame() 交出的是**真实物理地址**
  (首个空闲帧紧跟内核镜像), 而且分配时会把该帧清零, paging_clone_kernel() 逐页
  复制私有用户页时也要读写这些帧。宿主进程没有这段低端物理内存的映射, 触碰即
  崩溃; 因此该路径保留在 test.c 的 --frames 分支里, 只在能把这些帧映射进宿主
  地址空间的测试装置上运行 (环境变量 FSOS_HOST_PHYSICAL_FRAMES=1)。
"""
import os
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]

CPU = r'''
#ifndef TEST_CPU_H
#define TEST_CPU_H
#include <stdint.h>
static uint64_t mock_cr3, mock_if=0x200;
static uint64_t irq_save(void) {uint64_t f=mock_if;mock_if=0;return f;}
static void irq_restore(uint64_t f) {mock_if=f;}
static uint64_t cpu_read_cr3(void) {return mock_cr3;}
static void cpu_write_cr3(uint64_t v) {mock_cr3=v;}
#endif
'''
IO = r'''
#ifndef TEST_IO_H
#define TEST_IO_H
#include <stdint.h>
static uint8_t inb(uint16_t p) {(void)p;return 0x20;}
static void outb(uint16_t p,uint8_t v) {(void)p;(void)v;}
#endif
'''
SOURCE = r'''
#include <assert.h>
#include <string.h>
#include <stdint.h>
/* 不引入 <stdio.h>: 它会把 MinGW 的 off_t (long) 带进来, 与内核
   kernel/core/vfs.h 的 typedef int64_t off_t 冲突 —— 内核是 freestanding,
   二者本不该同处一个翻译单元。这里只需 puts, 直接声明即可。 */
int puts(const char *s);
static unsigned char arena[16*1024*1024] __attribute__((aligned(4096)));
#define KHEAP_START ((uintptr_t)arena)
#define KHEAP_LIMIT ((uintptr_t)(arena+sizeof(arena)))
#include "kheap.c"
char __kernel_end;
#include "pmm.c"
uint64_t mm_reclaim(uint64_t budget) { (void)budget; return 0; }
int mm_oom_handle(uint64_t free_frames) { (void)free_frames; return 0; }
#include "paging.c"
char stack_top[128];
void gdt_set_rsp0(uint64_t p) {(void)p;}
void syscall_set_kernel_rsp(uint64_t p) {(void)p;}
void linux_ctx_free(int pid) {(void)pid;}
uint32_t get_ticks(void) { return 0; }   /* sched.c 的休眠/唤醒记账引用 (idt.c 提供, 签名见 idt.h) */
#include "diag_perf.h"
void perf_task_init(int pid) { (void)pid; }
void perf_task_clear(int pid) { (void)pid; }
void perf_account(int pid, perf_key_t key, uint64_t delta) {
    (void)pid; (void)key; (void)delta;
}
void trace_emit(uint8_t type, int32_t pid, uint64_t arg1, uint64_t arg2) {
    (void)type; (void)pid; (void)arg1; (void)arg2;
}
int wq_drain_budget(int budget) { (void)budget; return 0; }
void wd_tick(uint32_t now) { (void)now; }
int mm_guard_install(uint64_t stack_base, uint32_t stack_size, uint64_t* guard_va) {
    (void)stack_base; (void)stack_size;
    if (guard_va) *guard_va = 0;
    return -1;
}
void mm_guard_release(uint64_t guard_va) { (void)guard_va; }
int mm_guard_hit(uint64_t addr) { (void)addr; return 0; }
#include "sched.c"

static void check_heap(void) {
    size_t used=0;
    for(char* p=g_heap_base+32; GET_SIZE(HDRP(p)); p=NEXT_BLKP(p)) {
        assert((uintptr_t)p % 16 == 0);
        assert(GET(HDRP(p)) == GET(FTRP(p)));
        if(GET_ALLOC(HDRP(p))) used+=GET_SIZE(HDRP(p));
    }
    assert(used==kheap_used());
}
static void noop(void) {}

// ============================================================
// 阶段 1: 宿主进程内可安全断言的账目 / 拒绝语义 (不触碰任何物理帧内容)
// ============================================================
static void host_safe_checks(void) {
    kheap_set_limit(KHEAP_LIMIT);
    kheap_init();
    assert(!kmalloc(SIZE_MAX));
    assert(!kmalloc(0));
    void* blocks[80];
    for(int round=0;round<20;round++) {
        for(int i=0;i<80;i++) {
            size_t n=(i*61)%8192+1;
            blocks[i]=kmalloc(n); assert(blocks[i]);
            memset(blocks[i],i,n);
            check_heap();
        }
        for(int i=0;i<80;i+=2) kfree(blocks[i]);
        check_heap();
        for(int i=1;i<80;i+=2) kfree(blocks[i]);
        check_heap(); assert(kheap_used()==0);
    }
    unsigned char* old=kmalloc(100);
    memset(old,0x5A,100);
    unsigned char* grown=krealloc(old,10000); assert(grown);
    for(int i=0;i<100;i++) assert(grown[i]==0x5A);
    assert(!krealloc(grown,SIZE_MAX));
    for(int i=0;i<100;i++) assert(grown[i]==0x5A);
    kfree(grown); check_heap(); assert(kheap_used()==0);

    // ---- PMM API 契约 ----
    // 真实 PMM 交出物理地址, 且 pmm_alloc_frame() 会清零该帧 (写内存)。宿主进程
    // 没有低端物理内存的映射, 所以这里只断言"不触碰帧内容"的语义:
    //   总量未知 -> 一律拒绝; 可分配上限整段落在永久保留区 -> 视作耗尽; 账目保持 0。
    pmm_init();
    assert(pmm_alloc_frame()==0);           // 总量未知: 必须返回 0 而不是伪帧地址
    assert(pmm_allocated_bytes()==0);
    pmm_set_phys_total(PMM_LOW_END);        // 上限 = 低端 1MB, 该区间已被 pmm_init 保留
    assert(pmm_alloc_frame()==0);           // 无空闲帧 -> 耗尽
    assert(pmm_allocated_bytes()==0);
    assert(phys_mem_total_bytes()==PMM_LOW_END);
    pmm_free_frame(0);                      // 0 -> 无操作
    pmm_free_frame(0x1234);                 // 未对齐 -> 无操作
    pmm_free_frame(0x80000);                // 保留帧 -> 无操作
    pmm_retain_frame(0x80000);              // 保留帧 -> 无操作
    pmm_free_frame(PMM_LOW_END);            // 保留区间边界 -> 无操作
    assert(pmm_allocated_bytes()==0);
    kheap_set_limit(KHEAP_LIMIT);           // pmm_set_phys_total 会联动堆上限, 显式复原

    // ---- 调度器槽位复用 (只用 kmalloc, 不需要物理帧) ----
    sched_init();
    int previous=0;
    for(int i=0;i<40;i++) {
        int pid=sched_create_thread(noop,"reuse");
        assert(pid>previous && !sched_is_dead(pid));
        if(previous) assert(sched_is_dead(previous));
        previous=pid;
        g_threads[1].state=TS_DEAD;
        sched_reap();
        assert(kheap_used()==0);
        assert(sched_thread_count()==1);
    }
    // A fork returns through the ISR frame with all syscall-preserved registers intact.
    uint64_t sysframe[15]; for(int i=0;i<15;i++)sysframe[i]=0x100+i;
    uint64_t* top=sysframe+15;
    int child=sched_create_user_process_ex(0x1000,USER_CODE_BASE,USER_STACK_TOP,"fork",1);
    assert(child>0 && sched_set_fork_state(child,top)==0);
    uint64_t* f=(uint64_t*)(uintptr_t)g_threads[1].saved_rsp;
    int indices[14]={9,8,7,6,2,12,10,11,15,14,5,4,13,3};
    for(int i=0;i<14;i++)assert(f[i]==top[-indices[i]]);
    assert(f[14]==0 && f[17]==USER_CODE_BASE && f[20]==USER_STACK_TOP);
    g_threads[1].pml4_phys=0;g_threads[1].state=TS_DEAD;sched_reap();
    assert(kheap_used()==0);
    assert(mock_if==0x200);
}

// ============================================================
// 阶段 2: 真实物理帧路径 —— 默认跳过 (宿主进程无法映射这些帧)
// ------------------------------------------------------------
// 需要: (1) pmm_set_phys_total() 已调用 (新 PMM 在总量未知时拒绝分配);
//       (2) 宿主地址空间里存在 [内核镜像末尾, 内存总量) 的低端映射, 否则
//           pmm_alloc_frame() 的清零写、clone_table() 的逐页复制都会段错误。
// 在满足条件的环境里运行:
//   FSOS_HOST_PHYSICAL_FRAMES=1 python -m pytest first/tools/tests/test_memory_lifecycle.py
// ============================================================
static void frame_checks(void) {
    pmm_set_phys_total(256ULL*1024*1024);   // 新契约: 不设置总量则永不分配
    kheap_set_limit(KHEAP_LIMIT);           // 同上: 总量会联动堆上限

    uint64_t root=(uintptr_t)alloc_table();
    paging_switch(root);
    assert(paging_map_2m(USER_CODE_BASE & ~0x1FFFFFULL,0x20000000,PG_USER|PG_RW)==0);
    uint64_t pa=pmm_alloc_frame(); assert(pa);
    assert(paging_map_4k(USER_CODE_BASE,pa,PG_USER|PG_RW|PG_OWNED)==0);
    assert(paging_query(USER_CODE_BASE+7,0)==(int64_t)(pa+7));
    assert(paging_query(USER_CODE_BASE+0x1000,0)==USER_CODE_BASE+0x1000);
    uint64_t baseline=kheap_used(), frames=pmm_allocated_bytes();
    for(int i=0;i<40;i++) {
        uint64_t child=paging_clone_kernel();assert(child);
        paging_switch(child);
        uint64_t replacement=pmm_alloc_frame();assert(replacement);
        assert(paging_map_4k(USER_CODE_BASE,replacement,PG_USER|PG_RW|PG_OWNED)==0);
        paging_switch(root);
        assert(paging_query(USER_CODE_BASE,0)==(int64_t)pa);
        paging_destroy(child);
        assert(kheap_used()==baseline && pmm_allocated_bytes()==frames);
        check_heap();
    }
    int previous=0;
    for(int i=0;i<40;i++) {
        int pid=sched_create_user_process(USER_CODE_BASE,USER_STACK_TOP,"user");
        assert(pid>previous);previous=pid;
        // 5 帧 = 4 个用户栈帧 + paging_clone_kernel 逐页复制的那 1 个私有用户页
        // (clone_table 不再共享 PG_OWNED|PG_USER 叶子, 而是复制到新帧)。
        assert(pmm_allocated_bytes()==frames+5*PMM_PAGE);
        g_threads[1].state=TS_DEAD;
        g_current=&g_threads[1];
        sched_reap(); assert(g_threads[1].kstack_base); // Never free the active stack.
        g_current=&g_threads[0];
        sched_reap();
        assert(pmm_allocated_bytes()==frames && kheap_used()==baseline);
        check_heap();
    }
    assert(mock_if==0x200);
    paging_switch(0);paging_destroy(root);
    assert(pmm_allocated_bytes()==0 && kheap_used()==0);
}

static int g_obs_calls;
static uint64_t g_obs_pml4;
static void release_obs(uint64_t pml4) { g_obs_calls++; g_obs_pml4 = pml4; }

static pcb_t* by_pid(int pid) {
    for (int i=1;i<g_thread_count;i++)
        if (g_threads[i].pid==pid) return &g_threads[i];
    assert(0); return 0;
}

static void shared_space_checks(void) {
    uint64_t baseline=kheap_used();
    for (int order=0;order<3;order++) {
        uint64_t shared=(uintptr_t)alloc_table(); assert(shared);
        uintptr_t raw=((uintptr_t*)shared)[-1];
        pcb_t* owner=by_pid(sched_create_user_process_ex(
            shared,USER_CODE_BASE,USER_STACK_TOP,"owner",1));
        g_current=owner;   /* P0B.1: 模拟 owner 调用 clone, tgid 取调用者 */
        pcb_t* worker=by_pid(sched_create_user_thread(
            shared,USER_CODE_BASE,USER_STACK_TOP,"worker"));
        g_current=&g_threads[0];
        // P0B.1: tgid 归属 — 主进程自成组, 线程归属父进程组
        assert(owner->tgid==owner->pid);
        assert(worker->tgid==owner->tgid);
        pcb_t* first=order==1 ? worker : owner;
        pcb_t* last=order==1 ? owner : worker;
        first->state=TS_DEAD;
        if (order==2) { last->state=TS_DEAD; g_current=last; paging_switch(shared); }
        sched_reap();
        assert(!first->pml4_phys && !first->kstack_base);
        assert(last->pml4_phys==shared && GET_ALLOC(HDRP((void*)raw)));
        if (order!=2) assert(last->state==TS_READY);
        last->state=TS_DEAD;
        g_current=&g_threads[0]; paging_switch(g_kernel_cr3);
        sched_reap(); sched_reap();
        assert(!last->pml4_phys && kheap_used()==baseline);
        check_heap();
    }
    // exec drops only the caller's old reference, preserving a live sibling.
    uint64_t shared=(uintptr_t)alloc_table(), image=(uintptr_t)alloc_table();
    assert(shared && image);
    uintptr_t raw=((uintptr_t*)shared)[-1];
    pcb_t* owner=by_pid(sched_create_user_process_ex(
        shared,USER_CODE_BASE,USER_STACK_TOP,"exec-owner",1));
    pcb_t* worker=by_pid(sched_create_user_thread(
        shared,USER_CODE_BASE,USER_STACK_TOP,"sibling"));
    g_current=owner; paging_switch(image);
    sched_replace_current_image(image,USER_CODE_BASE,USER_STACK_TOP);
    assert(owner->pml4_phys==image && worker->pml4_phys==shared);
    assert(GET_ALLOC(HDRP((void*)raw)));
    worker->state=TS_DEAD;
    sched_reap(); // Frees shared while the new image remains active.
    assert(!worker->pml4_phys);
    uint64_t replacement=(uintptr_t)alloc_table(); assert(replacement);
    uint64_t before=kheap_used();
    paging_switch(replacement);
    sched_replace_current_image(replacement,USER_CODE_BASE,USER_STACK_TOP);
    assert(kheap_used()<before); // No sibling owns image, so exec frees it.
    owner->state=TS_DEAD;
    g_current=&g_threads[0]; paging_switch(g_kernel_cr3);
    sched_reap();
    assert(kheap_used()==baseline && mock_if==0x200);
    check_heap();

    // P0B.2: 线程组退出 — 同 tgid 全部置 DEAD, 主线程组不参与
    {
        assert(g_threads[0].tgid==0);
        assert(sched_mark_group_dead(0)==0);     // 主线程组不杀
        uint64_t gshared=(uintptr_t)alloc_table(); assert(gshared);
        pcb_t* gowner=by_pid(sched_create_user_process_ex(
            gshared,USER_CODE_BASE,USER_STACK_TOP,"gowner",1));
        g_current=gowner;
        pcb_t* gw1=by_pid(sched_create_user_thread(
            gshared,USER_CODE_BASE,USER_STACK_TOP,"gw1"));
        pcb_t* gw2=by_pid(sched_create_user_thread(
            gshared,USER_CODE_BASE,USER_STACK_TOP,"gw2"));
        g_current=&g_threads[0];
        assert(gowner->tgid==gowner->pid);
        assert(gw1->tgid==gowner->tgid && gw2->tgid==gowner->tgid);
        assert(sched_mark_group_dead(gowner->tgid)==3);
        assert(gowner->state==TS_DEAD && gw1->state==TS_DEAD && gw2->state==TS_DEAD);
        // P0B.3: 释放观测 — 最后一个使用者释页表时回调恰好一次
        sched_reset_release_count();
        g_obs_calls=0; g_obs_pml4=0;
        sched_set_release_observer(release_obs);
        g_current=&g_threads[0]; paging_switch(g_kernel_cr3);
        sched_reap(); sched_reap();
        assert(g_obs_calls==1 && g_obs_pml4==gshared);
        assert(sched_release_count()==1);
        sched_set_release_observer(0);
        assert(kheap_used()==baseline);
        check_heap();
    }
    puts("shared address-space lifecycle PASS");
}

int main(int argc, char** argv) {
    host_safe_checks();
    shared_space_checks();
    if (argc > 1 && strcmp(argv[1],"--frames")==0) {
        frame_checks();
        puts("heap/page/process lifecycle PASS");
        return 0;
    }
    puts("heap/scheduler lifecycle PASS");
    puts("SKIP: physical-frame paging/process lifecycle (host has no low-RAM mapping)");
    return 0;
}
'''


class TestMemoryLifecycle(unittest.TestCase):
    def run_program(self, extra_args=()):
        """编译 test.c 并运行, 返回 (returncode, stdout+stderr)。"""
        with tempfile.TemporaryDirectory() as td:
            path = pathlib.Path(td)
            for name, source in (("cpu.h", CPU), ("io.h", IO), ("test.c", SOURCE)):
                (path / name).write_text(source, encoding="utf-8")
            command = [shutil.which("gcc"), "-std=c11", "-O2", "-Wall", "-Wextra",
                       "-I", str(path), "-I", str(ROOT / "kernel/core"),
                       "-I", str(ROOT / "kernel/drivers"),
                       str(path / "test.c"), "-o", str(path / "test.exe")]
            result = subprocess.run(command, capture_output=True, text=True,
                                    encoding="utf-8", errors="replace")
            self.assertEqual(result.returncode, 0, result.stderr)
            result = subprocess.run([str(path / "test.exe")] + list(extra_args),
                                    capture_output=True, text=True, encoding="utf-8",
                                    errors="replace", timeout=15)
            return result.returncode, result.stdout + result.stderr

    @unittest.skipUnless(shutil.which("gcc"), "native GCC is required")
    def test_heap_scheduler_slots_and_pmm_bookkeeping(self):
        code, output = self.run_program()
        self.assertEqual(code, 0, output)
        self.assertIn("heap/scheduler lifecycle PASS", output)
        self.assertIn("shared address-space lifecycle PASS", output)

    @unittest.skipUnless(shutil.which("gcc"), "native GCC is required")
    @unittest.skipUnless(os.environ.get("FSOS_HOST_PHYSICAL_FRAMES") == "1",
                         "真实 PMM 交出的帧是物理地址, 分配时会被清零, clone 还会逐页"
                         "复制它们; 宿主进程没有低端物理内存映射, 触碰即崩溃。"
                         "该覆盖保留在 test.c 的 --frames 分支, 仅在提供低端 RAM 映射的"
                         "测试装置上运行 (设 FSOS_HOST_PHYSICAL_FRAMES=1)")
    def test_physical_frame_paging_and_process_slots(self):
        code, output = self.run_program(("--frames",))
        self.assertEqual(code, 0, output)
        self.assertIn("heap/page/process lifecycle PASS", output)
