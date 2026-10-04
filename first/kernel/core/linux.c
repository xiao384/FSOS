// linux.c - Linux 二进制兼容层 (Linuxulator) 骨架
//
// 目标: 在 FSOS 上加载并运行 Linux x86-64 用户态 ELF 控制台程序 (子集)。
// 设计要点:
//   * 仅支持 PIE (ET_DYN) —— 自选高地址基址 LINUX_BASE, 避免与恒等映射的内核区
//     (<0x1D000000) 冲突; 处理 R_X86_64_RELATIVE 重定位。
//   * 每个 Linux 进程拥有独立页表: 克隆内核页表 (保留内核映射, 供 syscall 返回用)
//     + 把 ELF 段映射到独立物理帧 (pmm)。
//   * 构造标准 Linux 初始栈 (argc/argv/envp/auxv) 后 iretq 进 ring3。
//   * 同一 `syscall` 指令被 Linux libc 使用; 由 syscall.c 按 is_linux 标志转发至此。
#include "linux.h"
#include "cpu.h"
#include "paging.h"
#include "sched.h"
#include "filesys.h"
#include "kb.h"
#include "terminal.h"      // TTY 桥: Linux 进程 stdout/stderr 输出到 FSOS 终端窗口
#include "ata.h"           // 大二进制 (busybox) 按扇区读取
#include "layout.h"        // LBA_BIGBIN / LBA_BIGBIN_HDR
#include "kheap.h"
#include "io.h"
#include "pmm.h"
#include "idt.h"           // get_ticks (wait4 等待上限)
#include "uaccess.h"       // 用户态指针校验 / 安全拷贝 (linux_syscall 的指针参数)
#include <stdint.h>
#include <stddef.h>
#include "hello_elf.inc"   // 内嵌 HELLO.ELF (Linuxulator 演示程序, 见 tools/gen_linux_hello.py)

// ---------------- 小工具 ----------------
static void lm_memset(void* d, int v, uint64_t n) {
    uint8_t* p = (uint8_t*)d;
    for (uint64_t i = 0; i < n; i++) p[i] = (uint8_t)v;
}
static void lm_memcpy(void* d, const void* s, uint64_t n) {
    uint8_t* p = (uint8_t*)d; const uint8_t* q = (const uint8_t*)s;
    for (uint64_t i = 0; i < n; i++) p[i] = q[i];
}
static void lser_putc(char c) {
    for (unsigned i = 0; i < 0x2000; ++i) { if (inb(0x3FD) & 0x20) { outb(0x3F8, (uint8_t)c); return; } }
}
static void lser_puts(const char* s) { for (; *s; ++s) lser_putc(*s); }
static int lm_strlen(const char* s) { int n = 0; while (s[n]) n++; return n; }
static void lm_strcpy_cap(char* d, const char* s, int cap) {
    int i = 0; while (s[i] && i < cap - 1) { d[i] = s[i]; i++; } d[i] = 0;
}
static void lm_path_abs(const char* cwd, const char* path, char* out, int cap) {
    int i = 0;
    if (path[0] == '/') { lm_strcpy_cap(out, path, cap); return; }
    if (cwd[0] == '/' && cwd[1] == 0) { if (i < cap - 1) out[i++] = '/'; }
    else {
        for (int k = 0; cwd[k] && i < cap - 1; k++) out[i++] = cwd[k];
        if (i > 0 && out[i-1] != '/') { if (i < cap - 1) out[i++] = '/'; }
    }
    for (int k = 0; path[k] && i < cap - 1; k++) out[i++] = path[k];
    out[i] = 0;
}
// 把用户态 C 字符串拷进内核缓冲 (至多 cap-1 字节 + NUL): 0=成功, -1=非法/过长。
// VFS 与扁平 FS 层只接受内核侧字符串, 所以所有路径型入参都要先过这里,
// 否则 ring3 传一个野指针就会让内核在 v_strlen/fs_size 里缺页。
static int lm_copy_path(const char* us, char* dst, int cap) {
    long n = strnlen_user(us, (unsigned long)(cap - 1));
    if (n < 0) return -1;
    return copy_from_user(dst, us, (unsigned long)n + 1);
}

#include "fork_elf.inc"   // 内嵌的 FORK.ELF (fork/wait4 测试程序, 阶段3)
#include "exec_elf.inc"   // 内嵌的 EXEC.ELF (execve 测试程序, 阶段3)

// 启动期把内嵌的 HELLO.ELF 写入 FS (若不存在), 供 Ctrl+Alt+L / 自检加载。
void linux_ensure_hello(void) {
    if (fs_size("HELLO.ELF") < 0 &&
        fs_write_bin("HELLO.ELF", (const char*)g_hello_elf, (int)g_hello_elf_len) != 0)
        lser_puts("[linux] failed to write HELLO.ELF\r\n");
    // 阶段3: 同时注入 fork/wait4 测试程序 FORK.ELF
    if (fs_size("FORK.ELF") < 0 &&
        fs_write_bin("FORK.ELF", (const char*)g_fork_elf, (int)g_fork_elf_len) != 0)
        lser_puts("[linux] failed to write FORK.ELF\r\n");
    // 阶段3: execve 测试程序 EXEC.ELF
    if (fs_size("EXEC.ELF") < 0 &&
        fs_write_bin("EXEC.ELF", (const char*)g_exec_elf, (int)g_exec_elf_len) != 0)
        lser_puts("[linux] failed to write EXEC.ELF\r\n");
}

#ifndef LINUX_SELFTEST
#define LINUX_SELFTEST 0   // 打开后每次启动自动运行 HELLO.ELF 并打串口, 用于验证 Linuxulator; 不需要时改回 0
#endif
// 可选自检: 自动加载并运行 HELLO.ELF, 结果经 lser_putc 打串口。
// 默认关闭; 构建期定义 LINUX_SELFTEST=1 可在无显示环境验证 Linuxulator。
void linux_selftest(void) {
    if (!LINUX_SELFTEST) return;
    linux_ensure_hello();
    int pid = linux_exec("HELLO.ELF");
    lser_puts("[linux] selftest: linux_exec(HELLO.ELF) -> pid ");
    char tmp[12]; int ti = 0, v = pid;
    if (v < 0) { lser_putc('-'); v = -v; }
    if (v == 0) tmp[ti++] = '0';
    while (v > 0) { tmp[ti++] = (char)('0' + v % 10); v /= 10; }
    while (ti) lser_putc(tmp[--ti]);
    lser_puts("\r\n");
}

// ---------------- ELF 结构 (Linux x86-64) ----------------
typedef struct {
    uint8_t  e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} __attribute__((packed)) LEhdr;

typedef struct {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} __attribute__((packed)) LPhdr;

typedef struct {
    uint64_t d_tag;
    uint64_t d_val;
} __attribute__((packed)) LDyn;

typedef struct {
    uint64_t r_offset;
    uint64_t r_info;
    int64_t  r_addend;
} __attribute__((packed)) LRela;

#define L_PT_LOAD      1
#define L_PT_DYNAMIC   2
#define L_ET_DYN       3
#define L_EM_X86_64    0x3E
#define R_X86_64_RELATIVE 8
#define LREL_TYPE(x)   ((x) & 0xFFFFFFFFULL)

// ---------------- 内存布局常量 ----------------
#define LINUX_BASE       0x28000000ULL   // PIE 加载基址 (用户区, 模块窗口 1GB 之下)
#define LINUX_STACK_TOP  0x3F000000ULL   // 用户栈顶
#define LINUX_STACK_PAGES 4
#define MMAP_BASE        0x30000000ULL   // mmap/brk 虚拟区起点
// mmap 区上限: 与用户栈之间留 16MB 间隔, 防止 mmap_next 一路涨到栈/内核区
#define MMAP_END         (LINUX_STACK_TOP - 0x01000000ULL)

// ---------------- per-process Linux 上下文 ----------------
#define LINUX_MAX_PROCS 32
static linux_ctx_t g_ctx[LINUX_MAX_PROCS];

static linux_ctx_t* ctx_by_pid(int pid) {
    for (int i = 0; i < LINUX_MAX_PROCS; i++)
        if (g_ctx[i].in_use && g_ctx[i].pid == pid) return &g_ctx[i];
    return 0;
}

linux_ctx_t* linux_ctx_current(void) { return ctx_by_pid(sched_current_pid()); }

void linux_ctx_free(int pid) {
    linux_ctx_t* ctx = ctx_by_pid(pid);
    if (ctx) ctx->in_use = 0;
}

void linux_ctx_free_current(void) { linux_ctx_free(sched_current_pid()); }

static linux_ctx_t* ctx_reserve(void) {
    for (int i = 0; i < LINUX_MAX_PROCS; i++) {
        if (!g_ctx[i].in_use) {
            g_ctx[i].in_use = 1;
            g_ctx[i].pid = -1;
            g_ctx[i].brk = LINUX_BASE + 0x100000;
            g_ctx[i].mmap_next = MMAP_BASE;
            g_ctx[i].cwd[0] = '/'; g_ctx[i].cwd[1] = 0;
            g_ctx[i].ppid = -1;
            g_ctx[i].exit_status = 0;
            // 0/1/2 默认接到 FSOS GUI 终端窗口 (TTY 桥), 而非串口
            for (int f = 0; f < LINUX_FD_MAX; f++)
                g_ctx[i].fds[f] = (f <= 2) ? LINUX_FD_TTY : LINUX_FD_NONE;
            return &g_ctx[i];
        }
    }
    return 0;
}

// 分配一个最低编号的空闲 Linux fd
static int linux_fd_alloc(linux_ctx_t* ctx) {
    if (!ctx) return -1;
    for (int i = 0; i < LINUX_FD_MAX; i++)
        if (ctx->fds[i] == LINUX_FD_NONE) return i;
    return -1;
}
// 取 fd 槽位值 (带越界检查); 失败返回 LINUX_FD_NONE 并由调用方判错
static int fd_slot(linux_ctx_t* ctx, int fd, int* ok) {
    *ok = 0;
    if (!ctx || fd < 0 || fd >= LINUX_FD_MAX) return LINUX_FD_NONE;
    *ok = 1;
    return ctx->fds[fd];
}

// ---------------- 管道 (阶段4) ----------------
#define LINUX_PIPE_MAX  4
#define LINUX_PIPE_BUF  4096
typedef struct {
    int  in_use;
    char buf[LINUX_PIPE_BUF];
    int  head, tail, len;
    int  rref, wref;        // 读端/写端引用计数
} linux_pipe_t;
static linux_pipe_t g_pipes[LINUX_PIPE_MAX];

static int pipe_alloc(int* rfd, int* wfd) {
    for (int i = 0; i < LINUX_PIPE_MAX; i++) {
        if (!g_pipes[i].in_use) {
            g_pipes[i].in_use = 1;
            g_pipes[i].head = g_pipes[i].tail = g_pipes[i].len = 0;
            g_pipes[i].rref = 1; g_pipes[i].wref = 1;
            *rfd = -(LINUX_FD_PIPE_BASE + i * 2 + 0);
            *wfd = -(LINUX_FD_PIPE_BASE + i * 2 + 1);
            return 0;
        }
    }
    return -1;
}
static void pipe_ref(int v) {                       // dup2 复制 fd 时增加引用
    if (!LINUX_FD_IS_PIPE(v)) return;
    linux_pipe_t* p = &g_pipes[LINUX_PIPE_IDX(v)];
    if (LINUX_PIPE_IS_W(v)) p->wref++; else p->rref++;
}
static void pipe_close_fd(int v) {
    if (!LINUX_FD_IS_PIPE(v)) return;
    linux_pipe_t* p = &g_pipes[LINUX_PIPE_IDX(v)];
    if (!p->in_use) return;
    if (LINUX_PIPE_IS_W(v)) p->wref--; else p->rref--;
    if (p->rref <= 0 && p->wref <= 0) p->in_use = 0;
}
static int pipe_write(int idx, const char* src, int n) {
    if (idx < 0 || idx >= LINUX_PIPE_MAX) return -9;
    linux_pipe_t* p = &g_pipes[idx];
    if (!p->in_use) return -9;                      // 读端全关 -> -EPIPE 语义
    int w = 0;
    while (w < n && p->len < LINUX_PIPE_BUF) {
        p->buf[p->tail] = src[w++];
        p->tail = (p->tail + 1) % LINUX_PIPE_BUF;
        p->len++;
    }
    return w;
}
static int pipe_read(int idx, char* dst, int n) {
    if (idx < 0 || idx >= LINUX_PIPE_MAX) return -9;
    linux_pipe_t* p = &g_pipes[idx];
    if (!p->in_use) return -9;
    int r = 0;
    while (r < n && p->len > 0) {
        dst[r++] = p->buf[p->head];
        p->head = (p->head + 1) % LINUX_PIPE_BUF;
        p->len--;
    }
    return r;                                        // 空且仍有写端时返回 0 (非阻塞近似)
}

// ---------------- 阶段3: 进程模型 (fork / wait4) ----------------
// syscall 入口 (syscall_asm.asm) 把用户 RSP/RFLAGS/RIP 压在当前进程内核栈顶:
//   kstack_top-8  = 用户 RSP
//   kstack_top-16 = 用户 RFLAGS (r11)
//   kstack_top-24 = 用户 RIP   (rcx)
// syscall 处理期间 IF=0 (SFMASK), 不会被抢占, 故可安全读取。
extern uint64_t g_syscall_kernel_rsp;
static uint64_t sc_slot(uint64_t back) { return *(uint64_t*)(uintptr_t)(g_syscall_kernel_rsp - back); }
static uint64_t sc_user_rsp(void) { return sc_slot(8); }
static uint64_t sc_user_rip(void) { return sc_slot(24); }

// 退出状态表: 按 pid 取模索引, 在 reap 释放 ctx 之后仍可读, 供父进程 wait4 消费
#define LINUX_EXIT_TAB 64
typedef struct { int pid; int ppid; int status; } linux_exit_t;
static linux_exit_t g_exits[LINUX_EXIT_TAB];
static void exit_record(int pid, int ppid, int status) {
    linux_exit_t* e = &g_exits[pid % LINUX_EXIT_TAB];
    e->pid = pid; e->ppid = ppid; e->status = status;
}
static int exit_lookup(int pid, int* ppid, int* status) {
    linux_exit_t* e = &g_exits[pid % LINUX_EXIT_TAB];
    if (e->pid != pid) return 0;
    if (ppid) *ppid = e->ppid;
    if (status) *status = e->status;
    return 1;
}
static void exit_clear(int pid) { g_exits[pid % LINUX_EXIT_TAB].pid = 0; }
static linux_ctx_t* live_child_of(int me, int pid) {
    for (int i = 0; i < LINUX_MAX_PROCS; i++)
        if (g_ctx[i].in_use && g_ctx[i].pid == pid && g_ctx[i].ppid == me) return &g_ctx[i];
    return 0;
}
static int any_live_child(int me) {
    for (int i = 0; i < LINUX_MAX_PROCS; i++)
        if (g_ctx[i].in_use && g_ctx[i].ppid == me && !sched_is_dead(g_ctx[i].pid)) return 1;
    return 0;
}

// ---------------- 加载 ----------------
int linux_exec(const char* path) {
    uint8_t* buf = (uint8_t*)kmalloc(65536);
    if (!buf) return -1;

    int n = fs_read_bin(path, (char*)buf, 65536);
    if (n < (int)sizeof(LEhdr)) { kfree(buf); return -2; }

    LEhdr* eh = (LEhdr*)buf;
    if (eh->e_ident[0] != 0x7F || eh->e_ident[1] != 'E' || eh->e_ident[2] != 'L' || eh->e_ident[3] != 'F') {
        kfree(buf); return -3;
    }
    if (eh->e_ident[4] != 2) { kfree(buf); return -3; }           // ELFCLASS64
    if (eh->e_machine != L_EM_X86_64) { kfree(buf); return -3; }  // x86-64
    if (eh->e_type != L_ET_DYN) { kfree(buf); return -4; }        // 仅支持 PIE(ET_DYN)

    uint64_t phoff    = eh->e_phoff;
    uint16_t phnum    = eh->e_phnum;
    uint16_t phentsz  = eh->e_phentsize;
    uint64_t entry    = eh->e_entry;
    uint64_t base     = LINUX_BASE;

    if (phentsz != sizeof(LPhdr) || phoff > (uint64_t)n || !phnum ||
        phnum > ((uint64_t)n - phoff) / sizeof(LPhdr)) { kfree(buf); return -3; }
    LPhdr* ph = (LPhdr*)(buf + phoff);
    int entry_ok = 0;
    for (unsigned i = 0; i < phnum; i++) {
        if (ph[i].p_type != L_PT_LOAD) continue;
        if (ph[i].p_filesz > ph[i].p_memsz || ph[i].p_offset > (uint64_t)n ||
            ph[i].p_filesz > (uint64_t)n - ph[i].p_offset ||
            ph[i].p_vaddr >= MMAP_BASE - base ||
            ph[i].p_memsz > MMAP_BASE - base - ph[i].p_vaddr) {
            kfree(buf); return -3;
        }
        if ((ph[i].p_flags & 1) && entry >= ph[i].p_vaddr &&
            entry - ph[i].p_vaddr < ph[i].p_memsz) entry_ok = 1;
    }
    if (!entry_ok) { kfree(buf); return -3; }
    uint64_t irq_flags = irq_save();
    uint64_t saved_cr3 = paging_get_cr3();
    uint64_t pml4 = paging_clone_kernel();
    int result = -5;
    linux_ctx_t* context = ctx_reserve();
    if (!pml4 || !context) goto load_failed;
    paging_switch(pml4);

    // Map into the new address space before writing segments or relocations.
    for (uint16_t i = 0; i < phnum; i++) {
        if (ph[i].p_type != L_PT_LOAD) continue;
        uint64_t vaddr = base + ph[i].p_vaddr;
        uint64_t end = (vaddr + ph[i].p_memsz + 0xFFF) & ~0xFFFULL;
        for (uint64_t v = vaddr & ~0xFFFULL; v < end; v += 0x1000) {
            uint64_t pa = pmm_alloc_frame();
            if (!pa || paging_map_4k(v, pa, PG_USER | PG_RW | PG_OWNED)) {
                if (pa) pmm_free_frame(pa);
                result = -6;
                goto load_failed;
            }
        }
        lm_memcpy((void*)(uintptr_t)vaddr, buf + ph[i].p_offset, ph[i].p_filesz);
        lm_memset((void*)(uintptr_t)(vaddr + ph[i].p_filesz), 0,
                  ph[i].p_memsz - ph[i].p_filesz);
    }

    // 2) 处理 .rela.dyn 中的 R_X86_64_RELATIVE 重定位 (静态 PIE 必需)
    for (uint16_t i = 0; i < phnum; i++) {
        if (ph[i].p_type != L_PT_DYNAMIC) continue;
        LDyn* dyn = (LDyn*)(uintptr_t)(base + ph[i].p_vaddr);
        uint64_t rela_off = 0, rela_sz = 0, relaent = 24;
        for (;;) {
            if (dyn->d_tag == 0) break;                 // DT_NULL
            if (dyn->d_tag == 7)  rela_off = dyn->d_val; // DT_RELA
            if (dyn->d_tag == 8)  rela_sz  = dyn->d_val; // DT_RELASZ
            if (dyn->d_tag == 9)  relaent  = dyn->d_val; // DT_RELAENT
            dyn++;
        }
        if (rela_off && rela_sz) {
            LRela* r = (LRela*)(uintptr_t)(base + rela_off);
            int nrel = (int)(rela_sz / (relaent ? relaent : 24));
            for (int k = 0; k < nrel; k++) {
                if (LREL_TYPE(r[k].r_info) == R_X86_64_RELATIVE) {
                    uint64_t* loc = (uint64_t*)(uintptr_t)(base + r[k].r_offset);
                    *loc = base + (uint64_t)r[k].r_addend;
                }
            }
        }
        break;
    }

    // 3) 构造用户栈: 字符串 + argc/argv/envp/auxv
    uint64_t top = LINUX_STACK_TOP;
    for (int i = 0; i < LINUX_STACK_PAGES; i++) {
        uint64_t pa = pmm_alloc_frame();
        if (!pa || paging_map_4k(top - (i + 1) * 0x1000, pa, PG_USER | PG_RW | PG_OWNED)) {
            if (pa) pmm_free_frame(pa);
            result = -6;
            goto load_failed;
        }
    }

    uint64_t rand_addr = top - 16;
    uint64_t argv0     = top - 32;
    uint8_t* rp = (uint8_t*)(uintptr_t)rand_addr;
    for (int i = 0; i < 16; i++) rp[i] = (uint8_t)(0x30 + i);   // 伪随机
    const char* av0 = "linux";
    uint8_t* ap = (uint8_t*)(uintptr_t)argv0;
    for (int i = 0; av0[i]; i++) ap[i] = (uint8_t)av0[i];
    ap[5] = 0;

    uint64_t user_rsp = (top - 512) & ~0xFULL;

    uint64_t words[24]; int wi = 0;
    words[wi++] = 1;                 // argc
    words[wi++] = argv0;             // argv[0]
    words[wi++] = 0;                 // argv NULL
    words[wi++] = 0;                 // envp NULL
    words[wi++] = 6;  words[wi++] = 0x1000;          // AT_PAGESZ
    words[wi++] = 3;  words[wi++] = base + phoff;    // AT_PHDR
    words[wi++] = 4;  words[wi++] = phentsz;         // AT_PHENT
    words[wi++] = 5;  words[wi++] = phnum;           // AT_PHNUM
    words[wi++] = 9;  words[wi++] = base + entry;    // AT_ENTRY
    words[wi++] = 7;  words[wi++] = 0;               // AT_BASE (无解释器)
    words[wi++] = 25; words[wi++] = rand_addr;       // AT_RANDOM
    words[wi++] = 0;  words[wi++] = 0;               // AT_NULL
    uint64_t* wp = (uint64_t*)(uintptr_t)user_rsp;
    for (int i = 0; i < wi; i++) wp[i] = words[i];

    // 恢复内核页表后再创建进程 (内核线程继续用原 CR3)
    paging_switch(saved_cr3);

    int pid = sched_create_user_process_ex(pml4, base + entry, user_rsp, "linux", 1);
    if (pid < 0) { result = pid; goto load_failed; }
    context->pid = pid;
    kfree(buf);
    irq_restore(irq_flags);
    return pid;

load_failed:
    paging_switch(saved_cr3);
    if (context) context->in_use = 0;
    paging_destroy(pml4);
    kfree(buf);
    irq_restore(irq_flags);
    return result;
}

// ---------------- 阶段3: 为 execve 构建新映像 (不影响当前进程) ----------------
// 成功返回 0 并输出新 pml4/entry/rsp; argv_k 为内核态字符串数组 (可为 0)。
static int linux_image_build(uint8_t* buf, int n, const char* const* argv_k,
                             uint64_t* out_pml4, uint64_t* out_entry, uint64_t* out_rsp) {
    LEhdr* eh = (LEhdr*)buf;
    if (eh->e_ident[0] != 0x7F || eh->e_ident[1] != 'E' || eh->e_ident[2] != 'L' ||
        eh->e_ident[3] != 'F' || eh->e_ident[4] != 2 || eh->e_machine != L_EM_X86_64 ||
        eh->e_type != L_ET_DYN) return -8;                     // -ENOEXEC (仅 64 位 PIE)
    uint64_t phoff = eh->e_phoff;
    uint16_t phnum = eh->e_phnum, phentsz = eh->e_phentsize;
    uint64_t entry = eh->e_entry, base = LINUX_BASE;
    if (phentsz != sizeof(LPhdr) || phoff > (uint64_t)n || !phnum ||
        phnum > ((uint64_t)n - phoff) / sizeof(LPhdr)) return -8;
    LPhdr* ph = (LPhdr*)(buf + phoff);
    int entry_ok = 0;
    for (unsigned i = 0; i < phnum; i++) {
        if (ph[i].p_type != L_PT_LOAD) continue;
        if (ph[i].p_filesz > ph[i].p_memsz || ph[i].p_offset > (uint64_t)n ||
            ph[i].p_filesz > (uint64_t)n - ph[i].p_offset ||
            ph[i].p_vaddr >= MMAP_BASE - base ||
            ph[i].p_memsz > MMAP_BASE - base - ph[i].p_vaddr) return -8;
        if ((ph[i].p_flags & 1) && entry >= ph[i].p_vaddr &&
            entry - ph[i].p_vaddr < ph[i].p_memsz) entry_ok = 1;
    }
    if (!entry_ok) return -8;

    uint64_t irq = irq_save();
    uint64_t saved = paging_get_cr3();
    uint64_t pml4 = paging_clone_kernel();
    if (!pml4) { irq_restore(irq); return -12; }               // -ENOMEM
    paging_switch(pml4);

    for (uint16_t i = 0; i < phnum; i++) {
        if (ph[i].p_type != L_PT_LOAD) continue;
        uint64_t vaddr = base + ph[i].p_vaddr;
        uint64_t end = (vaddr + ph[i].p_memsz + 0xFFF) & ~0xFFFULL;
        for (uint64_t v = vaddr & ~0xFFFULL; v < end; v += 0x1000) {
            uint64_t pa = pmm_alloc_frame();
            if (!pa || paging_map_4k(v, pa, PG_USER | PG_RW | PG_OWNED)) {
                if (pa) pmm_free_frame(pa);
                goto img_fail;
            }
        }
        lm_memcpy((void*)(uintptr_t)vaddr, buf + ph[i].p_offset, ph[i].p_filesz);
        lm_memset((void*)(uintptr_t)(vaddr + ph[i].p_filesz), 0, ph[i].p_memsz - ph[i].p_filesz);
    }
    // R_X86_64_RELATIVE 重定位
    for (uint16_t i = 0; i < phnum; i++) {
        if (ph[i].p_type != L_PT_DYNAMIC) continue;
        LDyn* dyn = (LDyn*)(uintptr_t)(base + ph[i].p_vaddr);
        uint64_t rela_off = 0, rela_sz = 0, relaent = 24;
        for (;;) {
            if (dyn->d_tag == 0) break;
            if (dyn->d_tag == 7) rela_off = dyn->d_val;
            if (dyn->d_tag == 8) rela_sz = dyn->d_val;
            if (dyn->d_tag == 9) relaent = dyn->d_val;
            dyn++;
        }
        if (rela_off && rela_sz) {
            LRela* r = (LRela*)(uintptr_t)(base + rela_off);
            int nrel = (int)(rela_sz / (relaent ? relaent : 24));
            for (int k = 0; k < nrel; k++)
                if (LREL_TYPE(r[k].r_info) == R_X86_64_RELATIVE)
                    *(uint64_t*)(uintptr_t)(base + r[k].r_offset) = base + (uint64_t)r[k].r_addend;
        }
        break;
    }
    // 用户栈
    uint64_t top = LINUX_STACK_TOP;
    for (int i = 0; i < LINUX_STACK_PAGES; i++) {
        uint64_t pa = pmm_alloc_frame();
        if (!pa || paging_map_4k(top - (i + 1) * 0x1000, pa, PG_USER | PG_RW | PG_OWNED)) {
            if (pa) pmm_free_frame(pa);
            goto img_fail;
        }
    }
    uint64_t cur = top - 16;
    { uint8_t* rp = (uint8_t*)(uintptr_t)cur; for (int i = 0; i < 16; i++) rp[i] = (uint8_t)(0x30 + i); }
    uint64_t argvp[10]; int argc = 0;
    for (int i = 0; i < 8; i++) {
        const char* s = argv_k ? argv_k[i] : (i == 0 ? "linux" : 0);
        if (!s) break;
        int L = 0; while (s[L] && L < 200) L++;
        cur -= (uint64_t)(L + 1);
        uint8_t* d = (uint8_t*)(uintptr_t)cur;
        for (int k = 0; k < L; k++) d[k] = (uint8_t)s[k];
        d[L] = 0;
        argvp[argc++] = cur;
    }
    uint64_t envp_p[8]; int envc = 0;
    { static const char* nm[4] = {"HOME", "PATH", "TERM", "SHELL"};
      for (int i = 0; i < 4; i++) {
        const char* v = env_get(nm[i]); if (!v) continue;
        char tmp[224]; int ti = 0; const char* p = nm[i];
        while (*p && ti < 210) tmp[ti++] = *p++;
        tmp[ti++] = '=';
        int k = 0; while (v[k] && ti < 220) tmp[ti++] = v[k++];
        tmp[ti] = 0;
        cur -= (uint64_t)(ti + 1);
        uint8_t* d = (uint8_t*)(uintptr_t)cur;
        for (int k2 = 0; k2 <= ti; k2++) d[k2] = (uint8_t)tmp[k2];
        envp_p[envc++] = cur;
      }
    }
    if (cur < top - (LINUX_STACK_PAGES - 1) * 0x1000) goto img_fail;   // 栈空间不足
    uint64_t user_rsp = (cur - 0x180) & ~0xFULL;
    uint64_t words[48]; int wi = 0;
    words[wi++] = (uint64_t)argc;
    for (int i = 0; i < argc; i++) words[wi++] = argvp[i];
    words[wi++] = 0;
    for (int i = 0; i < envc; i++) words[wi++] = envp_p[i];
    words[wi++] = 0;
    words[wi++] = 6;  words[wi++] = 0x1000;              // AT_PAGESZ
    words[wi++] = 3;  words[wi++] = base + phoff;        // AT_PHDR
    words[wi++] = 4;  words[wi++] = phentsz;             // AT_PHENT
    words[wi++] = 5;  words[wi++] = phnum;               // AT_PHNUM
    words[wi++] = 9;  words[wi++] = base + entry;        // AT_ENTRY
    words[wi++] = 7;  words[wi++] = 0;                   // AT_BASE
    words[wi++] = 25; words[wi++] = top - 16;            // AT_RANDOM
    words[wi++] = 0;  words[wi++] = 0;                   // AT_NULL
    if ((uint64_t)wi * 8 > (uint64_t)(cur - user_rsp)) goto img_fail;
    uint64_t* wp = (uint64_t*)(uintptr_t)user_rsp;
    for (int i = 0; i < wi; i++) wp[i] = words[i];

    paging_switch(saved);
    *out_pml4 = pml4; *out_entry = base + entry; *out_rsp = user_rsp;
    irq_restore(irq);
    return 0;

img_fail:
    paging_switch(saved);
    paging_destroy(pml4);
    irq_restore(irq);
    return -12;
}

// ---- TTY 调试: 把 Linux 进程写入终端的确切字节转储到串口 (ttydbg 命令开启) ----
int g_linux_tty_dbg = 0;
static void tty_dbg_dump(const char* p, int len) {
    if (!g_linux_tty_dbg) return;
    const char* H = "0123456789ABCDEF";
    lser_puts("[tty ");
    int n = len > 300 ? 300 : len;
    for (int i = 0; i < n; i++) {
        unsigned char c = (unsigned char)p[i];
        if (c >= 0x20 && c < 0x7F) lser_putc((char)c);
        else { lser_putc('<'); lser_putc(H[(c >> 4) & 0xF]); lser_putc(H[c & 0xF]); lser_putc('>'); }
    }
    if (len > n) lser_puts("...");
    lser_puts("]\r\n");
}

// ---------------- 阶段6: 从原始区加载大二进制 (静态 busybox) ----------------
// 磁盘 LBA_BIGBIN_HDR 处有 "FSBI" + u32 大小; 内容在 LBA_BIGBIN 起连续存放。
// 载入内存后复用 linux_image_build (支持 argv/envp), 返回新进程 pid。
int linux_exec_big(const char* const* argv, int argc) {
    (void)argc;
    static uint8_t hdr[512];
    if (ata_read_sectors(LBA_BIGBIN_HDR, 1, hdr) != 0) return -1;
    if (hdr[0] != 'F' || hdr[1] != 'S' || hdr[2] != 'B' || hdr[3] != 'I') return -2;
    uint32_t size = *(uint32_t*)(hdr + 4);
    if (size < 64 || size > 16u * 1024u * 1024u) return -2;
    uint8_t* buf = (uint8_t*)kmalloc(size);
    if (!buf) return -12;
    uint32_t lba = LBA_BIGBIN, got = 0;
    while (got < size) {
        uint32_t chunk = size - got;
        if (chunk > 127u * 512u) chunk = 127u * 512u;
        uint32_t secs = (chunk + 511u) / 512u;
        if (ata_read_sectors(lba, (uint8_t)secs, buf + got) != 0) { kfree(buf); return -5; }
        got += secs * 512u;
        lba += secs;
        if (got >= size) break;
    }
    uint64_t pml4 = 0, entry = 0, rsp = 0;
    int r = linux_image_build(buf, (int)size, argv, &pml4, &entry, &rsp);
    kfree(buf);
    if (r != 0) return r;
    linux_ctx_t* ctx = ctx_reserve();
    if (!ctx) { paging_destroy(pml4); return -5; }
    int pid = sched_create_user_process_ex(pml4, entry, rsp, "linux", 1);
    if (pid < 0) { ctx->in_use = 0; paging_destroy(pml4); return pid; }
    ctx->pid = pid;
    return pid;
}

// ---------------- Linux 系统调用子集 ----------------
// 常见号: read=0 write=1 open=2 close=3 stat=4 fstat=5 lseek=8 mmap=9
//         brk=12 rt_sigaction=13 rt_sigprocmask=15 getpid=39
//         access=21 arch_prctl=158 set_tid_address=218 exit=60 exit_group=231
//         set_robust_list=273
//
// 用户指针策略 (uaccess.h): 定长输出结构 (stat/fstat/utsname/gettimeofday/
// clock_gettime/getcwd/TIOCGWINSZ/ARCH_GET_FS)、字符串入参 (open/stat/execve 的
// path、execve 的 argv、writev 的 iovec)、read/write 与 getdents64 的缓冲都得先
// 校验再访问; 目录项/管道仍保留"能塞多少写多少"的部分写语义, 但缓冲区间已校验。
#define LINUX_WAIT_MAX_MS 10000u   // wait4 最长等待 10s, 超时返回 -EAGAIN
#define LINUX_IO_MAX      0x100000ULL  // 单次 read/write 长度上限 1MB (下游按 int 处理)

uint64_t linux_syscall(uint64_t num, uint64_t a1, uint64_t a2, uint64_t a3,
                       uint64_t a4, uint64_t a5, uint64_t a6) {
    (void)a4; (void)a5; (void)a6;
    switch (num) {
        // ---- 文件 I/O (经 VFS) ----
        case 1: {  // write(fd, buf, len): TTY/串口/管道/VFS
            int fd = (int)a1;
            const char* p = (const char*)(uintptr_t)a2;
            uint64_t len = a3;
            linux_ctx_t* ctx = linux_ctx_current();
            int ok = 0;
            int v = fd_slot(ctx, fd, &ok);
            if (len > LINUX_IO_MAX) len = LINUX_IO_MAX;   // 防止下游 (int) 截断
            if (len && !uaccess_ok(p, (unsigned long)len)) return (uint64_t)-14;  // -EFAULT
            if (!ok) { for (uint64_t i = 0; i < len; i++) lser_putc(p[i]); return len; }
            if (v == LINUX_FD_SERIAL) { for (uint64_t i = 0; i < len; i++) lser_putc(p[i]); return len; }
            if (v == LINUX_FD_TTY)    { tty_dbg_dump(p, (int)len); term_tty_out(p, (int)len); return len; }
            if (LINUX_FD_IS_PIPE(v))  { return (uint64_t)pipe_write(LINUX_PIPE_IDX(v), p, (int)len); }
            if (v < 0) return (uint64_t)-9;   // -EBADF
            return (uint64_t)vfs_write(v, p, (size_t)len);
        }
        case 2:   // open(path, flags, mode)
        case 257: { // openat(dirfd, path, flags, mode) 阶段1 仅支持 AT_FDCWD(-100)
            linux_ctx_t* ctx = linux_ctx_current();
            const char* path = (const char*)(uintptr_t)(num == 257 ? a2 : a1);
            uint64_t lflags = (num == 257 ? a3 : a2);
            uint64_t lmode  = (num == 257 ? a4 : a3);
            if (!ctx) return (uint64_t)-9;
            char pbuf[VFS_PATH_MAX];
            if (lm_copy_path(path, pbuf, sizeof pbuf) != 0) return (uint64_t)-14;  // -EFAULT
            int vflags = 0;
            if (lflags & 0x40)   vflags |= VFS_O_CREAT;     // O_CREAT
            if (lflags & 0x80)   vflags |= VFS_O_EXCL;      // O_EXCL
            if (lflags & 0x200)  vflags |= VFS_O_TRUNC;     // O_TRUNC
            if (lflags & 0x400)  vflags |= VFS_O_APPEND;    // O_APPEND
            if (lflags & 0x10000) vflags |= VFS_O_DIRECTORY; // O_DIRECTORY
            int ofd = vfs_open(ctx->cwd, pbuf, vflags, (int)lmode);
            if (ofd < 0) return (uint64_t)ofd;              // 负错误码原样返回
            int fd = linux_fd_alloc(ctx);
            if (fd < 0) { vfs_close(ofd); return (uint64_t)-24; } // -EMFILE
            ctx->fds[fd] = ofd;
            return (uint64_t)fd;
        }
        case 0: {  // read(fd, buf, len): TTY/串口/管道/VFS
            int fd = (int)a1;
            char* p = (char*)(uintptr_t)a2;
            uint64_t len = a3;
            linux_ctx_t* ctx = linux_ctx_current();
            int ok = 0;
            int v = fd_slot(ctx, fd, &ok);
            if (!ok) return (uint64_t)-9;
            if (len > LINUX_IO_MAX) len = LINUX_IO_MAX;   // 防止下游 (int) 截断
            if (len && !uaccess_ok(p, (unsigned long)len)) return (uint64_t)-14;  // -EFAULT
            if (v == LINUX_FD_SERIAL) {
                uint64_t got = 0;
                for (uint64_t i = 0; i < len; i++) {
                    int c = kb_poll();
                    if (c == 0) break;
                    if (c >= 0x100) break;
                    if (c == '\r') c = '\n';
                    p[i] = (char)c; got++;
                }
                return got;
            }
            if (v == LINUX_FD_TTY)   return (uint64_t)term_tty_in(p, (int)len);
            if (LINUX_FD_IS_PIPE(v)) return (uint64_t)pipe_read(LINUX_PIPE_IDX(v), p, (int)len);
            if (v < 0) return (uint64_t)-9;
            return (uint64_t)vfs_read(v, p, (size_t)len);
        }
        case 3: { // close
            linux_ctx_t* ctx = linux_ctx_current();
            int fd = (int)a1;
            int ok = 0;
            int v = fd_slot(ctx, fd, &ok);
            if (!ok) return (uint64_t)-9;
            if (v == LINUX_FD_NONE) return (uint64_t)-9;
            if (LINUX_FD_IS_PIPE(v)) pipe_close_fd(v);
            else if (v >= 0) vfs_close(v);
            ctx->fds[fd] = LINUX_FD_NONE;
            return 0;
        }
        case 5: {  // fstat: TTY/串口设备返回 S_IFCHR, 管道返回 S_IFIFO, 文件走 VFS
            linux_ctx_t* ctx = linux_ctx_current();
            int fd = (int)a1;
            uint8_t* st = (uint8_t*)(uintptr_t)a2;
            int ok = 0;
            int v = fd_slot(ctx, fd, &ok);
            vfs_stat_t s;
            if (!ok) return (uint64_t)-9;
            // 输出结构恰好 sizeof(vfs_stat_t) 字节, 必须先确认整个区间可写
            if (!uaccess_ok(st, (unsigned long)sizeof(s))) return (uint64_t)-14;  // -EFAULT
            if (v == LINUX_FD_SERIAL || v == LINUX_FD_TTY) {
                for (int i=0;i<(int)sizeof(s);i++) ((uint8_t*)&s)[i]=0;
                s.st_mode = 0020000 | 0600;   // S_IFCHR | rw
            } else if (LINUX_FD_IS_PIPE(v)) {
                for (int i=0;i<(int)sizeof(s);i++) ((uint8_t*)&s)[i]=0;
                s.st_mode = 0010000 | 0600;   // S_IFIFO | rw
            } else if (v >= 0) {
                if (vfs_fstat(v, &s) != 0) return (uint64_t)-9;
            } else return (uint64_t)-9;
            for (int i=0;i<(int)sizeof(s);i++) st[i] = ((uint8_t*)&s)[i];
            return 0;
        }
        case 4:   // stat
        case 6: { // lstat (阶段1 同 stat)
            linux_ctx_t* ctx = linux_ctx_current();
            const char* path = (const char*)(uintptr_t)a1;
            uint8_t* st = (uint8_t*)(uintptr_t)a2;
            vfs_stat_t s;
            if (!ctx) return (uint64_t)-2;
            if (!uaccess_ok(st, (unsigned long)sizeof(s))) return (uint64_t)-14;  // -EFAULT
            char pbuf[VFS_PATH_MAX];
            if (lm_copy_path(path, pbuf, sizeof pbuf) != 0) return (uint64_t)-14;  // -EFAULT
            if (vfs_stat(ctx->cwd, pbuf, &s) != 0) return (uint64_t)-2;  // -ENOENT
            for (int i=0;i<(int)sizeof(s);i++) st[i] = ((uint8_t*)&s)[i];
            return 0;
        }
        case 217: { // getdents64(dirfd | path, buf, len)
            linux_ctx_t* ctx = linux_ctx_current();
            void* buf = (void*)(uintptr_t)a2;
            uint64_t len = a3;
            if (!ctx) return (uint64_t)-2;
            // 目录项按缓冲容量截断写入, 但缓冲本身必须先整段可写
            if (len && !uaccess_ok(buf, (unsigned long)len)) return (uint64_t)-14;  // -EFAULT
            int ok = 0;
            int v = fd_slot(ctx, (int)a1, &ok);      // busybox ls 传目录 fd
            if (ok && v >= 0 && !LINUX_FD_IS_PIPE(v)) {
                int r = vfs_getdents_ofd(v, buf, (size_t)len);
                return (uint64_t)(r < 0 ? -2 : r);
            }
            char pbuf[VFS_PATH_MAX];
            if (lm_copy_path((const char*)(uintptr_t)a1, pbuf, sizeof pbuf) != 0) return (uint64_t)-14;
            int r = vfs_getdents(ctx->cwd, pbuf, buf, (size_t)len);
            return (uint64_t)(r < 0 ? -2 : r);
        }
        case 8: { // lseek(fd, offset, whence)
            linux_ctx_t* ctx = linux_ctx_current();
            int fd = (int)a1;
            // fd 必须先做范围检查: 旧实现直接 ctx->fds[fd], 用户传越界 fd 会越界读
            if (!ctx || fd < 0 || fd >= LINUX_FD_MAX) return (uint64_t)-9;
            if (ctx->fds[fd] < 0) return (uint64_t)-9;
            return (uint64_t)(int64_t)vfs_lseek(ctx->fds[fd], (off_t)a2, (int)a3);
        }
        case 79: { // getcwd(buf, size)
            linux_ctx_t* ctx = linux_ctx_current();
            char* buf = (char*)(uintptr_t)a1;
            uint64_t size = a2;
            if (!ctx) return (uint64_t)-1;
            uint64_t l = 0; while (ctx->cwd[l]) l++;
            if (l + 1 > size) return (uint64_t)-36;  // -ENAMETOOLONG
            if (!uaccess_ok(buf, (unsigned long)(l + 1))) return (uint64_t)-14;  // -EFAULT
            for (uint64_t i=0;i<=l;i++) buf[i] = ctx->cwd[i];
            return (uint64_t)a1;
        }
        case 80: { // chdir(path)
            linux_ctx_t* ctx = linux_ctx_current();
            const char* path = (const char*)(uintptr_t)a1;
            if (!ctx) return (uint64_t)-2;
            char pbuf[VFS_PATH_MAX];
            if (lm_copy_path(path, pbuf, sizeof pbuf) != 0) return (uint64_t)-14;  // -EFAULT
            if (vfs_chdir(ctx->cwd, ctx->cwd, sizeof(ctx->cwd), pbuf) != 0) return (uint64_t)-2;
            return 0;
        }
        case 90: { // chmod(path, mode)
            linux_ctx_t* ctx = linux_ctx_current();
            const char* path = (const char*)(uintptr_t)a1;
            if (!ctx) return (uint64_t)-2;
            char pbuf[VFS_PATH_MAX];
            if (lm_copy_path(path, pbuf, sizeof pbuf) != 0) return (uint64_t)-14;  // -EFAULT
            if (vfs_chmod(ctx->cwd, pbuf, (int)a2) != 0) return (uint64_t)-2;
            return 0;
        }
        case 83: { // mkdir(path, mode)
            linux_ctx_t* ctx = linux_ctx_current();
            const char* path = (const char*)(uintptr_t)a1;
            if (!ctx) return (uint64_t)-2;
            char pbuf[VFS_PATH_MAX];
            if (lm_copy_path(path, pbuf, sizeof pbuf) != 0) return (uint64_t)-14;  // -EFAULT
            if (vfs_mkdir(ctx->cwd, pbuf, (int)a2) != 0) return (uint64_t)-2;
            return 0;
        }
        case 87: { // unlink(path)
            linux_ctx_t* ctx = linux_ctx_current();
            const char* path = (const char*)(uintptr_t)a1;
            if (!ctx) return (uint64_t)-2;
            char pbuf[VFS_PATH_MAX];
            if (lm_copy_path(path, pbuf, sizeof pbuf) != 0) return (uint64_t)-14;  // -EFAULT
            if (vfs_unlink(ctx->cwd, pbuf) != 0) return (uint64_t)-2;
            return 0;
        }
        case 84: { // rmdir(path)
            linux_ctx_t* ctx = linux_ctx_current();
            const char* path = (const char*)(uintptr_t)a1;
            if (!ctx) return (uint64_t)-2;
            char pbuf[VFS_PATH_MAX];
            if (lm_copy_path(path, pbuf, sizeof pbuf) != 0) return (uint64_t)-14;  // -EFAULT
            if (vfs_rmdir(ctx->cwd, pbuf) != 0) return (uint64_t)-2;
            return 0;
        }
        case 82: { // rename(oldpath, newpath)
            linux_ctx_t* ctx = linux_ctx_current();
            const char* oldp = (const char*)(uintptr_t)a1;
            const char* newp = (const char*)(uintptr_t)a2;
            if (!ctx) return (uint64_t)-2;
            char obuf[VFS_PATH_MAX], nbuf[VFS_PATH_MAX];
            if (lm_copy_path(oldp, obuf, sizeof obuf) != 0) return (uint64_t)-14;
            if (lm_copy_path(newp, nbuf, sizeof nbuf) != 0) return (uint64_t)-14;
            if (vfs_rename(ctx->cwd, obuf, nbuf) != 0) return (uint64_t)-2;
            return 0;
        }
        case 22: { // pipe(fds[2]) — 阶段4: 内核环形缓冲管道
            linux_ctx_t* ctx = linux_ctx_current();
            if (!ctx) return (uint64_t)-9;
            int rfd, wfd;
            if (pipe_alloc(&rfd, &wfd) != 0) return (uint64_t)-24;   // -EMFILE
            int a = linux_fd_alloc(ctx);
            if (a < 0) return (uint64_t)-24;
            ctx->fds[a] = rfd;
            int b = linux_fd_alloc(ctx);
            if (b < 0) { ctx->fds[a] = LINUX_FD_NONE; return (uint64_t)-24; }
            ctx->fds[b] = wfd;
            int* ufds = (int*)(uintptr_t)a1;
            if (!uaccess_ok(ufds, 2 * sizeof(int))) return (uint64_t)-14;   // -EFAULT
            ufds[0] = a; ufds[1] = b;
            return 0;
        }
        case 33: { // dup2(oldfd, newfd)
            linux_ctx_t* ctx = linux_ctx_current();
            int oldfd = (int)a1, newfd = (int)a2;
            if (!ctx) return (uint64_t)-9;
            if (oldfd < 0 || oldfd >= LINUX_FD_MAX || newfd < 0 || newfd >= LINUX_FD_MAX)
                return (uint64_t)-9;
            if (oldfd == newfd) return (uint64_t)newfd;
            int ov = ctx->fds[oldfd];
            if (ov == LINUX_FD_NONE) return (uint64_t)-9;
            int nv = ctx->fds[newfd];
            if (nv >= 0) vfs_close(nv);
            else if (LINUX_FD_IS_PIPE(nv)) pipe_close_fd(nv);
            ctx->fds[newfd] = ov;
            pipe_ref(ov);                      // 管道 fd 复制需增加引用
            return (uint64_t)newfd;
        }
        case 57:   // fork
        case 56: { // clone (仅按 fork 语义实现; flags/stack 参数忽略)
            linux_ctx_t* ctx = linux_ctx_current();
            int me = sched_current_pid();
            if (!ctx) return (uint64_t)-11;                 // -EAGAIN
            uint64_t rip = sc_user_rip();
            uint64_t rsp = sc_user_rsp();
            if (!rip || !rsp) return (uint64_t)-11;
            uint64_t child_pml4 = paging_clone_full();      // 复制整个地址空间
            if (!child_pml4) return (uint64_t)-12;          // -ENOMEM
            int cpid = sched_create_user_process_ex(child_pml4, rip, rsp, "linux", 1);
            if (cpid < 0) { paging_destroy(child_pml4); return (uint64_t)-11; }
            // 子进程的 fake 帧 rax=0 -> fork 在子进程返回 0; 父进程返回子 pid
            linux_ctx_t* cc = ctx_reserve();
            sched_set_fs_base_of(cpid, sched_get_fs_base());   // 子进程继承 TLS 基址
            if (cc) {
                cc->pid = cpid; cc->ppid = me; cc->exit_status = 0;
                for (int i = 0; i < VFS_PATH_MAX; i++) cc->cwd[i] = ctx->cwd[i];
                for (int f = 0; f < LINUX_FD_MAX; f++) {
                    int v = ctx->fds[f];
                    cc->fds[f] = v;
                    if (LINUX_FD_IS_PIPE(v)) pipe_ref(v);   // 管道 fd 共享, 增加引用
                }
            }
            return (uint64_t)cpid;
        }
        case 61: { // wait4(pid, status, options, rusage)
            int pid = (int)a1;
            int* ustatus = (int*)(uintptr_t)a2;
            int me = sched_current_pid();
            // status 是 4 字节 int; 有输出才写, 但先把地址校验掉
            if (ustatus && !uaccess_ok(ustatus, sizeof(int))) return (uint64_t)-14;  // -EFAULT
            // 等待上限: 旧实现是无限 `sti; hlt` 循环, 若子进程永不退出 (或事件丢失)
            // 该进程就永远回不来。这里用 get_ticks() 设 10s 上限, 超时返回 -EAGAIN,
            // 与 Linux 的 waitpid 语义兼容 (调用方可重试)。
            uint32_t deadline = get_ticks() + LINUX_WAIT_MAX_MS;
            for (;;) {
                if (pid > 0) {
                    int pp = 0, st = 0;
                    if (exit_lookup(pid, &pp, &st)) {
                        if (pp != me) return (uint64_t)-10;     // -ECHILD
                        exit_clear(pid);
                        if (ustatus) *ustatus = (st & 0xFF) << 8;   // WEXITSTATUS 编码
                        return (uint64_t)pid;
                    }
                    if (live_child_of(me, pid)) {
                        if ((int32_t)(get_ticks() - deadline) >= 0) return (uint64_t)-11;  // -EAGAIN (超时)
                        __asm__ volatile("sti; hlt");
                        continue;
                    }
                    return (uint64_t)-10;                        // -ECHILD
                }
                // pid<=0: 任一子进程
                for (int k = 0; k < LINUX_EXIT_TAB; k++) {
                    if (g_exits[k].pid > 0 && g_exits[k].ppid == me) {
                        int cpid = g_exits[k].pid, st = g_exits[k].status;
                        exit_clear(cpid);
                        if (ustatus) *ustatus = (st & 0xFF) << 8;
                        return (uint64_t)cpid;
                    }
                }
                if (!any_live_child(me)) return (uint64_t)-10;   // -ECHILD
                if ((int32_t)(get_ticks() - deadline) >= 0) return (uint64_t)-11;  // -EAGAIN (超时)
                __asm__ volatile("sti; hlt");                    // 让子进程运行
            }
        }
        case 59: { // execve(path, argv, envp) —— 用新映像替换当前进程
            linux_ctx_t* ctx = linux_ctx_current();
            const char* upath = (const char*)(uintptr_t)a1;
            const char* const* uargv = (const char* const*)(uintptr_t)a2;
            if (!ctx) return (uint64_t)-2;
            // path 是用户字符串: 先按上界量长并拷入内核缓冲 (旧实现直接 lm_path_abs
            // 解引用用户指针, 长度也不设上限)。
            char path[VFS_PATH_MAX];
            long pl = strnlen_user(upath, sizeof(path) - 1);
            if (pl < 0) return (uint64_t)-14;                   // -EFAULT
            if (copy_from_user(path, upath, (unsigned long)pl + 1) != 0) return (uint64_t)-14;
            char full[VFS_PATH_MAX];
            lm_path_abs(ctx->cwd, path, full, sizeof full);
            const char* fn = full; while (*fn == '/') fn++;      // 扁平 FS 使用根相对名
            uint8_t* buf = (uint8_t*)kmalloc(65536);
            if (!buf) return (uint64_t)-12;
            int n = fs_read_bin(fn, (char*)buf, 65536);
            if (n < (int)sizeof(LEhdr)) { kfree(buf); return (uint64_t)-2; }
            // argv 字符串先拷入内核缓冲 (切换页表后将无法访问用户内存)。
            // 每个指针槽与字符串都先校验; 非法指针按"参数表结束"处理 (不 deref)。
            static char abuf[8][224];
            static const char* av[10];
            int ac = 0;
            if (uargv) {
                for (int i = 0; i < 8; i++) {
                    if (!uaccess_ok(&uargv[i], sizeof(uargv[i]))) break;
                    const char* us = uargv[i];
                    if (!us) break;
                    long L = strnlen_user(us, 220);
                    if (L < 0) break;
                    if (copy_from_user(abuf[i], us, (unsigned long)L + 1) != 0) break;
                    av[ac++] = abuf[i];
                }
            }
            if (ac == 0) av[ac++] = fn;
            av[ac] = 0;
            uint64_t npml4 = 0, nentry = 0, nrsp = 0;
            int r = linux_image_build(buf, n, (const char* const*)av, &npml4, &nentry, &nrsp);
            kfree(buf);
            if (r != 0) return (uint64_t)r;                     // -ENOEXEC / -ENOMEM
            uint64_t old = paging_get_cr3();
            paging_switch(npml4);                               // 切到新地址空间
            sched_replace_current_image(npml4, nentry, nrsp);   // 调度器记录新映像
            sched_set_fs_base(0);                               // 新映像自行重建 TLS
            *(uint64_t*)(uintptr_t)(g_syscall_kernel_rsp - 24) = nentry;  // 用户 RIP
            *(uint64_t*)(uintptr_t)(g_syscall_kernel_rsp - 8)  = nrsp;    // 用户 RSP
            paging_destroy(old);                                // 释放旧地址空间
            return 0;                                           // sysret 跳到新入口
        }
        case 12: { // brk (per-process)
            linux_ctx_t* ctx = linux_ctx_current();
            if (!ctx) return 0;
            uint64_t addr = a1;
            if (addr == 0) return ctx->brk;
            if (addr >= MMAP_BASE) return ctx->brk;      // 不允许把堆伸进 mmap 区
            if (addr > ctx->brk) {
                uint64_t s = (ctx->brk + 0xFFF) & ~0xFFFULL;
                uint64_t e = (addr + 0xFFF) & ~0xFFFULL;
                for (; s < e; s += 0x1000) {
                    // 旧实现: paging_map_4k(s, pmm_alloc_frame(), ...) —— 分配返回 0 或
                    // 映射失败都被忽略, 用户拿到"成功"的断点却访问不了内存。
                    uint64_t pa = pmm_alloc_frame();
                    if (!pa) return ctx->brk;            // -ENOMEM: 断点不推进
                    if (paging_map_4k(s, pa, PG_USER | PG_RW | PG_OWNED)) {
                        pmm_free_frame(pa);
                        return ctx->brk;                 // 映射失败: 断点不推进
                    }
                }
                ctx->brk = addr;
            } else if (addr < ctx->brk) {
                // 收缩: 解除 [round_up(addr), round_up(cur)) 的页并归还物理帧
                uint64_t s = (addr + 0xFFF) & ~0xFFFULL;
                uint64_t e = (ctx->brk + 0xFFF) & ~0xFFFULL;
                for (; s < e; s += 0x1000) paging_unmap_4k(s);
                ctx->brk = addr;
            }
            return ctx->brk;
        }
        case 9: {  // mmap(addr, len, prot, flags, fd, off) (per-process)
            linux_ctx_t* ctx = linux_ctx_current();
            if (!ctx) return (uint64_t)-1;
            uint64_t len = (a2 + 0xFFF) & ~0xFFFULL;
            if (len == 0) return (uint64_t)-22;                  // -EINVAL
            uint64_t addr = ctx->mmap_next;
            // 上限: 不得越过 mmap 区 (更不能伸进用户栈/内核区)
            if (addr + len < addr || addr + len > MMAP_END) return (uint64_t)-12;  // -ENOMEM
            for (uint64_t s = addr; s < addr + len; s += 0x1000) {
                uint64_t pa = pmm_alloc_frame();
                if (!pa) return (uint64_t)-12;                   // -ENOMEM (旧实现忽略)
                if (paging_map_4k(s, pa, PG_USER | PG_RW | PG_OWNED)) {
                    pmm_free_frame(pa);
                    return (uint64_t)-12;                        // -ENOMEM
                }
            }
            ctx->mmap_next += len;
            return addr;
        }
        case 13: // rt_sigaction
        case 15: // rt_sigprocmask
        case 21: // access
        case 63: // uname
            if (num == 63) {
                uint8_t* u = (uint8_t*)(uintptr_t)a1;
                const char* fields[6] = {"Linux","fsos","0.2","#1 SMP","x86_64","(none)"};
                // struct utsname = 6 × 65 字节, 定长输出: 先整体校验再写
                if (!uaccess_ok(u, 6 * 65)) return (uint64_t)-14;   // -EFAULT
                int off = 0;
                for (int f = 0; f < 6; f++) {
                    for (int i = 0; fields[f][i]; i++) u[off + i] = (uint8_t)fields[f][i];
                    u[off + lm_strlen(fields[f])] = 0;
                    off += 65;   // struct utsname 每字段 65 字节
                }
            }
            return 0;
        case 39:  // getpid
        case 186: // gettid
            return (uint64_t)sched_current_pid();
        case 102:  // getuid
        case 104:  // getgid
        case 107:  // geteuid
        case 108:  // getegid
        case 110:  // getppid
        case 111:  // getpgrp
            return 0;                       // 单用户 root
        case 16: { // ioctl(fd, req, arg) —— 最小实现 (busybox/ash 需要)
            int req = (int)a2;
            // 关键: TCGETS/TCGETA 必须返回 ENOTTY, 否则 isatty() 为真 ->
            // busybox 的 ls 等会输出 ANSI 颜色转义序列, 本终端不解析 -> 显示为乱码。
            if (req == 0x5401 || req == 0x5405) return (uint64_t)-25;   // TCGETS / TCGETA
            if (req == 0x5413) {            // TIOCGWINSZ -> 80x25
                uint16_t* ws = (uint16_t*)(uintptr_t)a3;
                if (ws) {
                    if (!uaccess_ok(ws, 4 * sizeof(uint16_t))) return (uint64_t)-14;  // -EFAULT
                    ws[0] = 25; ws[1] = 80; ws[2] = 0; ws[3] = 0;
                }
            }
            return 0;                       // 其它 ioctl 静默成功
        }
        case 20: { // writev(fd, iovec*, cnt) —— busybox 缓冲输出依赖
            int fd = (int)a1;
            linux_ctx_t* ctx = linux_ctx_current();
            const uint64_t* iov = (const uint64_t*)(uintptr_t)a2;
            uint64_t cnt = a3, total = 0;
            int ok = 0; int v = fd_slot(ctx, fd, &ok);
            if (!ok) return (uint64_t)-9;
            // Linux 的 IOV_MAX 是 1024; 超过即 -EINVAL (同时给循环一个硬上界)
            if (cnt > 1024) return (uint64_t)-22;
            for (uint64_t i = 0; i < cnt; i++) {
                // 先校验本项的 {base,len} 两个槽 (16 字节), 再读取其中的值
                if (!uaccess_ok(&iov[i * 2], 2 * sizeof(uint64_t))) {
                    if (total) break;                    // 已写出部分: 按短写返回
                    return (uint64_t)-14;                // -EFAULT
                }
                const char* base = (const char*)(uintptr_t)iov[i * 2];
                uint64_t len = iov[i * 2 + 1];
                if (!base || !len) continue;
                if (len > LINUX_IO_MAX) len = LINUX_IO_MAX;   // 单段上限 (限制校验/输出规模)
                if (!uaccess_ok(base, (unsigned long)len)) {
                    if (total) break;
                    return (uint64_t)-14;                // -EFAULT
                }
                if (v == LINUX_FD_SERIAL) { for (uint64_t k = 0; k < len; k++) lser_putc(base[k]); total += len; }
                else if (v == LINUX_FD_TTY) { tty_dbg_dump(base, (int)len); term_tty_out(base, (int)len); total += len; }
                else if (LINUX_FD_IS_PIPE(v)) total += (uint64_t)pipe_write(LINUX_PIPE_IDX(v), base, (int)len);
                else if (v >= 0) total += (uint64_t)vfs_write(v, base, (size_t)len);
            }
            return total;
        }
        case 10:   // mprotect —— 未跟踪权限, 视为成功
        case 11:   // munmap
        case 14:   // rt_sigprocmask
        case 24:   // sched_yield
        case 35:   // nanosleep
        case 72:   // fcntl
        case 131:  // sigaltstack
            return 0;
        case 89:   // readlink —— 无符号链接
            return (uint64_t)-2;
        case 96: { // gettimeofday(tv, tz)
            uint64_t* tv = (uint64_t*)(uintptr_t)a1;
            if (tv) {
                if (!uaccess_ok(tv, 2 * sizeof(uint64_t))) return (uint64_t)-14;  // -EFAULT
                tv[0] = 1234567890; tv[1] = 0;
            }
            return 0;
        }
        case 228: { // clock_gettime(clk, tp)
            uint64_t* tp = (uint64_t*)(uintptr_t)a2;
            if (tp) {
                if (!uaccess_ok(tp, 2 * sizeof(uint64_t))) return (uint64_t)-14;  // -EFAULT
                tp[0] = 1234567890; tp[1] = 0;
            }
            return 0;
        }
        case 262: { // newfstatat(dirfd, path, stat, flags)
            linux_ctx_t* ctx = linux_ctx_current();
            const char* path = (const char*)(uintptr_t)a2;
            uint8_t* st = (uint8_t*)(uintptr_t)a3;
            vfs_stat_t s;
            if (!ctx) return (uint64_t)-2;
            if (!uaccess_ok(st, (unsigned long)sizeof(s))) return (uint64_t)-14;  // -EFAULT
            char pbuf[VFS_PATH_MAX];
            if (lm_copy_path(path, pbuf, sizeof pbuf) != 0) return (uint64_t)-14;  // -EFAULT
            if (vfs_stat(ctx->cwd, pbuf, &s) != 0) return (uint64_t)-2;
            for (int i = 0; i < (int)sizeof(s); i++) st[i] = ((uint8_t*)&s)[i];
            return 0;
        }
        case 332:  // statx —— 让 busybox 回退到 newfstatat
            return (uint64_t)-38;
        case 158: { // arch_prctl(code, addr) —— 支持 TLS 基址 (glibc/musl 必需)
            int code = (int)a1;
            if (code == 0x1002) { sched_set_fs_base(a2); return 0; }   // ARCH_SET_FS
            if (code == 0x1003) {                                       // ARCH_GET_FS
                uint64_t* p = (uint64_t*)(uintptr_t)a2;
                if (p) {
                    if (!uaccess_ok(p, sizeof(uint64_t))) return (uint64_t)-14;  // -EFAULT
                    *p = sched_get_fs_base();
                }
                return 0;
            }
            if (code == 0x1001 || code == 0x1004) return 0;             // SET_GS/GET_GS
            return (uint64_t)-22;                                       // -EINVAL
        }
        case 218: // set_tid_address
            return (uint64_t)sched_current_pid();
        case 273: // set_robust_list
            return 0;
        case 60:  // exit
        case 231: // exit_group
        {
            linux_ctx_t* ctx = linux_ctx_current();
            int pid = sched_current_pid();
            int st = (int)(a1 & 0xFF);
            exit_record(pid, ctx ? ctx->ppid : 0, st);   // 记录退出码 (reap 后父进程可读)
            if (ctx) ctx->exit_status = st;
            linux_ctx_free_current();
            sched_exit();
            return 0;   // 不会到达
        }
        default:
            lser_puts("[linux] unhandled syscall ");
            { char tmp[12]; int ti=0, v=(int)num; if(v<0){tmp[ti++]='-';v=-v;}
              if(v==0)tmp[ti++]='0'; while(v>0){tmp[ti++]='0'+v%10;v/=10;}
              while(ti) lser_putc(tmp[--ti]); }
            lser_puts("\r\n");
            return (uint64_t)-38;   // -ENOSYS
    }
}
