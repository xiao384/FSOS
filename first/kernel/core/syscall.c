// syscall.c - 系统调用机制初始化与分发
#include <stdint.h>
#include "syscall.h"
#include "serial.h"
#include "io.h"     // inb/outb (串口调试)
#include "idt.h"    // get_ticks()
#include "sched.h"  // sched_exit() (SYS_EXIT)
#include "ramfs.h"  // ramfs_* (SYS_OPEN/READ/CLOSE, 阶段 4)
#include "elf.h"    // elf_load (SYS_SPAWN, 阶段 4)
#include "paging.h" // USER_STACK_TOP / USER_HEAP_* (SYS_SPAWN / SYS_BRK)
#include "pmm.h"    // pmm_alloc_frame / pmm_free_frame (SYS_BRK 按需分页)
#include "kheap.h"  // kmalloc/kfree (SYS_SPAWN 读入 ramfs ELF)
#include "uaccess.h"// 用户态指针校验 / 安全拷贝 (所有指针参数)
#include "linux.h"  // linux_exec / linux_syscall (Linux 兼容层)
#include "sysgui.h" // Phase 2: ring3 图形服务器 (窗口服务)
#include "net_service.h"
#include "linux_console.h"
#include "diag_perf.h"
#include "diag_trace.h"
#include "diag_syscall_stat.h"

// 内核栈顶 (start.asm 导出)
extern char stack_top[];

// ---- 系统调用参数规模上限 (用户可传任意值, 必须先夹住再校验/访问) ----
#define SYS_WRITE_MAX   0x100000ULL  // SYS_WRITE 单次最多输出 1MB (超出部分由调用方续传)
#define SYS_LIST_MAX    4096         // SYS_LIST 单次最多填 4KB (16 个文件名足够)
#define SYS_WAIT_MAX_MS 10000u       // SYS_WAIT 最长等待 10s, 超时返回 -1 (防无限空转)
#define SYS_SPAWN_NAME  32           // ramfs 文件名缓冲 (＝RAMFS_MAX_NAME)
#define SYS_LINUX_PATH  64           // SYS_LINUX_EXEC 路径缓冲 (扁平 FS 名字 ≤ FS_NAME_SZ)
#define SYS_GUI_TITLE   32           // SYS_GUI_CREATE 标题缓冲 (sysgui 内部同样截 31 字节)
#define SYS_GUI_TEXT_MAX 256         // SYS_GUI_TEXT 单次文本缓冲上限；不覆盖调用号 22
#define SYS_GUI_EV_SZ   16           // fsos_gui_event_t 大小 (u32 type + 3×i32)
#define SYS_GUI_INFO_SZ 40           // fsos_gui_info_t 大小 (含 8 字节对齐填充)
#define SYS_GUI_EV_MAX  32           // 单次 poll 上限；服务端队列可保留多个批次

// GUI output arguments must be writable, including every page of an event
// batch. Merely checking PG_USER would let a client overwrite its read-only
// code through INFO/PALETTE/POLL while the kernel has CR0.WP disabled.
static int gui_writable_buffer(void* p, unsigned long n) {
    if (!uaccess_ok(p, n)) return 0;
    uint64_t end = (uint64_t)(uintptr_t)p + n;
    for (uint64_t va = (uint64_t)(uintptr_t)p & ~4095ULL; va < end; va += 4096) {
        uint64_t flags = 0;
        if (paging_query(va, &flags) < 0 ||
            (flags & (PG_PRESENT | PG_USER | PG_RW)) != (PG_PRESENT | PG_USER | PG_RW)) return 0;
    }
    return 1;
}

// syscall entry (syscall_asm.asm) 使用的内核栈指针
uint64_t g_syscall_kernel_rsp = 0;

// 设置 syscall 内核栈 (调度器切换进程时调用)
void syscall_set_kernel_rsp(uint64_t rsp) {
    g_syscall_kernel_rsp = rsp;
}

// ---- MSR 读写 ----
static uint64_t rdmsr(uint32_t msr) {
    uint32_t lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}

static void wrmsr(uint32_t msr, uint64_t val) {
    uint32_t lo = (uint32_t)val;
    uint32_t hi = (uint32_t)(val >> 32);
    __asm__ volatile("wrmsr" :: "c"(msr), "a"(lo), "d"(hi));
}

// 串口输出 (syscall write 的调试落点)
static void ser_putc(char c) {
    serial_debug_putc(c);
}
static void ser_puts(const char* s) {
    for (; *s; ++s) ser_putc(*s);
}

void syscall_init(void) {
    extern void syscall_entry(void);

    g_syscall_kernel_rsp = (uint64_t)(uintptr_t)stack_top;


    // 1. 启用 syscall/sysret (IA32_EFER.SCE = bit 0)
    wrmsr(0xC0000080, rdmsr(0xC0000080) | 1);

    // 2. IA32_STAR:
    //    [47:32] = 内核 CS (0x08)  -> syscall 进入时 CS=0x08, SS=0x10
    //    [63:48] = 0x13            -> sysret 返回时 CS=0x13+16=0x23(用户代码, RPL3),
    //                                 SS=0x13+8=0x1B(用户数据, RPL3)。
    //    ⚠️ 不能填 0x10: 那样 SYSRET 得到 SS=0x10+8=0x18 (RPL=0), 而 iretq 返回 CPL3
    //       要求 SS.RPL==3, 下一次时钟中断从 ring3 返回时会 #GP(0x18)。
    //       SYSRET 不会为 SS 补 RPL 位, 故基址必须直接产出带 RPL3 的选择子。
    wrmsr(0xC0000081, (0x13ULL << 48) | (0x08ULL << 32));

    // 3. IA32_LSTAR: syscall 入口地址
    wrmsr(0xC0000082, (uint64_t)(uintptr_t)syscall_entry);

    // 4. IA32_SFMASK: 进入时清 RFLAGS.IF (关中断, 防重入)
    wrmsr(0xC0000084, 0x200);
}

static uint64_t handle_syscall_impl(uint64_t num, uint64_t a1, uint64_t a2, uint64_t a3,
                             uint64_t a4, uint64_t a5, uint64_t a6) {
    // K0-T4: syscall 单点记账 (Linux 转发前), 同一 pid 不双计。
    perf_account(sched_current_pid(), PERF_SYSCALLS, 1);
    // Linux 兼容进程: 同一 `syscall` 指令转发到 Linux ABI 翻译层
    if (sched_current_is_linux())
        return linux_syscall(num, a1, a2, a3, a4, a5, a6);

    switch (num) {
        case SYS_NULL:

            return 0x12345678ULL;
        case SYS_WRITE: {
            // write(buf, len): 输出到串口 (调试落点)。
            // 用户指针必须先校验; 且输出止于首个 NUL —— 旧实现无论实际写出多少
            // 字节都返回 len, 与真实写入量不符。
            const char* p = (const char*)(uintptr_t)a1;
            uint64_t len = a2;
            if (len > SYS_WRITE_MAX) len = SYS_WRITE_MAX;
            if (len == 0) return 0;
            if (!uaccess_ok(p, (unsigned long)len)) return (uint64_t)-1;
            uint64_t n = 0;
            for (; n < len && p[n]; n++) ser_putc(p[n]);
            return n;
        }
        case SYS_GET_TICKS:
            return (uint64_t)get_ticks();
        case SYS_WRITE_MSG: {
            // 预定义消息表, 供位置无关用户代码使用
            static const char* msgs[] = {
                "Hello from ring3 (isolated)!\r\n",
                "User code running in ring3!\r\n",
                "Syscall roundtrip OK!\r\n",
            };
            if (a1 < 3) { ser_puts(msgs[a1]); return 0; }
            return (uint64_t)-1;
        }
        case SYS_EXIT:
            linux_console_close(sched_current_pid());
            sched_exit();   // 标记当前线程 DEAD, 不返回
            return 0;
        case SYS_OPEN: {
            // open(name): 把用户态文件名拷进内核缓冲 (ramfs 只接受内核侧字符串,
            // 见 ramfs_open/str_eq), 非法指针或名字过长直接报错。
            const char* uname = (const char*)(uintptr_t)a1;
            char name[SYS_SPAWN_NAME];
            long nl = strnlen_user(uname, (unsigned long)(SYS_SPAWN_NAME - 1));
            if (nl < 0) return (uint64_t)-1;
            if (copy_from_user(name, uname, (unsigned long)nl + 1) != 0) return (uint64_t)-1;
            int fd = ramfs_open(name);
            return (uint64_t)(int64_t)fd;
        }
        case SYS_READ: {
            // read(fd, buf, len): 先把 len 夹到单文件上限 (ramfs 最多 RAMFS_FILE_SIZE),
            // 再校验用户缓冲 —— 校验范围与实际可写范围一致, 不会误拒合法读。
            int fd = (int)(int64_t)a1;
            void* buf = (void*)(uintptr_t)a2;
            // ABI 长度是 int64_t; 必须在缩窄到 ramfs 的 int 之前检查和夹取。
            int64_t requested = (int64_t)a3;
            if (requested < 0) return (uint64_t)-1;
            int len = requested > RAMFS_FILE_SIZE ? RAMFS_FILE_SIZE : (int)requested;
            if (len > 0 && !uaccess_write_ok(buf, (unsigned long)len)) return (uint64_t)-1;
            int n = ramfs_read(fd, buf, len);
            return (uint64_t)(int64_t)n;
        }
        case SYS_CLOSE: {
            int fd = (int)(int64_t)a1;
            int r = ramfs_close(fd);
            return (uint64_t)(int64_t)r;
        }
        case SYS_GETPID:

            return (uint64_t)(int64_t)sched_current_pid();
        case SYS_LSEEK: {
            int fd = (int)(int64_t)a1;
            int offset = (int)(int64_t)a2;
            int whence = (int)(int64_t)a3;
            return (uint64_t)(int64_t)ramfs_lseek(fd, offset, whence);
        }
        case SYS_FSTAT: {
            int fd = (int)(int64_t)a1;
            return (uint64_t)(int64_t)ramfs_size(fd);
        }
        case SYS_LIST: {
            // list(buf, len): 目录清单直接写进用户缓冲, 必须先校验。
            char* buf = (char*)(uintptr_t)a1;
            int64_t requested = (int64_t)a2;
            if (requested <= 0) return (uint64_t)-1;
            int len = requested > SYS_LIST_MAX ? SYS_LIST_MAX : (int)requested;
            if (!uaccess_write_ok(buf, (unsigned long)len)) return (uint64_t)-1;
            return (uint64_t)(int64_t)ramfs_list(buf, len);
        }
        case SYS_SPAWN: {
            // spawn(name): 从 ramfs 读入 name 指向的 ELF, 创建独立地址空间的子进程。
            // 旧实现忽略 name, 直接复刻调用者自身入口 —— 现在按名字加载, 找不到报错。
            const char* uname = (const char*)(uintptr_t)a1;
            char name[SYS_SPAWN_NAME];
            long nl = strnlen_user(uname, (unsigned long)(SYS_SPAWN_NAME - 1));
            if (nl < 0) return (uint64_t)-1;
            if (copy_from_user(name, uname, (unsigned long)nl + 1) != 0) return (uint64_t)-1;

            int fd = ramfs_open(name);
            if (fd < 0) return (uint64_t)-1;                    // 文件不存在: 不克隆调用者
            int sz = ramfs_size(fd);
            if (sz <= 0 || sz > RAMFS_FILE_SIZE) { ramfs_close(fd); return (uint64_t)-1; }
            uint8_t* img = (uint8_t*)kmalloc((size_t)sz);
            if (!img) { ramfs_close(fd); return (uint64_t)-1; }
            int got = ramfs_read(fd, img, sz);
            ramfs_close(fd);
            if (got != sz) { kfree(img); return (uint64_t)-1; }

            // elf_load 写的是【当前】页表: 若直接在调用者的地址空间里加载, 会覆盖调用者
            // 自己的映像 (用户程序都装在 USER_CODE_BASE=0x20020000)。因此沿用 kernel.c
            // launch_ring3() 的两步式时序 (先 elf_load, 紧接着 sched_create_user_process),
            // 但把这两步都放进一个临时内核克隆地址空间里做: 子进程克隆的是"装着新 ELF
            // 的地址空间", 而调用者的映像毫发无损 (与 launch_ring3 的唯一差异)。
            // 顺序很关键: elf_load -> create 期间 CR3 必须一直是 tmp。
            uint64_t saved = paging_get_cr3();
            uint64_t tmp = paging_clone_kernel();
            if (!tmp) { kfree(img); return (uint64_t)-1; }
            paging_switch(tmp);
            uint64_t entry = elf_load(img, (size_t)sz);
            int pid = -1;
            if (entry) pid = sched_create_user_process(entry, USER_STACK_TOP, name);
            paging_switch(saved);         // 回到调用者的地址空间
            paging_destroy(tmp);          // 临时空间已无用 (子进程持有自己的页表与帧引用)
            kfree(img);
            return (uint64_t)(int64_t)pid;
        }
        case SYS_WAIT: {
            // wait(pid): 等待指定进程退出。
            // 校验: sched_is_dead 对【未知 pid】也返回 1, 因此先要求目标已知且存活;
            // 未知/已退出/等待自己一律立即报错, 不再空转。真等待也有上限
            // (SYS_WAIT_MAX_MS), 伪 pid 或永不退出的目标都不会把内核永久挂住。
            int pid = (int)(int64_t)a1;
            if (pid <= 0 || pid == sched_current_pid()) return (uint64_t)-1;
            if (sched_is_dead(pid)) return (uint64_t)-1;
            uint32_t deadline = get_ticks() + SYS_WAIT_MAX_MS;
            while (!sched_is_dead(pid)) {
                if ((int32_t)(get_ticks() - deadline) >= 0) return (uint64_t)-1;   // 超时
                __asm__ volatile("sti; hlt");
            }
            return 0;
        }
        case SYS_SHELL: {
            int owner=sched_current_pid();
            if (a1==0) {
                char command[LINUX_CONSOLE_COMMAND_MAX+1];
                const char* input=(const char*)(uintptr_t)a2;
                long n=strnlen_user(input,sizeof command);
                if (n<0 || copy_from_user(command,input,(unsigned long)n+1)) return (uint64_t)-14;
                return (uint64_t)(int64_t)linux_console_command(owner,command);
            }
            if (a1==1) {
                char* output=(char*)(uintptr_t)a2;
                if (!a3 || a3>LINUX_CONSOLE_READ_MAX) return (uint64_t)-22;
                if (!gui_writable_buffer(output,(unsigned long)a3)) return (uint64_t)-14;
                return (uint64_t)(int64_t)linux_console_poll(owner,output,(int)a3);
            }
            if (a1==2) return linux_console_status(owner);
            if (a1==3) { linux_console_cancel(owner); return 0; }
            if (a1==4) {
                if (a3>4096) return (uint64_t)-22;
                const char* input=(const char*)(uintptr_t)a2;
                if (a3 && !uaccess_ok(input,(unsigned long)a3)) return (uint64_t)-14;
                return (uint64_t)(int64_t)linux_console_input(owner,input,(int)a3);
            }
            if (a1==5) return (uint64_t)(int64_t)linux_console_eof(owner);
            return (uint64_t)-22;
        }
        case SYS_LINUX_EXEC: {
            // linux_exec(path): 路径是用户字符串, 先拷进内核缓冲再交给 FS 层。
            const char* upath = (const char*)(uintptr_t)a1;
            char path[SYS_LINUX_PATH];
            long pl = strnlen_user(upath, (unsigned long)(SYS_LINUX_PATH - 1));
            if (pl < 0) return (uint64_t)-1;
            if (copy_from_user(path, upath, (unsigned long)pl + 1) != 0) return (uint64_t)-1;
            int pid = linux_exec(path);
            return (uint64_t)(int64_t)pid;
        }
        case SYS_BRK: {
            // 用户堆断点: addr=0 查询当前断点; 否则调整 [old,new) 的映射并返回新断点。
            // 增长: 按需映射用户可读写页 (分配/映射失败即回退, 不推进断点);
            // 收缩: 解除 [round_up(req), round_up(cur)) 的映射并释放物理帧
            //       (旧实现只增长, 收缩时"报告成功但从不解除映射", 内存永不归还)。
            uint64_t cur = sched_get_brk();
            if (cur == 0) { cur = USER_HEAP_BASE; sched_set_brk(cur); }
            uint64_t req = a1;
            if (req == 0) return cur;                       // 查询
            if (req < USER_HEAP_BASE || req > USER_HEAP_END) return (uint64_t)-1;
            uint64_t old_page = (cur + 0xFFF) & ~0xFFFULL;
            uint64_t new_page = (req + 0xFFF) & ~0xFFFULL;
            if (new_page >= old_page) {
                uint64_t v = old_page;
                for (; v < new_page; v += 0x1000) {
                    uint64_t pa = pmm_alloc_frame();
                    if (!pa) break;
                    if (paging_map_4k(v, pa, PG_USER | PG_RW | PG_OWNED | PG_NX)) {
                        pmm_free_frame(pa);
                        break;
                    }
                }
                if (v < new_page) {
                    // Roll back only pages acquired by this request. A failed
                    // extension must leave both the break and PMM usage intact.
                    while (v > old_page) { v -= 0x1000; paging_unmap_4k(v); }
                    return (uint64_t)-1;
                }
            } else {
                // 收缩: 与增长同一取整口径, 保留含 req 的那一页
                for (uint64_t v = new_page; v < old_page; v += 0x1000)
                    paging_unmap_4k(v);                     // 内部释放 PG_OWNED 物理帧
            }
            sched_set_brk(req);
            return req;
        }
        // ---- Phase 2: ring3 图形服务器 ----
        // 说明: sysgui_* 直接读写用户指针 (标题/事件缓冲/调色板/文本), 因此这里
        // 逐个校验; 长度一律先夹到服务器内部上限 (事件队列 32 项, 调色板 256 项)。
        case SYS_GUI_CREATE: {
            uint64_t va = 0; int32_t win = -1;
            const char* utitle = (const char*)(uintptr_t)a3;
            const char* title = 0;                       // a3=0: 交给 sysgui 用默认标题
            char tbuf[SYS_GUI_TITLE];
            if (utitle) {
                long tl = strnlen_user(utitle, (unsigned long)(SYS_GUI_TITLE - 1));
                if (tl < 0) return (uint64_t)-1;
                if (copy_from_user(tbuf, utitle, (unsigned long)tl + 1) != 0) return (uint64_t)-1;
                title = tbuf;
            }
            if (sysgui_create((uint32_t)a1, (uint32_t)a2, title, &va, &win) != 0)
                return (uint64_t)-1;
            return (uint64_t)(int64_t)win;
        }
        case SYS_GUI_COMMIT:
            return (uint64_t)(int64_t)sysgui_commit((int32_t)a1);
        case SYS_GUI_POLL: {
            void* evbuf = (void*)(uintptr_t)a2;
            uint32_t maxev = (uint32_t)a3;
            if (maxev > SYS_GUI_EV_MAX) maxev = SYS_GUI_EV_MAX;
            if (maxev > 0 && !gui_writable_buffer(evbuf, (unsigned long)maxev * SYS_GUI_EV_SZ))
                return (uint64_t)-1;
            return (uint64_t)(int64_t)sysgui_poll((int32_t)a1, evbuf, maxev);
        }
        case SYS_GUI_INFO:
            // 输出结构 fsos_gui_info_t 固定 40 字节 (userland/fsos_gui.h)
            if (!gui_writable_buffer((void*)(uintptr_t)a2, SYS_GUI_INFO_SZ)) return (uint64_t)-1;
            return (uint64_t)(int64_t)sysgui_info((int32_t)a1, (void*)(uintptr_t)a2);
        case SYS_GUI_DESTROY:
            return (uint64_t)(int64_t)sysgui_destroy((int32_t)a1);
        case SYS_GUI_PALETTE: {
            void* rgb = (void*)(uintptr_t)a1;
            uint32_t cnt = (uint32_t)a2;
            if (cnt > 256) cnt = 256;                    // sysgui_palette 内部上限
            if (cnt > 0 && !gui_writable_buffer(rgb, (unsigned long)cnt * 3u)) return (uint64_t)-1;
            return (uint64_t)(int64_t)sysgui_palette(rgb, cnt);
        }
        case SYS_GUI_TEXT: {
            // 文本是用户字符串, 先拷进内核缓冲 (sysgui_text 逐字节读到 NUL)
            const char* us = (const char*)(uintptr_t)a5;
            char text[SYS_GUI_TEXT_MAX];
            long tl = strnlen_user(us, sizeof text);
            if (tl < 0) return (uint64_t)-1;
            if (copy_from_user(text, us, (unsigned long)tl + 1) != 0) return (uint64_t)-1;
            return (uint64_t)(int64_t)sysgui_text((int32_t)a1, (int32_t)a2, (int32_t)a3,
                                                 (uint32_t)a4, text);
        }
        case SYS_GUI_INJECT:
            return (uint64_t)(int64_t)sysgui_inject((int32_t)a1, (int32_t)a2,
                                                    (int32_t)a3, (int32_t)a4, (int32_t)a5);
        case SYS_GUI_RESIZE:
            return (uint64_t)(int64_t)sysgui_resize((int32_t)a1, (int32_t)a2, (int32_t)a3);
        case SYS_NET:
            return (uint64_t)net_service_call(a1, (const char*)(uintptr_t)a2,
                                             (void*)(uintptr_t)a3, a4);
        case SYS_NANOSLEEP: {
            // 阻塞睡眠 (ms = ns/1e6 向上取整), 降低 ring3 忙等 CPU 占用
            uint64_t ns = (uint64_t)a1;
            uint32_t ms = (ns + 999999ULL) / 1000000ULL;
            if (ms == 0) ms = 1;
            sched_sleep(ms);
            return 0;
        }
        default:
            return (uint64_t)-1;
    }
}

// K0-T6: 分发层唯一出口记账 (汇编仍引用 handle_syscall).
uint64_t handle_syscall(uint64_t num, uint64_t a1, uint64_t a2, uint64_t a3,
                        uint64_t a4, uint64_t a5, uint64_t a6) {
    trace_point(TRACE_SYSCALL, sched_current_pid(), num, 0);
    uint64_t ret = handle_syscall_impl(num, a1, a2, a3, a4, a5, a6);
    syscall_stat_note((uint32_t)num, (int64_t)ret);
    return ret;
}
