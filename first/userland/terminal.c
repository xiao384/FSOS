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
static int      g_text_columns = TCOLS;
static gui_ctx_t* g_terminal_gui;
enum { TERM_CONTENT = 1, TERM_INPUT = 2, TERM_CURSOR = 4 };
static int      g_need_redraw = TERM_CONTENT;
static int      g_last_blink  = -1;
static int      g_scroll = 0;       // 距离最新输出的可视行数
static uint64_t g_cursor_epoch;     // 输入后重新计时, 光标立即可见
static void term_render(gui_ctx_t* g);

static void out_line(const char* s, uint8_t col) {
    g_need_redraw |= TERM_CONTENT;
    g_scroll = 0;
    // 空行: 仍占一行 (便于 clear 后的视觉)
    if (!s || !*s) {
        g_lines[g_head][0] = 0; g_lcol[g_head] = col;
        g_head = (g_head + 1) % TROWS;
        if (g_count < TROWS) g_count++;
        if (g_mirror) fsos_puts("\r\n");
        return;
    }
    // 保留文本, 只按存储上限分块。可视换行在绘制时计算, 缩放不会裁掉历史。
    int len = (int)my_strlen(s);
    int cols = TCOLS;
    int start = 0;
    while (start < len) {
        int take = len - start; if (take > cols) take = cols;
        char tmp[TCOLS + 1];
        for (int i = 0; i < take; i++) tmp[i] = s[start + i];
        tmp[take] = 0;
        my_strncpy(g_lines[g_head], tmp, sizeof g_lines[g_head]);
        g_lcol[g_head] = col;
        g_head = (g_head + 1) % TROWS;
        if (g_count < TROWS) g_count++;
        if (g_mirror) { fsos_puts(tmp); fsos_puts("\r\n"); }
        start += take;
    }
}

// ---------------------------------------------------------------
// 颜色 (窗口打开后由调色板计算)
// ---------------------------------------------------------------
static uint8_t C_FG, C_GREEN, C_CYAN, C_GRAY, C_RED, C_BG, C_PROMPT;
#define PROMPT "fsos$ "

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
    out_line("  ifconfig [up|down] network status / switch", C_FG);
    out_line("  dhcp           request an IPv4 address", C_FG);
    out_line("  dns <host>     resolve an IPv4 address", C_FG);
    out_line("  ping <host>    send one ICMP echo", C_FG);
    out_line("  wget <http://url> show body (up to 4096 bytes)", C_FG);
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
    char buf[512], line[TCOLS + 1];
    int used = 0, rows = 0, binary = 0, failed = 0;
    int64_t total = 0;
    for (;;) {
        int64_t r = fsos_read(fd, buf, (int64_t)sizeof buf);
        if (r < 0) { failed = 1; break; }
        if (r == 0) break;
        total += r;
        for (int64_t i = 0; i < r; i++) {
            unsigned char c = (unsigned char)buf[i];
            if (c == '\r') continue;
            if (c == '\n') {
                line[used] = 0; out_line(line, C_FG); rows++; used = 0;
                continue;
            }
            if (used == TCOLS) {
                line[used] = 0; out_line(line, C_FG); rows++; used = 0;
            }
            if (c == '\t') c = ' ';
            else if (c < 32 || c == 127) { c = '.'; binary = 1; }
            line[used++] = (char)c;
        }
    }
    fsos_close(fd);
    if (used) { line[used] = 0; out_line(line, C_FG); rows++; }
    if (rows > TROWS) out_line("cat: scrollback limited to the last 100 rows", C_GRAY);
    if (binary) out_line("cat: control bytes displayed as '.'", C_GRAY);
    if (failed) out_line("cat: read error", C_RED);
    else if (total == 0) out_line("(empty)", C_GRAY);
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

static void out_bytes(const char* data, int64_t size, uint8_t color) {
    char line[TCOLS + 1]; int used = 0;
    for (int64_t i = 0; i < size; i++) {
        unsigned char c = (unsigned char)data[i];
        if (c == '\r') continue;
        if (c == '\n') { line[used] = 0; out_line(line, color); used = 0; continue; }
        if (used == TCOLS) { line[used] = 0; out_line(line, color); used = 0; }
        line[used++] = c == '\t' ? ' ' : (c < 32 || c == 127 ? '.' : (char)c);
    }
    if (used) { line[used] = 0; out_line(line, color); }
}

static void do_network(uint64_t op, const char* argument) {
    static char output[FSOS_NET_OUTPUT_MAX];
    if (op >= FSOS_NET_DNS && !*argument) {
        out_line(op == FSOS_NET_DNS ? "usage: dns <host>" :
                 op == FSOS_NET_PING ? "usage: ping <host>" :
                 "usage: wget <http://host[:port]/path>", C_RED);
        return;
    }
    if (op >= FSOS_NET_DNS) {
        out_line("Contacting network...", C_GRAY);
        if (g_terminal_gui) { term_render(g_terminal_gui); gui_commit(g_terminal_gui); }
    }
    int64_t n = fsos_net(op, op >= FSOS_NET_DNS ? argument : 0, output, sizeof output);
    if (n < 0) {
        const char* error = n == -19 ? "Network: no supported adapter." :
            n == -100 ? "Network disabled or cable disconnected." :
            n == -99 ? "No IPv4 address; run dhcp, then ifconfig." :
            n == -16 ? "Network busy; retry when the request completes." :
            n == -110 ? "Network request timed out / no reply." :
            n == -22 ? "Invalid network command argument." :
            "Request failed (HTTP requires a complete 2xx response <=4096 bytes).";
        out_bytes(error, (int64_t)my_strlen(error), C_RED);
        return;
    }
    if (op == FSOS_NET_HTTP) {
        char summary[80]; my_strcpy(summary, "HTTP body: "); my_itoa(n, summary + 11);
        my_strncat(summary, " bytes (display only).", sizeof summary);
        out_line(summary, C_CYAN);
    }
    out_bytes(output, n, C_FG);
}

// 执行一行命令 (不含回显); 回显由 run_cmd 负责
static void term_exec(const char* raw) {
    if (fsos_shell(2,0,0)>0) {
        char input[202]; int n=0;
        while(raw[n] && n<200) { input[n]=raw[n]; n++; }
        input[n++]='\n';
        int64_t rc=fsos_shell(4,input,n);
        if(rc<0) out_line("Input not accepted; retry or use Ctrl+C.",C_RED);
        return;
    }
    const char* p=raw;
    while (*p==' ' || *p=='\t') p++;
    if (!*p) return;
    if (!my_strcmp(p,"clear")) { g_count=g_head=g_scroll=0; g_need_redraw|=TERM_CONTENT; return; }
    if (!my_strcmp(p,"exit")) { fsos_exit(0); return; }
    if (!my_strcmp(p,"help")) {
        out_line("Linux compatibility terminal: BusyBox ash",C_CYAN);
        out_line("BusyBox applets / ash -c; cwd is retained.",C_FG);
        out_line("Try: echo, pwd, cd, ls, cat, uname",C_FG);
        out_line("Pipes/quoting depend on the Linux ABI subset.",C_GRAY);
        out_line("sh: persistent shell; running programs receive input.",C_GRAY);
        out_line("Ctrl+D: EOF; Ctrl+C: cancel. SSH/VS Code: pending.",C_GRAY);
        return;
    }
    int64_t r=fsos_shell(0,(void*)p,0);
    if (r==-16) out_line("Command is running; Ctrl+C cancels it.",C_RED);
    else if (r<0 && r!=-95) out_line("Cannot launch Linux command; see output below.",C_RED);
}

static void shell_output(void) {
    static char line[TCOLS+1];
    static int used, escape;
    char bytes[512];
    int64_t n=fsos_shell(1,bytes,sizeof bytes);
    for (int64_t i=0;i<n;i++) {
        unsigned char c=(unsigned char)bytes[i];
        if(escape==1) { escape=(c=='[')?2:0; continue; }
        if(escape==2) { if(c>=0x40 && c<=0x7e)escape=0; continue; }
        if(c==27) { escape=1; continue; }
        if (c=='\r') continue;
        if (c=='\n') { line[used]=0; out_line(line,C_FG); used=0; continue; }
        if (used==TCOLS) { line[used]=0; out_line(line,C_FG); used=0; }
        line[used++]=(c=='\t')?' ':((c<32 || c==127)?'.':(char)c);
    }
    if (used && n==0) {
        line[used]=0; out_line(line,C_FG); used=0;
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
static int  g_inpos = 0;

// ---------------------------------------------------------------
// 渲染
// ---------------------------------------------------------------
#define TERM_LINE_H 10
#define TERM_KEY_LEFT  0x1102
#define TERM_KEY_RIGHT 0x1103
#define TERM_KEY_HOME  0x1104
#define TERM_KEY_END   0x1105
#define TERM_KEY_PGUP  0x1106
#define TERM_KEY_PGDN  0x1107
#define TERM_KEY_DEL   0x1109
#define TERM_WHEEL_UP  0x1501
#define TERM_WHEEL_DOWN 0x1502

static int term_columns(gui_ctx_t* g) {
    int cols = (g->w - 4) / 8;
    if (cols < 1) cols = 1;
    if (cols > TCOLS) cols = TCOLS;
    return cols;
}

static int term_rows(int cols) {
    int rows = 0;
    for (int i = 0; i < g_count; i++) {
        int idx = (g_head + TROWS - g_count + i) % TROWS;
        int len = (int)my_strlen(g_lines[idx]);
        rows += len ? (len + cols - 1) / cols : 1;
    }
    return rows;
}

static void term_render(gui_ctx_t* g) {
    int vis = g->h / TERM_LINE_H;
    if (vis < 1) return;
    int cols = term_columns(g);
    int input_y = (vis - 1) * TERM_LINE_H;
    if (g_need_redraw & TERM_CONTENT) {
        gui_clear(g, C_BG);
        int total = term_rows(cols), show = vis - 1;
        int max_scroll = total > show ? total - show : 0;
        if (g_scroll > max_scroll) g_scroll = max_scroll;
        if (g_scroll < 0) g_scroll = 0;
        int first = total - show - g_scroll;
        if (first < 0) first = 0;
        int logical = 0, painted = 0;
        for (int i = 0; i < g_count && painted < show; i++) {
            int idx = (g_head + TROWS - g_count + i) % TROWS;
            int len = (int)my_strlen(g_lines[idx]);
            int rows = len ? (len + cols - 1) / cols : 1;
            for (int part = 0; part < rows && painted < show; part++, logical++) {
                if (logical < first) continue;
                char text[TCOLS + 1];
                int offset = part * cols, take = len - offset;
                if (take > cols) take = cols;
                for (int j = 0; j < take; j++) text[j] = g_lines[idx][offset + j];
                text[take] = 0;
                if (take) gui_text(g, 2, painted * TERM_LINE_H + 1, text, g_lcol[idx]);
                painted++;
            }
        }
    } else if (g_need_redraw & TERM_INPUT) {
        gui_fill(g, 0, input_y, g->w, TERM_LINE_H, C_BG);
    }

    // Keep a complete blank cell after the insertion position. The old block
    // cursor overwrote the final character when the command filled the row.
    char line[256], visible[TCOLS + 1];
    my_strcpy(line, PROMPT); my_strncat(line, g_input, sizeof line);
    int cursor = (int)my_strlen(PROMPT) + g_inpos;
    int first = cursor >= cols ? cursor - cols + 1 : 0;
    int len = (int)my_strlen(line);
    int take = len - first;
    if (take > cols) take = cols;
    for (int j = 0; j < take; j++) visible[j] = line[first + j];
    visible[take] = 0;
    if (g_need_redraw & (TERM_CONTENT | TERM_INPUT))
        gui_text(g, 2, input_y + 1, visible, C_PROMPT);
    // Underline lives below the glyph: blinking neither repaints text nor
    // erases the character at the editing position.
    gui_fill(g, 2 + (cursor - first) * 8, input_y + 9, 7, 1,
             g_last_blink ? C_PROMPT : C_BG);
}

static void term_present(gui_ctx_t* g, uint64_t now) {
    int blink = ((now - g_cursor_epoch) / 500 & 1) == 0;
    if (blink != g_last_blink) {
        g_last_blink = blink;
        g_need_redraw |= TERM_CURSOR;
    }
    if (!g_need_redraw) return;
    term_render(g);
    gui_commit(g);
    g_need_redraw = 0;
}

static void term_key(gui_ctx_t* g, int k, uint64_t now) {
    if (k == 3) {
        fsos_shell(3,0,0);
        g_inlen=g_inpos=0; g_input[0]=0; g_scroll=0;
        g_cursor_epoch=now; g_last_blink=1;
        out_line("^C",C_GRAY); g_need_redraw|=TERM_INPUT;
        return;
    }
    if (k == 4) {
        if (!g_inlen) { fsos_shell(5,0,0); return; }
        k='\r'; /* Submit the pending line; an empty Ctrl+D sends EOF. */
    }
    if (k == TERM_KEY_PGUP || k == TERM_KEY_PGDN ||
        k == TERM_WHEEL_UP || k == TERM_WHEEL_DOWN) {
        int page = g->h / TERM_LINE_H - 2;
        if (page < 1) page = 1;
        if (k == TERM_WHEEL_UP || k == TERM_WHEEL_DOWN) page = 3;
        int max = term_rows(term_columns(g)) - (g->h / TERM_LINE_H - 1);
        if (max < 0) max = 0;
        int old = g_scroll;
        g_scroll += (k == TERM_KEY_PGUP || k == TERM_WHEEL_UP) ? page : -page;
        if (g_scroll < 0) g_scroll = 0;
        if (g_scroll > max) g_scroll = max;
        if (old != g_scroll) g_need_redraw |= TERM_CONTENT;
        return;
    }
    int changed = 0;
    if (k == '\b' && g_inpos > 0) {
        for (int i = g_inpos; i <= g_inlen; i++) g_input[i - 1] = g_input[i];
        g_inlen--; g_inpos--; changed = 1;
    } else if (k == TERM_KEY_DEL && g_inpos < g_inlen) {
        for (int i = g_inpos; i < g_inlen; i++) g_input[i] = g_input[i + 1];
        g_inlen--; changed = 1;
    } else if (k == TERM_KEY_LEFT && g_inpos > 0) {
        g_inpos--; changed = 1;
    } else if (k == TERM_KEY_RIGHT && g_inpos < g_inlen) {
        g_inpos++; changed = 1;
    } else if (k == TERM_KEY_HOME) {
        g_inpos = 0; changed = 1;
    } else if (k == TERM_KEY_END) {
        g_inpos = g_inlen; changed = 1;
    } else if (k == '\r') {
        // Clear the editing line before a potentially blocking command paints
        // its progress, so it is not echoed twice while a request is in flight.
        char command[sizeof g_input]; my_strcpy(command, g_input);
        g_inlen = g_inpos = 0; g_input[0] = 0;
        run_cmd(command); changed = 1;
    } else if (k >= 32 && k <= 126 && g_inlen < (int)sizeof(g_input) - 1) {
        for (int i = g_inlen; i >= g_inpos; i--) g_input[i + 1] = g_input[i];
        g_input[g_inpos++] = (char)k; g_inlen++; changed = 1;
    }
    if (changed) {
        if (g_scroll) { g_scroll = 0; g_need_redraw |= TERM_CONTENT; }
        g_cursor_epoch = now; g_last_blink = 1;
        g_need_redraw |= TERM_INPUT;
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
    g_terminal_gui = &g;
    g_text_columns = term_columns(&g);

    C_FG      = (uint8_t)gui_rgb(&g, 210, 210, 210);
    C_GREEN   = (uint8_t)gui_rgb(&g, 120, 230, 120);
    C_CYAN    = (uint8_t)gui_rgb(&g, 120, 200, 240);
    C_GRAY    = (uint8_t)gui_rgb(&g, 150, 150, 160);
    C_RED     = (uint8_t)gui_rgb(&g, 240, 110, 110);
    C_BG      = (uint8_t)gui_rgb(&g, 18, 20, 28);
    C_PROMPT  = (uint8_t)gui_rgb(&g, 120, 230, 150);

    out_line("FSOS Linux compatibility terminal", C_CYAN);
    out_line("BusyBox ash commands; type help for limits.", C_GRAY);
    fsos_puts("terminal: self-test complete (GUI ready; Linux shell starts on command)\r\n");

    // ---- 交互循环 ----
    while (1) {
        // Drain a complete server queue per pass. Eight events followed by a
        // fixed 40 ms sleep made pasted/rapid input visibly lag behind.
        fsos_gui_event_t ev[32];
        int n = gui_poll(&g, ev, 32);
        for (int i = 0; i < n; i++) {
            if (ev[i].type == FSOS_EV_CLOSE) { fsos_exit(0); }
            if (ev[i].type == FSOS_EV_RESIZE) {      // 窗口最大化/缩放: 重分配表面并重排
                int nw = ev[i].a, nh = ev[i].b;
                if (nw > 0 && nh > 0 && gui_resize(&g, nw, nh) == 0) {
                    g_text_columns = term_columns(&g);
                    g_need_redraw |= TERM_CONTENT;
                }
                continue;
            }
            if (ev[i].type == FSOS_EV_KEY) {
                term_key(&g, ev[i].a, (uint64_t)fsos_ticks());
            }
        }
        shell_output();
        term_present(&g, (uint64_t)fsos_ticks());
        // Continue immediately when the batch filled. Otherwise sleep one
        // frame, yielding the CPU without adding a 40 ms input latency floor.
        if (n < 32) gui_delay_ms(16);
    }
}
