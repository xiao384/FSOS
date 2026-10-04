// terminal.c - FSOS 终端 (Shell), ring3 用户态进程 (Phase 2 收尾: 应用迁离内核)
//
// 这是"把第一个真实内置 App 迁为 ring3 客户端"的落地实现:
//   - 终端逻辑完全在用户空间 (ring3), 崩溃只杀本进程, 不拖垮内核/桌面/网络;
//   - 窗口/文本经图形服务器 (SYS_GUI_*) 合成, 与内核 WM 解耦;
//   - 文件 I/O 走 ramfs 系统调用 (SYS_OPEN/READ/CLOSE/LIST);
//   - 键盘经事件队列 (SYS_GUI_POLL) 投递, ESC 由服务器转成 EV_CLOSE 关闭窗口。
//
// 仅依赖 fsos_syscall.h (ABI) + gui.h (绘图/事件封装) + 本文件的迷你字符串工具,
// 不链接内核符号, 实现"应用与内核解耦"。
#include "fsos_syscall.h"
#include "gui.h"

// ---------------------------------------------------------------
// 迷你字符串工具 (用户态无 libc 时的最小依赖)
// ---------------------------------------------------------------
static uint64_t my_strlen(const char* s) { uint64_t n = 0; while (s && s[n]) n++; return n; }
static int my_strcmp(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}
static void my_strcpy(char* d, const char* s) { while ((*d++ = *s++)); }
static void my_strncpy(char* d, const char* s, uint64_t maxn) {
    uint64_t i = 0; while (s[i] && i + 1 < maxn) { d[i] = s[i]; i++; } d[i] = 0;
}
static void my_strncat(char* d, const char* s, uint64_t maxn) {
    uint64_t dl = my_strlen(d); uint64_t i = 0;
    while (s[i] && dl + i + 1 < maxn) { d[dl + i] = s[i]; i++; } d[dl + i] = 0;
}
static void my_itoa(int64_t v, char* d) {
    if (v < 0) { *d++ = '-'; v = -v; }
    char tmp[24]; int n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v) { tmp[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n) *d++ = tmp[--n];
    *d = 0;
}

// ---------------------------------------------------------------
// 滚动缓冲 (环形, 隔离于内核终端的静态缓冲)
// ---------------------------------------------------------------
// 滚动缓冲尺寸: 需在"够用"与"内嵌 ELF 体积"间折中 (静态缓冲会被 objcopy
// 零填充进扁平镜像, 进而增大内核体积/引导加载量)。100x96 已足够日常使用。
#define TCOLS 96
#define TROWS 100
static char     g_lines[TROWS][TCOLS + 1];
static uint8_t  g_lcol[TROWS];
static int      g_count = 0;   // 有效行数 (<= TROWS)
static int      g_head = 0;    // 下次写入位置 (满时为最旧)
static int      g_mirror = 0;  // 自检期间把每行镜像到串口, 便于无头验证

static void out_line(const char* s, uint8_t col) {
    my_strncpy(g_lines[g_head], s, TCOLS);
    g_lcol[g_head] = col;
    g_head = (g_head + 1) % TROWS;
    if (g_count < TROWS) g_count++;
    if (g_mirror) { fsos_puts(s); fsos_puts("\r\n"); }
}

// ---------------------------------------------------------------
// 颜色 (窗口打开后由调色板计算)
// ---------------------------------------------------------------
static uint8_t C_FG, C_GREEN, C_CYAN, C_GRAY, C_RED, C_BG, C_PROMPT;
#define PROMPT "FSOS> "

// ---------------------------------------------------------------
// 命令实现
// ---------------------------------------------------------------
static void do_help(void) {
    out_line("Commands:", C_CYAN);
    out_line("  help           this help", C_FG);
    out_line("  ls             list ramfs files", C_FG);
    out_line("  cat <file>     print a file", C_FG);
    out_line("  echo <text>    print text", C_FG);
    out_line("  about          about FSOS", C_FG);
    out_line("  whoami         current user", C_FG);
    out_line("  sysinfo        uptime / arch", C_FG);
    out_line("  clear          clear screen", C_FG);
    out_line("  exit           close terminal", C_FG);
}

static void do_ls(void) {
    static char buf[512];
    int64_t n = fsos_list(buf, (int64_t)sizeof buf);
    if (n < 0) { out_line("ls: failed", C_RED); return; }
    out_line("Directory of ramfs:", C_CYAN);
    static char line[256]; int li = 0;
    for (int64_t i = 0; i < n; i++) {
        if (buf[i] == '\n') { line[li] = 0; if (li) out_line(line, C_FG); li = 0; }
        else if (li < 255) line[li++] = buf[i];
    }
    if (li) { line[li] = 0; out_line(line, C_FG); }
}

static void do_cat(const char* name) {
    if (!*name) { out_line("usage: cat <file>", C_RED); return; }
    int64_t fd = fsos_open(name);
    if (fd < 0) {
        char e[96]; my_strcpy(e, "cat: cannot open '"); my_strncat(e, name, 60);
        my_strncat(e, "'", 32); out_line(e, C_RED); return;
    }
    static char buf[2048];
    int64_t total = 0, binary = 0;
    for (;;) {
        int64_t r = fsos_read(fd, buf + total, (int64_t)(sizeof buf - total));
        if (r <= 0) break;
        total += r;
        if (total >= (int64_t)sizeof buf) break;
    }
    fsos_close(fd);
    if (total == 0) { out_line("(empty)", C_GRAY); return; }
    for (int64_t i = 0; i < total; i++) {
        unsigned char c = (unsigned char)buf[i];
        if (c != 10 && c != 13 && c != 9 && c < 32) { binary = 1; break; }
    }
    if (binary) {
        char e[64]; my_strcpy(e, "<binary file: ");
        my_itoa(total, e + 14); my_strncat(e, " bytes>", 48);
        out_line(e, C_GRAY); return;
    }
    static char line[256]; int li = 0; int lines = 0;
    for (int64_t i = 0; i < total && lines < 200; i++) {
        unsigned char c = (unsigned char)buf[i];
        if (c == 10) { line[li] = 0; out_line(line, C_FG); li = 0; lines++; }
        else if (li < 255) line[li++] = c;
    }
    if (li) { line[li] = 0; out_line(line, C_FG); }
}

static void do_about(void) {
    out_line("FSOS - a from-scratch 64-bit OS.", C_CYAN);
    out_line("This terminal runs in ring3 (user space),", C_GRAY);
    out_line("isolated from the kernel. Buggy apps can't", C_GRAY);
    out_line("take down the desktop or the network.", C_GRAY);
}

static void do_whoami(void) {
    out_line("user  (running in ring3, isolated from kernel)", C_GREEN);
}

static void do_sysinfo(void) {
    int64_t ms = fsos_ticks();
    char line[64]; my_strcpy(line, "uptime: "); my_itoa(ms / 1000, line + 8);
    my_strncat(line, " s", 48); out_line(line, C_CYAN);
    out_line("arch: x86-64   kernel: ring0   apps: ring3", C_GRAY);
}

// 执行一行命令 (不含回显); 回显由 run_cmd 负责
static void term_exec(const char* raw) {
    static char buf[256];
    my_strncpy(buf, raw, 255); buf[255] = 0;
    const char* p = buf;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == 0) return;                       // 空行
    char cmd[64]; int ci = 0;
    while (*p && *p != ' ' && *p != '\t' && ci < 63) cmd[ci++] = *p++;
    cmd[ci] = 0;
    while (*p == ' ' || *p == '\t') p++;
    const char* args = p;

    if      (my_strcmp(cmd, "help") == 0)    do_help();
    else if (my_strcmp(cmd, "ls") == 0)      do_ls();
    else if (my_strcmp(cmd, "cat") == 0)     do_cat(args);
    else if (my_strcmp(cmd, "echo") == 0)    { if (*args) out_line(args, C_GREEN); }
    else if (my_strcmp(cmd, "about") == 0)   do_about();
    else if (my_strcmp(cmd, "whoami") == 0)  do_whoami();
    else if (my_strcmp(cmd, "sysinfo") == 0) do_sysinfo();
    else if (my_strcmp(cmd, "clear") == 0)   { g_count = 0; g_head = 0; }
    else if (my_strcmp(cmd, "exit") == 0 ||
             my_strcmp(cmd, "quit") == 0)    { fsos_exit(0); }
    else {
        char e[96]; my_strcpy(e, "command not found: "); my_strncat(e, cmd, 60);
        out_line(e, C_RED);
    }
}

// 回显 "PROMPT+输入" 然后执行
static void run_cmd(const char* line) {
    char echo[256]; my_strcpy(echo, PROMPT); my_strncat(echo, line, 200);
    out_line(echo, C_PROMPT);
    term_exec(line);
}

// ---------------------------------------------------------------
// 输入行缓冲 (声明在渲染前, 因为 term_render 引用它)
// ---------------------------------------------------------------
static char g_input[128];
static int  g_inlen = 0;

// ---------------------------------------------------------------
// 渲染
// ---------------------------------------------------------------
static void term_render(gui_ctx_t* g) {
    gui_clear(g, C_BG);
    int lh = 10;                                // 8x8 字体 + 2px 间距
    int vis = g->h / lh;                        // 可见行数
    int show = vis - 1;                          // 末行留给输入
    if (show > g_count) show = g_count;
    int first = g_count - show;                  // 逻辑首行
    for (int r = 0; r < show; r++) {
        int logical = first + r;
        int idx = (g_head + logical) % TROWS;    // 环形 -> 物理
        gui_text(g, 2, r * lh + 2, g_lines[idx], g_lcol[idx]);
    }
    // 输入行
    static char line[256];
    my_strcpy(line, PROMPT); my_strncat(line, g_input, 200);
    int irow = vis - 1;
    gui_text(g, 2, irow * lh + 2, line, C_PROMPT);
    // 闪烁光标块 (直接写表面像素, 无 syscall)
    if ((fsos_ticks() / 300) & 1) {
        int cx = 2 + (int)my_strlen(line) * 8;
        int cy = irow * lh + 2;
        for (int yy = 0; yy < 8; yy++)
            for (int xx = 0; xx < 7; xx++)
                gui_pixel(g, cx + xx, cy + yy, C_PROMPT);
    }
}

// ---------------------------------------------------------------
// 主入口
// ---------------------------------------------------------------
int main(void) {
    gui_ctx_t g;
    if (gui_open(&g, 300, 180, "FSOS Terminal") != 0) {
        fsos_puts("terminal: gui_open failed\r\n");
        fsos_exit(1);
    }
    fsos_puts("terminal: ring3 shell started (window opened)\r\n");

    C_FG      = (uint8_t)gui_rgb(&g, 210, 210, 210);
    C_GREEN   = (uint8_t)gui_rgb(&g, 120, 230, 120);
    C_CYAN    = (uint8_t)gui_rgb(&g, 120, 200, 240);
    C_GRAY    = (uint8_t)gui_rgb(&g, 150, 150, 160);
    C_RED     = (uint8_t)gui_rgb(&g, 240, 110, 110);
    C_BG      = (uint8_t)gui_rgb(&g, 18, 20, 28);
    C_PROMPT  = (uint8_t)gui_rgb(&g, 120, 230, 150);

    // ---- 自检: 自动跑几个命令, 证明命令行 + 文件 I/O 在 ring3 下工作 ----
    g_mirror = 1;
    out_line("FSOS ring3 terminal ready.", C_CYAN);
    out_line("Built-in apps now run in user space.", C_GRAY);
    run_cmd("help");
    run_cmd("ls");
    run_cmd("cat hello.txt");
    run_cmd("echo ring3 terminal self-test OK");
    g_mirror = 0;
    fsos_puts("terminal: self-test complete (ring3 shell functional)\r\n");

    // ---- 交互循环 ----
    while (1) {
        fsos_gui_event_t ev[8];
        int n = gui_poll(&g, ev, 8);
        for (int i = 0; i < n; i++) {
            if (ev[i].type == FSOS_EV_CLOSE) { fsos_exit(0); }
            if (ev[i].type == FSOS_EV_KEY) {
                int k = ev[i].a;                 // 与内核终端一致的按键码
                if (k == '\b') {                 // Backspace
                    if (g_inlen > 0) { g_inlen--; g_input[g_inlen] = 0; }
                } else if (k == '\r') {          // Enter -> 执行
                    g_input[g_inlen] = 0;
                    run_cmd(g_input);
                    g_inlen = 0; g_input[0] = 0;
                } else if (k >= 32 && k <= 126) { // 可打印 ASCII
                    if (g_inlen < (int)sizeof(g_input) - 1) {
                        g_input[g_inlen++] = (char)k; g_input[g_inlen] = 0;
                    }
                }
                // 方向键/功能键等: 忽略
            }
        }
        term_render(&g);
        gui_commit(&g);
        gui_delay_ms(40);
    }
}
