// hello_c.c - FSOS 用户态 C 程序 (ring3, Phase 1)
//
// 完全由 C + 最小 libc 编写, 通过 syscall 与内核交互, 不链接任何内核符号。
// 演示: 身份(getpid) / 堆(SYS_BRK + malloc) / 文件(open+read) / 多进程(spawn+wait)。
#include "libc.h"

int main(void) {
    printf("=== FSOS userland (C, ring3) pid=%d ===\n", (int)fsos_getpid());
    printf("uptime ticks=%u\n", (unsigned)fsos_ticks());

    // 1) 用户堆: 通过 SYS_BRK 按需映射页面并读写
    char* buf = (char*)malloc(64);
    if (!buf) { puts("malloc FAILED"); return 1; }
    for (int i = 0; i < 63; i++) buf[i] = (char)('A' + (i % 26));
    buf[63] = 0;
    printf("malloc(64) @%x ok: %s\n", (unsigned)(uintptr_t)buf, buf);
    free(buf);

    // 2) 文件: 读取 VFS 上的示例文件
    int64_t fd = fsos_open("hello.txt");
    if (fd >= 0) {
        char rb[80];
        int64_t n = fsos_read(fd, rb, 64);
        if (n > 0 && n < 80) { rb[n] = 0; printf("file read (%d bytes): %s\n", (int)n, rb); }
        fsos_close(fd);
    } else {
        puts("file hello.txt not found (skip)");
    }

    // 3) 多进程: 派生一个子进程并等待它退出。
    //
    // ⚠️ SYS_SPAWN 的语义已修正为"按名字从 ramfs 加载一个原生 ELF, 并创建独立地址空间",
    //    不再是旧版的"克隆调用者镜像(含 .data/.bss)"。这带来两个后果, 都不要改写回去:
    //      a) 旧的子进程识别技巧 (父进程先置 g_spawned=1, 让克隆体继承该标志) 已失效 ——
    //         子进程现在是全新镜像, .bss 归零。若把下面的名字改成"本程序自己",
    //         子进程会重新走父分支并再次派生 -> 无限派生。故该标志与其子分支已删除。
    //      b) 当前 ramfs 中**没有**可供派生的原生 CLI 程序: kernel.c 预置的 hello.elf
    //         是 Linux PIE (ET_DYN), 而原生 elf_load 只接受 ET_EXEC。
    //         因此这里预期返回 -1 —— 这是"找不到名为 child 的程序"的准确报告, 不是缺陷。
    //    要做真实派生演示, 需先往 ramfs 放入一个独立的原生 ET_EXEC 程序 (例如新增一个
    //    userland/*.c 并加入 tools/build_userland.py 的 DEFAULT_PROGRAMS)。
    int64_t pid = fsos_spawn("child");
    if (pid > 0) {
        printf("spawned child pid=%d, waiting...\n", (int)pid);
        fsos_wait(pid);
        puts("child exited; parent continues");
    } else {
        printf("spawn skipped: no native program named 'child' in ramfs (rc=%d)\n", (int)pid);
    }

    puts("userland demo complete (ring3 isolation intact)");
    return 0;
}
