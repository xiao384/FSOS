// fsos_syscall.h - FSOS 用户态系统调用 ABI (冻结接口, Phase 1)
//
// 这是"用户态 libc"的最小种子: 定义与内核 kernel/core/syscall.c 严格对应的
// 调用号与寄存器约定, 并提供内联封装。用户程序只依赖本头文件 + syscall 指令,
// 不链接内核符号, 从而实现"应用与内核解耦"。
//
// 寄存器约定 (与 Linux x86-64 一致, 内核 syscall_entry 按此读取):
//   rax = 调用号
//   rdi = a1, rsi = a2, rdx = a3, r10 = a4, r8 = a5, r9 = a6
//   返回: rax (64 位)
//
// 重要: MinGW x86_64 为 LLP64 —— long 只有 32 位, 而指针/寄存器值 64 位。
//       因此本头文件一律使用 int64_t / intptr_t, 严禁用 long 传指针, 否则高位被截断。
//
// 注意: 本头文件不参与内核构建 (userland/ 不在内核源清单中), 专供用户态程序使用。
#ifndef FSOS_SYSCALL_H
#define FSOS_SYSCALL_H

#include <stdint.h>

// ---- 调用号 (冻结, 与 kernel/core/syscall.h 一一对应, 不得随意变更) ----
#define FSOS_SYS_NULL        0U   // 测试: 返回固定值 0x12345678
#define FSOS_SYS_WRITE       1U   // write(buf, len)         -> 写出字节数
#define FSOS_SYS_GET_TICKS   2U   // get_ticks()            -> 毫秒
#define FSOS_SYS_WRITE_MSG   3U   // write_msg(idx)         -> 0 (预置消息, 位置无关代码用)
#define FSOS_SYS_EXIT        4U   // exit(code)             -> 不返回
#define FSOS_SYS_OPEN        5U   // open(name)             -> fd (>=3) 或负错误
#define FSOS_SYS_READ        6U   // read(fd, buf, len)     -> 读入字节数
#define FSOS_SYS_CLOSE       7U   // close(fd)              -> 0
#define FSOS_SYS_GETPID      8U   // getpid()               -> pid
#define FSOS_SYS_LSEEK       9U   // lseek(fd, off, whence) -> 新位置
#define FSOS_SYS_FSTAT       10U  // fstat(fd)              -> 文件大小
#define FSOS_SYS_LIST        11U  // list(buf, len)         -> 列出文件名到 buf
#define FSOS_SYS_SPAWN       12U  // spawn(name)            -> 子进程 pid
#define FSOS_SYS_WAIT        13U  // wait(pid)              -> 0
#define FSOS_SYS_LINUX_EXEC  14U  // linux_exec(path)       -> pid (Linux ELF)
#define FSOS_SYS_BRK         15U  // brk(addr)              -> 新断点 (addr=0 查询; 用户堆)
// ---- Phase 2: ring3 图形服务器 ----
#define FSOS_SYS_GUI_CREATE  16U
#define FSOS_SYS_GUI_COMMIT  17U
#define FSOS_SYS_GUI_POLL    18U
#define FSOS_SYS_GUI_INFO    19U
#define FSOS_SYS_GUI_DESTROY 20U
#define FSOS_SYS_GUI_PALETTE 21U
#define FSOS_SYS_GUI_TEXT    22U
#define FSOS_SYS_GUI_INJECT  23U  // gui_inject(win,type,a,b,c)  -> 0 (测试: 事件入队)
#define FSOS_SYS_NANOSLEEP   24U  // nanosleep(ns)             -> 0 (阻塞睡眠)
#define FSOS_SYS_NET         25U  // net(op,input,output,cap)  -> bytes or negative error
#define FSOS_SYS_GUI_RESIZE  26U  // gui_resize(win,w,h)       -> 0 (重分配客户区表面)
#define FSOS_NET_STATUS 0U
#define FSOS_NET_DHCP   1U
#define FSOS_NET_UP     2U
#define FSOS_NET_DOWN   3U
#define FSOS_NET_DNS    4U
#define FSOS_NET_PING   5U
#define FSOS_NET_HTTP   6U
#define FSOS_NET_OUTPUT_MAX 4096U

// ---- 通用调用封装 (int64_t: LLP64 下 long 仅 32 位, 不可用于指针) ----
static inline int64_t fsos_syscall0(uint64_t n) {
    int64_t r; __asm__ volatile("syscall" : "=a"(r) : "a"(n) : "rcx", "r11", "memory"); return r;
}
static inline int64_t fsos_syscall1(uint64_t n, int64_t a1) {
    int64_t r; __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a1) : "rcx", "r11", "memory"); return r;
}
static inline int64_t fsos_syscall2(uint64_t n, int64_t a1, int64_t a2) {
    int64_t r; __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a1), "S"(a2) : "rcx", "r11", "memory"); return r;
}
static inline int64_t fsos_syscall3(uint64_t n, int64_t a1, int64_t a2, int64_t a3) {
    int64_t r; __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a1), "S"(a2), "d"(a3) : "rcx", "r11", "memory"); return r;
}
static inline int64_t fsos_syscall4(uint64_t n, int64_t a1, int64_t a2, int64_t a3, int64_t a4) {
    register int64_t r10 __asm__("r10") = a4;
    int64_t r; __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10) : "rcx", "r11", "memory"); return r;
}
// 5 参数: a4->r10, a5->r8 (内核 syscall_entry 按此读取 a5/a6)
static inline int64_t fsos_syscall5(uint64_t n, int64_t a1, int64_t a2, int64_t a3, int64_t a4, int64_t a5) {
    register int64_t r10 __asm__("r10") = a4;
    register int64_t r8  __asm__("r8")  = a5;
    int64_t r; __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10), "r"(r8) : "rcx", "r11", "memory"); return r;
}

// 指针 -> 64 位寄存器值 (避免 LLP64 下的 long 截断)
#define FSOS_PTR(p) ((int64_t)(intptr_t)(p))
#define FSOS_SYS_SHELL 27U
static inline int64_t fsos_shell(uint64_t op, void* data, uint64_t cap) {
    return fsos_syscall3(FSOS_SYS_SHELL, (int64_t)op, FSOS_PTR(data), (int64_t)cap);
}

// ---- libc 雏形 (静态内联, 无外部依赖) ----
static inline int64_t fsos_write(const char* buf, uint64_t len) { return fsos_syscall2(FSOS_SYS_WRITE, FSOS_PTR(buf), (int64_t)len); }
static inline void    fsos_exit(int code) { (void)fsos_syscall1(FSOS_SYS_EXIT, (int64_t)code); for (;;) { } }
static inline int64_t fsos_getpid(void)   { return fsos_syscall0(FSOS_SYS_GETPID); }
static inline int64_t fsos_ticks(void)    { return fsos_syscall0(FSOS_SYS_GET_TICKS); }
static inline int64_t fsos_open(const char* name) { return fsos_syscall1(FSOS_SYS_OPEN, FSOS_PTR(name)); }
static inline int64_t fsos_read(int64_t fd, void* buf, int64_t len) { return fsos_syscall3(FSOS_SYS_READ, fd, FSOS_PTR(buf), len); }
static inline int64_t fsos_close(int64_t fd) { return fsos_syscall1(FSOS_SYS_CLOSE, fd); }
// 列出 ramfs 文件名到 buf (以 '\n' 分隔), 返回写入字节数 (或负错误)
static inline int64_t fsos_list(char* buf, int64_t len) { return fsos_syscall2(FSOS_SYS_LIST, FSOS_PTR(buf), len); }
static inline int64_t fsos_spawn(const char* name) { return fsos_syscall1(FSOS_SYS_SPAWN, FSOS_PTR(name)); }
static inline int64_t fsos_wait(int64_t pid) { return fsos_syscall1(FSOS_SYS_WAIT, pid); }
// 用户堆断点: addr=0 查询当前断点; 否则扩展堆并返回新断点 (失败返回负值)
static inline int64_t fsos_brk(int64_t addr) { return fsos_syscall1(FSOS_SYS_BRK, addr); }
// 阻塞睡眠 ns 纳秒 (降低忙等 CPU 占用)
static inline int64_t fsos_nanosleep(uint64_t ns) { return fsos_syscall1(FSOS_SYS_NANOSLEEP, (int64_t)ns); }
// Input must be a NUL-terminated host/URL shorter than 512 bytes (or NULL for
// status/DHCP/up/down). Output is up to 4096 bytes, with no NUL guarantee.
static inline int64_t fsos_net(uint64_t op, const char* input, void* output, uint64_t cap) {
    return fsos_syscall4(FSOS_SYS_NET, (int64_t)op, FSOS_PTR(input), FSOS_PTR(output), (int64_t)cap);
}
// 测试用: 向自己的窗口注入合成事件, 验证事件路由管线
static inline int64_t fsos_gui_inject(int64_t win, int32_t type, int32_t a, int32_t b, int32_t c) {
    return fsos_syscall5(FSOS_SYS_GUI_INJECT, win, (int64_t)type, (int64_t)a, (int64_t)b, (int64_t)c);
}

// 计算 C 字符串长度 (用户态无 libc 时的最小 helper)
static inline uint64_t fsos_strlen(const char* s) { uint64_t n = 0; while (s && s[n]) n++; return n; }
// write 字符串
static inline int64_t fsos_puts(const char* s) { return fsos_write(s, fsos_strlen(s)); }

#endif // FSOS_SYSCALL_H
