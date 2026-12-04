// linux.h - Linux 二进制兼容层 (Linuxulator) 接口
//
// 让 FSOS 能加载并运行 Linux x86-64 用户态 ELF (当前目标: 控制台程序子集,
// 优先支持 PIE/ET_DYN 静态链接二进制)。实现见 linux.c。
#ifndef LINUX_H
#define LINUX_H

#include <stdint.h>
#include "vfs.h"
#include "linux_caps.h"

#define LINUX_FD_MAX     64
#define LINUX_FD_SERIAL  -2   // fd 映射到宿主串口/键盘
#define LINUX_FD_TTY     -3   // fd 映射到 FSOS GUI 终端窗口 (0/1/2 默认)
#define LINUX_FD_NONE    -1

// P0.2 (port_namespace): 端口句柄编码段 5000..13191
// 编码 v = -(5000 + slot*1024 + gen), slot∈[0,8), gen∈[1,1023]。
// 与既有 1000/2000/3000/4000 四段无交集; 禁止并入 LINUX_FD_IS_SOCKETLIKE。
#define LINUX_FD_PORT_BASE     5000
#define PORT_HANDLE_SLOT_MAX   8
#define PORT_HANDLE_GEN_BITS   10
#define PORT_HANDLE_GEN_MAX    1023
#define PORT_HANDLE_STRIDE     1024

// 管道 fd 编码: -(LINUX_FD_PIPE_BASE + idx*2 + is_write)
#define LINUX_FD_PIPE_BASE   1000
#define LINUX_PIPE_MAX      4
#define LINUX_FD_IS_PIPE(v)  ((v) <= -LINUX_FD_PIPE_BASE && (v) > -(LINUX_FD_PIPE_BASE + LINUX_PIPE_MAX * 2))
#define LINUX_PIPE_IDX(v)    ((-(v) - LINUX_FD_PIPE_BASE) >> 1)
#define LINUX_PIPE_IS_W(v)   (((-(v) - LINUX_FD_PIPE_BASE) & 1) != 0)

// per-process Linux 上下文 (brk/mmap 游标隔离 + cwd + 文件描述符表)
typedef struct {
    int      pid;
    int      in_use;       // 1=已登记的 Linux 进程
    uint64_t brk;          // 当前 brk 断点
    uint64_t mmap_next;    // 下一个 mmap 分配地址
    char     cwd[VFS_PATH_MAX];          // 当前工作目录 (绝对路径)
    int      fds[LINUX_FD_MAX];          // -1 空闲; TTY/SERIAL=终端/串口; 管道见 LINUX_FD_IS_PIPE; >=0 → vfs 句柄
    int      fd_flags[LINUX_FD_MAX];     // descriptor flags (FD_CLOEXEC)
    int      fd_status[LINUX_FD_MAX];    // open-file status (access mode, O_NONBLOCK)
    int      ppid;                       // 父进程 pid (wait4 用)
    int      exit_status;                // 退出状态 (wait4 读取)
    int      is_thread;                  // 1=线程 ctx (共享父进程页表, 复制 fd/cwd 副本)
    int      tty_owner;                  // GUI 终端拥有者 PID; -1 使用旧内核终端
} linux_ctx_t;

// 从 FSOS 文件系统按名加载一个 Linux ELF 并作为 ring3 用户进程启动。
// 成功返回新进程 pid (>0), 失败返回负错误码:
//   -1 内存不足  -2 文件不存在  -3 非合法 Linux ELF
//   -4 仅支持 PIE(ET_DYN)  -5 页表创建失败  -6 物理帧耗尽
int  linux_exec(const char* path);

// 阶段6: 从磁盘原始区 (LBA_BIGBIN) 加载大二进制 (静态 busybox) 并启动。
// argv 为内核态字符串数组 (argv[0] 可为 "busybox"); 成功返回 pid, 失败返回负错误码。
int  linux_exec_big(const char* const* argv, int argc);

// T1.9: 以显式 argv/envp 启动 Linux ELF (经 blob+elf_loader+linux_ld)。
// envp 中的 LD_LIBRARY_PATH 会被解析并叠加到依赖搜索路径; 成功返回 pid, 失败返回负码。
int  linux_execve_argv(const char* path, const char* const* argv, int argc,
                       const char* const* envp, int envc);

// TTY 调试开关: 为 1 时把 Linux 进程写入终端的字节转储到串口 (终端命令 ttydbg 切换)
extern int g_linux_tty_dbg;

// 启动期确保 FS 中存在 HELLO.ELF (内嵌于内核的 Linuxulator 演示程序)。
void linux_ensure_hello(void);
// 可选自检: 若宏 LINUX_SELFTEST 开启, 自动运行 HELLO.ELF 并向串口打印结果。
void linux_selftest(void);

// Linux 系统调用分发 (由 syscall.c 在 is_linux 进程中转发至此)。
// Linux x86-64 ABI: rax=号, rdi,rsi,rdx,r10,r8,r9 = 参数。
uint64_t linux_syscall(uint64_t num, uint64_t a1, uint64_t a2, uint64_t a3,
                       uint64_t a4, uint64_t a5, uint64_t a6);

// per-process 上下文管理
linux_ctx_t* linux_ctx_current(void);       // 取当前 Linux 进程 ctx (无则返回 NULL)
void         linux_ctx_free(int pid);
void         linux_ctx_free_current(void);   // 当前进程退出时回收 ctx
int          linux_set_tty_owner(int pid, int owner);
int          linux_set_cwd_of(int pid, const char* cwd);
void         linux_terminate_tty(int owner);
int          linux_fd_poll(int value, int events);

// 上报 Linuxulator 当前真实支撑能力位 (由 linux_caps_get 调用, 供 chrome.c 门控)
void linux_caps_probe(linux_caps_t* out);

#endif // LINUX_H
