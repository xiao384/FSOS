// terminal.c - 系统终端 (Shell), 默认 root(最高)权限
// 纯内核态实现: 滚动文本缓冲 + 行编辑 + 命令历史 + 命令分发
// VBE 640x480, 8x8 字体 => 80x60 字符, 文本区 80x58 (顶部 14px 标题栏)
#include "terminal.h"
#include "power.h"
#include "vga.h"
#include "theme.h"      // hires: TITLE_H, THEME_SF
#include "control.h"
#include "theme_api.h"   // gui_framework Phase 10: Theme API 集成点
#include "kb.h"
#include "user.h"
#include "io.h"
#include "idt.h"
#include "perm.h"       // 权限层: 终端以 ROOT 身份运行
#include "sysconf.h"    // 持久化配置 (root 可改)
#include "mp_entry.h"   // mp_fsos_run / MP_MODE_*
#include "driver.h"
#include "mouse.h"     // 系统驱动表 (命令 'drivers' 展示)
#include "pinyin.h"    // 拼音输入法
#include "cjk.h"       // CJK 文本渲染 (拼音候选显示)
#include "vm.h"        // 简易虚拟机 (沙盒执行)
#include "filesys.h"   // 直接运行文件/脚本
#include "vfs.h"        // Linux 风格 VFS (VFS 自检 vtest 用)
#include "net.h"        // ifconfig / ping / arp / dhcp
#include "bt.h"         // 蓝牙 (bt 命令)
#include "lang.h"      // Python/C/Java 运行时
#include "module.h"    // 解释器输出缓冲
#include "linux_console.h"
#include "linux.h"     // Linux PIE ELF

static void fill_round(int x0,int y0,int x1,int y1,int r,uint8_t c){
    uint8_t R,G,B; gfx_idx_rgb(c,&R,&G,&B);
    if(gfx_is_lfb()) gfx_fill_round_rgb_aa(x0,y0,x1,y1,r,R,G,B);
    else gfx_fill_round_idx(x0,y0,x1,y1,r,c);
}
static void rect_round(int x0,int y0,int x1,int y1,int r,uint8_t c){
    uint8_t R,G,B; gfx_idx_rgb(c,&R,&G,&B);
    if(gfx_is_lfb()) gfx_round_rect_rgb_aa(x0,y0,x1,y1,r,R,G,B);
    else gfx_round_rect_idx(x0,y0,x1,y1,r,c);
}

#define TERM_COLS        240
#define TERM_ROWS        58
#define TERM_HIST        400
#define TERM_INPUT_MAX   120
#define TERM_CMD_HIST    32

#define PROMPT "root@fsos:~# "

// ---- 滚动文本缓冲 (每行一个颜色) ----
static char    g_lines[TERM_HIST][TERM_COLS + 1];
static uint8_t g_col[TERM_HIST];
static int     g_nlines = 0;

// ---- 当前输入行 ----
static char g_input[TERM_INPUT_MAX + 1];
static int  g_inlen = 0;

// ---- 命令历史 ----
static char g_cmdhist[TERM_CMD_HIST][TERM_INPUT_MAX + 1];
static int  g_hist_cnt = 0;
static int  g_hist_pos = 0;
static char g_hist_scratch[TERM_INPUT_MAX + 1];

// 活动输入行: -1 = 底部输入行; >=0 = 返回页中被点击的屏幕文本行 (覆盖式输入)
static int g_edit_row = -1;

// 输出视口滚动位置：0 = 跟随最新输出到底部，正数 = 向上翻了多少行。
static int g_scroll_lines = 0;
static int g_term_rows_last = 1;

static int g_draw_scroll_base = -1;
static int g_draw_geom_hash = 0;

static int g_term_dirty_x = 0, g_term_dirty_y = 0, g_term_dirty_w = 0, g_term_dirty_h = 0;
static int g_term_dirty_valid = 0;

static int g_term_cursor_rx = 0, g_term_cursor_ry = 0, g_term_cursor_rw = 0, g_term_cursor_rh = 0;

static void term_dirty_add(int x, int y, int w, int h) {
    if (w <= 0 || h <= 0) return;
    if (!g_term_dirty_valid) {
        g_term_dirty_x = x; g_term_dirty_y = y;
        g_term_dirty_w = w; g_term_dirty_h = h;
        g_term_dirty_valid = 1;
        return;
    }
    int x1 = g_term_dirty_x + g_term_dirty_w;
    int y1 = g_term_dirty_y + g_term_dirty_h;
    int nx1 = x + w, ny1 = y + h;
    if (x < g_term_dirty_x) g_term_dirty_x = x;
    if (y < g_term_dirty_y) g_term_dirty_y = y;
    if (nx1 > x1) x1 = nx1;
    if (ny1 > y1) y1 = ny1;
    g_term_dirty_w = x1 - g_term_dirty_x;
    g_term_dirty_h = y1 - g_term_dirty_y;
}

// ---- Shell 引擎全局: 工作目录 / 管道捕获 / 环境变量 ----
static char  g_shell_cwd[VFS_PATH_MAX] = "/";
static char  g_cap_buf[16384];
static int   g_cap_len;
static char* g_cap_dst;
static int   g_cap_dst_sz;
static int   g_capturing;
static char  g_stage_in[16384];
static int   g_stage_in_len;
static int   g_stage_in_pos;
static int   g_last_rc;
static char* g_st_final;        // 自检: 管道末段输出捕获目标 (0=屏幕)
static int   g_st_final_sz;
// ANSI 转义序列解析状态 (Linux 程序, 尤其 busybox 的 ls, 会输出颜色转义)
static int   g_ansi_st;         // 0=普通 1=收到ESC 2=CSI 参数中
static int   g_ansi_v[8];
static int   g_ansi_n;
static int   g_ansi_cur;
#define ENV_MAX 48
static char  g_env_nm[ENV_MAX][32];
static char  g_env_vl[ENV_MAX][256];
static int   g_env_n;

// ============================================================
// 基础字符串工具 (无 libc)
// ============================================================
static int str_len(const char* s) {
    int n = 0;
    while (s[n]) n++;
    return n;
}

static int str_cmp(const char* a, const char* b) {
    while (*a && *b) {
        if (*a != *b) return *a - *b;
        a++; b++;
    }
    return *a - *b;
}

static void str_cpy(char* d, const char* s) {
    while (*s) *d++ = *s++;
    *d = '\0';
}

// C fallback terminal 的可见行数不能写死为 58：320x200 下只有 25 个 8px
// 文本行。根据实际 framebuffer 高度裁剪，避免 Python 启动失败回退时越界绘制。
static int term_visible_rows(void) {
    int h = gfx_height();
    int rows = (h - 14) / 8;
    if (rows < 2) rows = 2;
    if (rows > TERM_ROWS) rows = TERM_ROWS;
    return rows;
}

static void u32_to_dec(uint32_t v, char* out) {
    char tmp[12];
    int n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v) { tmp[n++] = (char)('0' + (v % 10)); v /= 10; }
    int i = 0;
    while (n) out[i++] = tmp[--n];
    out[i] = '\0';
}

static void u32_to_hex(uint32_t v, char* out) {
    const char* d = "0123456789ABCDEF";
    out[0] = '0'; out[1] = 'x';
    for (int i = 0; i < 8; i++) { out[9 - i] = d[v & 0xF]; v >>= 4; }
    out[10] = '\0';
}

// ============================================================
// 文本缓冲操作
// ============================================================
static int g_cur_col = 0;      // 当前行光标列 (支持 \r 回行首后覆盖写)
static int g_cr_seen = 0;      // 本行是否出现过 \r (仅此时启用覆盖写, 避免影响追加语义)

// 字节块搬移 (8 字节步进)。历史缓冲满时整块上移用, 比逐行 str_cpy 快很多。
static void buf_move(void* dst, const void* src, int n) {
    unsigned char* d = (unsigned char*)dst;
    const unsigned char* s = (const unsigned char*)src;
    int i = 0;
    for (; i + 8 <= n; i += 8) { *(uint64_t*)(d + i) = *(const uint64_t*)(s + i); }
    for (; i < n; i++) d[i] = s[i];
}

static void buf_newline(void) {
    if (g_nlines < TERM_HIST) {
        g_lines[g_nlines][0] = '\0';
        g_col[g_nlines] = COL_LGRAY;
        g_nlines++;
    } else {
        // g_lines 是连续二维数组: 整块上移 (原逐行 str_cpy 为 399 次 × 241 字节的逐字节拷贝,
        // 长输出时会明显卡顿)。
        buf_move(&g_lines[0][0], &g_lines[1][0], (TERM_HIST - 1) * (TERM_COLS + 1));
        buf_move(g_col, g_col + 1, (TERM_HIST - 1) * (int)sizeof(g_col[0]));
        g_lines[TERM_HIST - 1][0] = '\0';
        g_col[TERM_HIST - 1] = COL_LGRAY;
    }
    g_cur_col = 0;
    g_cr_seen = 0;
}

// 写入指定长度文本 (管道捕获用, 精确字节); 必要时自动换行
static void buf_write_n(const char* s, int n, uint8_t color) {
    if (g_capturing && g_cap_dst) {
        for (int i = 0; i < n && g_cap_len < g_cap_dst_sz - 1; i++) g_cap_dst[g_cap_len++] = s[i];
        return;
    }
    if (g_nlines == 0) buf_newline();
    for (int i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        // ---- ANSI 转义序列 (CSI ... final) ----
        if (g_ansi_st == 1) {
            if (c == '[') { g_ansi_st = 2; g_ansi_n = 0; g_ansi_cur = 0; }
            else g_ansi_st = 0;
            continue;
        }
        if (g_ansi_st == 2) {
            if (c >= '0' && c <= '9') { g_ansi_cur = g_ansi_cur * 10 + (c - '0'); continue; }
            if (c == ';') { if (g_ansi_n < 8) g_ansi_v[g_ansi_n++] = g_ansi_cur; g_ansi_cur = 0; continue; }
            if (g_ansi_n < 8) g_ansi_v[g_ansi_n++] = g_ansi_cur;   // 终止字节, 收尾参数
            if (c == 'm') {                                          // SGR: 颜色/样式
                uint8_t nc = COL_LGRAY; int bold = 0;
                for (int k = 0; k < g_ansi_n; k++) {
                    int v = g_ansi_v[k];
                    if (v == 0) { nc = COL_LGRAY; bold = 0; }
                    else if (v == 1) bold = 1;
                    else if (v >= 30 && v <= 37) {
                        const uint8_t base[8]  = {COL_BLACK, COL_RED, COL_GREEN, COL_BROWN,
                                                  COL_BLUE, COL_MAGENTA, COL_CYAN, COL_LGRAY};
                        const uint8_t brgt[8]  = {COL_DGRAY, COL_LRED, COL_LGREEN, COL_YELLOW,
                                                  COL_LBLUE, COL_LMAG, COL_LCYAN, COL_WHITE};
                        nc = bold ? brgt[v - 30] : base[v - 30];
                    }
                    else if (v >= 90 && v <= 97) {
                        const uint8_t brgt[8] = {COL_DGRAY, COL_LRED, COL_LGREEN, COL_YELLOW,
                                                 COL_LBLUE, COL_LMAG, COL_LCYAN, COL_WHITE};
                        nc = brgt[v - 90];
                    }
                }
                color = nc;
            }
            g_ansi_st = 0;
            continue;
        }
        if (c == 0x1B) { g_ansi_st = 1; continue; }   // ESC
        if (c == '\n') { buf_newline(); continue; }
        if (c == '\r') { g_cur_col = 0; g_cr_seen = 1; continue; }  // 回车: 回行首 (不清行)
        if (c == '\b') { if (g_cur_col > 0) g_cur_col--; continue; }   // 退格
        char* line = g_lines[g_nlines - 1];
        int l = str_len(line);
        int pos = g_cr_seen ? g_cur_col : l;           // 未用 \r 时保持追加语义
        if (pos > l) pos = l;                          // 不允许跳过空洞
        if (pos >= TERM_COLS) { buf_newline(); line = g_lines[g_nlines - 1]; l = 0; pos = 0; }
        line[pos] = (char)c;
        if (pos + 1 > l) line[pos + 1] = '\0';         // 追加时扩展
        g_cur_col = pos + 1;
        g_col[g_nlines - 1] = color;
    }
}

// 向最后一行追加文本, 必要时自动换行; '\n' 强制换行
static void buf_write(const char* s, uint8_t color) {
    buf_write_n(s, str_len(s), color);
}

// 写入一行并换行 (换行走 buf_write_n, 以便管道/捕获模式下换行符也被捕获)
static void buf_line(const char* s, uint8_t color) {
    buf_write(s, color);
    buf_write_n("\n", 1, color);
}

// 两个字符串拼成一行输出
static void line2(const char* a, const char* b, uint8_t color) {
    char tmp[TERM_COLS + 1];
    int i = 0;
    while (a[i] && i < TERM_COLS) { tmp[i] = a[i]; i++; }
    int j = 0;
    while (b[j] && i < TERM_COLS) { tmp[i++] = b[j++]; }
    tmp[i] = '\0';
    buf_line(tmp, color);
}

// ============================================================
// 屏幕绘制
// ============================================================
// 在指定文本行 (0-based, 0=返回页首行, TERM_ROWS-1=底部输入行) 绘制提示符+输入+光标
static void draw_input_row(int row) {
    int iy = 14 + row * 8;
    int pw = vga_text_w(PROMPT);
    vga_draw_text(2, iy, PROMPT, COL_LGREEN, COL_BLACK);
    int vis = TERM_COLS - pw / 8;
    const char* show = g_input;
    int showlen = g_inlen;
    if (showlen > vis) { show = g_input + (showlen - vis); showlen = vis; }
    if (showlen > 0) vga_draw_text(2 + pw, iy, show, COL_WHITE, COL_BLACK);
    int cx = 2 + pw + showlen * 8;
    vga_fill_rect(cx, iy, cx + 5, iy + 7, COL_WHITE);
}

static void term_draw(void) {
    vga_clear(COL_BLACK);

    // 顶部标题栏 (hires: 高度随 THEME_SF 缩放)
    int th = 13 * THEME_SF;   // 320x200: 13, 1920x1080: 26
    vga_fill_rect(0, 0, VGA_W - 1, th, COL_TITLEBG);
    vga_draw_rect(0, 0, VGA_W - 1, th, COL_LBLUE);
    vga_draw_text(4, 3, "FSOS Terminal", COL_WHITE, COL_TITLEBG);
    const char* right = "root (admin)";
    int rw = vga_text_w(right);
    vga_draw_text(VGA_W - 4 - rw, 3, right, COL_LGREEN, COL_TITLEBG);

    int vis_rows = term_visible_rows();
    // 滚动文本区 (最后一行作为输入). g_edit_row>=0 时该屏幕行改为活动输入行.
    int start = g_nlines - (vis_rows - 1);
    if (start < 0) start = 0;
    for (int i = 0; i < vis_rows - 1; i++) {
        if (i == g_edit_row) { draw_input_row(i); continue; }  // 点击位置作为活动输入行
        int idx = start + i;
        if (idx >= g_nlines) break;
        vga_draw_text(2, 14 + i * 8, g_lines[idx], g_col[idx], COL_BLACK);
    }

    // 最底行为默认输入行; 当点击某返回页行作为活动输入行(g_edit_row>=0)时,
    // 底部不再重复绘制输入行, 仅保留被点击行作为唯一输入位置, 避免双输入行歧义
    if (g_edit_row < 0) {
        draw_input_row(vis_rows - 1);
    }

    // 拼音输入法状态显示
    if (pinyin_active()) {
        // 在标题栏右侧显示 [中]
        vga_draw_text(VGA_W - 40, 3, "[中]", COL_YELLOW, COL_TITLEBG);
        // 候选列表显示在倒数第二行
        const char* cand = pinyin_get_candidates();
        const char* compose = pinyin_get_compose();
        if (compose[0]) {
            // 16px 高的输入法提示带 (汉字 16px, 条带向上抬 8px 以容纳)
            int cy = 14 + (vis_rows - 2) * 8 - 8;
            vga_fill_rect(0, cy, VGA_W - 1, cy + 15, COL_DGRAY);
            char buf[16];
            buf[0] = '[';
            int p = 1;
            for (int i = 0; compose[i] && p < 14; i++) buf[p++] = compose[i];
            buf[p++] = ']';
            buf[p] = 0;
            vga_draw_text(2, cy + 4, buf, COL_YELLOW, COL_DGRAY);
            if (cand[0]) {
                cjk_text(2 + 80, cy, cand, COL_WHITE, COL_DGRAY);
            }
        }
    }

    // 鼠标指针 (提供点击反馈)
    mouse_state_t m;
    mouse_get(&m);
    if (m.present) {
        vga_fill_rect(m.x, m.y, m.x + 5, m.y + 7, COL_WHITE);
    }
}

// ============================================================
// 命令实现
// ============================================================
static char* next_tok(char** p) {
    char* s = *p;
    while (*s == ' ') s++;
    if (*s == '\0') { *p = s; return 0; }
    char* t = s;
    while (*s && *s != ' ') s++;
    if (*s) { *s = '\0'; *p = s + 1; }
    else { *p = s; }
    return t;
}

// ============================================================
// 命令表 (表驱动; 支持 root 运行时注册自定义命令)
// ============================================================
typedef void (*cmd_fn)(char* args);
typedef struct {
    const char* name;
    cmd_fn      fn;
    const char* help;
    int         dynamic;    // 1 = root 动态注册 (非核心)
    const char* macro;      // 非 NULL => 运行时执行该命令字符串 (用户宏)
} cmd_entry_t;

#define CMD_MAX 64
#define MACRO_MAX 16
static cmd_entry_t g_cmds[CMD_MAX];
static int         g_ncmds = 0;
static cmd_entry_t* g_cur_macro = 0;                       // 当前宏命令入口
static char        g_macro_lines[MACRO_MAX][TERM_INPUT_MAX + 1];
static int         g_macro_cnt = 0;

// 前向声明
static void show_help(void);
static void term_init_cmds(void);
static void sys_reboot(void);
static void sys_poweroff(void);

// 特殊命令包装 (统一为 cmd_fn 签名, 忽略参数)
static void cmd_help(char* a)     { (void)a; show_help(); }
static void cmd_clear(char* a)    { (void)a; g_nlines = 0; }
static void cmd_whoami(char* a)   { (void)a; buf_line("root", COL_WHITE); }
static void cmd_python(char* a) {
    (void)a; g_inlen = 0; g_input[0] = '\0';
    if (!mp_available()) {
        buf_line("Python runtime is not available.", COL_LRED);
        const char* reason = mp_unavailable_reason();
        if (reason && reason[0]) buf_line(reason, COL_LGRAY);
        buf_line("Use a build with MicroPython enabled to run Python.", COL_LGRAY);
        return;
    }
    // 注意: 这里必须用 mp_fsos_run_buffered()。
    // 端口侧 (micropython/ports/fsos/mp_entry.c) 已把交互 REPL 移到缓冲入口,
    // mp_fsos_run(MP_MODE_REPL) 在启用编译器的构建里只是 `return 1;` (函数末尾
    // "REPL 已移至 mp_fsos_run_buffered" 分支), 什么也不做 —— 直接调用它会让
    // python 命令表现为"敲了没反应"的静默空操作。
    // 缓冲 REPL 的 stdout 走 console_emit (module.c 环形缓冲) 而不是直写 VGA,
    // 且输入是阻塞读键 (mphalport.c 的 mp_hal_stdin_rx_chr -> kb_wait),
    // 因此: 进入 REPL 期间桌面主循环暂停, 退出后把会话输出回填到本终端滚动缓冲。
    // 若端口侧要把 REPL 重新做成"直写屏幕的非阻塞入口", 需要实现的是
    // mp_fsos_run(MP_MODE_REPL) 分支本身 (该文件由端口维护者负责)。
    buf_line("Entering MicroPython REPL (buffered output).", COL_LGRAY);
    buf_line("Desktop is paused until you type exit / quit or Ctrl+D.", COL_LGRAY);
    console_clear();
    int ok = mp_fsos_run_buffered();
    // 与 cmd_run 相同的回填预算 (4KB); 更长的会话内容在环形缓冲里按最旧字节截断。
    char out[4096];
    int n = console_drain(out, (int)sizeof(out) - 1);
    if (n < 0) n = 0;
    if (n > (int)sizeof(out) - 1) n = (int)sizeof(out) - 1;
    out[n] = 0;
    if (out[0]) buf_write(out, COL_LGRAY);
    if (!ok) {
        // 端口返回 0 = 运行时初始化失败: 明确说明, 不要静默返回。
        buf_line("python: MicroPython REPL unavailable (runtime init failed).", COL_LRED);
        return;
    }
    buf_line("MicroPython REPL finished.", COL_LGREEN);
}
static void cmd_bt(char* a) {
    (void)a; g_inlen = 0; g_input[0] = '\0';
    if (!mp_available()) {
        buf_line("Python runtime is not available.", COL_LRED);
        const char* reason = mp_unavailable_reason();
        if (reason && reason[0]) buf_line(reason, COL_LGRAY);
        buf_line("Better Terminal requires MicroPython; staying in C terminal.", COL_LGRAY);
        return;
    }
    mp_fsos_run(MP_MODE_BT);
}
static void cmd_reboot(char* a)   { (void)a; buf_line("rebooting...", COL_YELLOW); sys_reboot(); }
static void cmd_poweroff(char* a) { (void)a; buf_line("powering off...", COL_YELLOW); sys_poweroff(); }

// 用户宏命令: 运行时执行绑定的命令字符串 (root 自定义命令)
static void cmd_macro(char* args) {
    (void)args;
    if (g_cur_macro && g_cur_macro->macro) run_command(g_cur_macro->macro);
}

static int cmd_add(const char* name, cmd_fn fn, const char* help, int dynamic, const char* macro) {
    if (g_ncmds >= CMD_MAX) return -1;
    g_cmds[g_ncmds].name = name;
    g_cmds[g_ncmds].fn = fn;
    g_cmds[g_ncmds].help = help;
    g_cmds[g_ncmds].dynamic = dynamic;
    g_cmds[g_ncmds].macro = macro;
    g_ncmds++;
    return 0;
}

// root 运行时注册自定义命令 (name + 要执行的命令字符串, 即宏)
int term_register_cmd(const char* name, const char* line) {
    if (!name || !line) return -1;
    for (int i = 0; i < g_ncmds; i++)
        if (str_cmp(g_cmds[i].name, name) == 0) return -1;  // 重名拒绝
    if (g_macro_cnt >= MACRO_MAX) return -1;
    int slot = g_macro_cnt++;
    int j = 0;
    while (line[j] && j < TERM_INPUT_MAX) { g_macro_lines[slot][j] = line[j]; j++; }
    g_macro_lines[slot][j] = '\0';
    return cmd_add(name, cmd_macro, "(user macro)", 1, g_macro_lines[slot]);
}

static void show_help(void) {
    buf_line("Available commands (root):", COL_YELLOW);
    for (int i = 0; i < g_ncmds; i++) {
        if (!g_cmds[i].help || !g_cmds[i].help[0]) continue;
        char tmp[TERM_COLS + 1];
        int j = 0;
        tmp[j++] = ' '; tmp[j++] = ' ';
        for (int c = 0; g_cmds[i].name[c] && j < 16; c++) tmp[j++] = g_cmds[i].name[c];
        for (; j < 16; j++) tmp[j] = ' ';      // 单步递增: 修复旧式 j++ 的双重递增 (残留栈垃圾渲染成多余字符)
        for (int c = 0; g_cmds[i].help[c] && j < TERM_COLS; c++) tmp[j++] = g_cmds[i].help[c];
        tmp[j] = '\0';
        buf_line(tmp, g_cmds[i].dynamic ? COL_LGREEN : COL_LGRAY);
    }
}

static void cmd_echo(char* args) {
    while (*args == ' ') args++;
    buf_line(args, COL_WHITE);
}

// VFS 自检: 列出根目录并做 写->读 往返, 验证 Linux 风格 VFS (阶段1 地基)
static void cmd_vtest(char* a) {
    (void)a;
    char buf[2048];
    int n = vfs_getdents("/", "/", buf, sizeof buf);
    if (n < 0) { buf_line("vtest: getdents('/') failed", COL_LRED); return; }
    buf_line("VFS root / :", COL_YELLOW);
    uint8_t* p = (uint8_t*)buf; int off = 0;
    while (off < n) {
        uint16_t reclen = *(uint16_t*)(p + 16);
        uint8_t  dt = *(uint8_t*)(p + 18);
        char* nm = (char*)(p + 19);
        char line[TERM_COLS + 1];
        int li = 0; line[li++] = ' '; line[li++] = ' ';
        for (int i = 0; nm[i] && li < TERM_COLS - 8; i++) line[li++] = nm[i];
        while (li < TERM_COLS - 6) line[li++] = ' ';
        line[li++] = (dt == 4) ? 'd' : (dt == 2) ? 'c' : '-';
        line[li] = 0;
        buf_line(line, COL_LGRAY);
        p += reclen; off += reclen;
    }
    int ofd = vfs_open("/", "/vtest.txt", VFS_O_CREAT | VFS_O_WRONLY | VFS_O_TRUNC, 0644);
    if (ofd >= 0) { vfs_write(ofd, "hello vfs\n", 10); vfs_close(ofd); }
    ofd = vfs_open("/", "/vtest.txt", VFS_O_RDONLY, 0);
    if (ofd >= 0) {
        char rb[32]; ssize_t r = vfs_read(ofd, rb, 31);
        if (r > 31) r = 31; rb[r > 0 ? r : 0] = 0; vfs_close(ofd);
        buf_line(rb, COL_LGREEN);
    }
    vfs_chmod("/", "/vtest.txt", 0755);
    vfs_stat_t st;
    if (vfs_stat("/", "/vtest.txt", &st) == 0) {
        char m[16]; int mi = 0; uint32_t mode = st.st_mode & 07777;
        for (int sh = 9; sh >= 0; sh -= 3) m[mi++] = '0' + ((mode >> sh) & 7);
        m[mi] = 0;
        char line[TERM_COLS + 1]; int li = 0;
        const char* pre = " mode="; for (int i = 0; pre[i]; i++) line[li++] = pre[i];
        for (int i = 0; m[i]; i++) line[li++] = m[i];
        line[li] = 0; buf_line(line, COL_LGRAY);
    }
}

// ============================================================
// Linux 风格迷你 shell 引擎 (管道 | / 重定向 < > >> / 环境变量 $VAR / ; && ||)
// 所有命令输出统一经 buf_write/buf_line, 因此自动支持管道捕获 (中间段) 与屏幕 (末段)。
// 原生命令基于内核 VFS 实现, 操作 g_shell_cwd。
// ============================================================
static int run_str_has_ext(const char* name, const char* ext);   // 前向声明 (定义于下方)

static char* str_chr(const char* s, char c) {
    while (*s) { if (*s == c) return (char*)s; s++; }
    return 0;
}

// ---- 环境变量 ----
static int env_find(const char* name) {
    for (int i = 0; i < g_env_n; i++) if (str_cmp(g_env_nm[i], name) == 0) return i;
    return -1;
}
static void env_set(const char* name, const char* val) {
    int i = env_find(name);
    if (i < 0) { if (g_env_n >= ENV_MAX) return; i = g_env_n++; }
    int j = 0; while (name[j] && j < 31) { g_env_nm[i][j] = name[j]; j++; } g_env_nm[i][j] = 0;
    j = 0; while (val[j] && j < 255) { g_env_vl[i][j] = val[j]; j++; } g_env_vl[i][j] = 0;
}
const char* env_get(const char* name) {   // 非 static: execve 构造 envp 复用
    int i = env_find(name);
    if(i>=0) return g_env_vl[i];
    if(!str_cmp(name,"PATH")) return "/bin:/usr/bin:/sbin:/usr/sbin";
    if(!str_cmp(name,"HOME")) return "/";
    if(!str_cmp(name,"TERM")) return "dumb";
    if(!str_cmp(name,"SHELL")) return "/bin/sh";
    return 0;
}
static void env_unset(const char* name) {
    int i = env_find(name); if (i < 0) return;
    for (int k = i; k < g_env_n - 1; k++) { str_cpy(g_env_nm[k], g_env_nm[k+1]); str_cpy(g_env_vl[k], g_env_vl[k+1]); }
    g_env_n--;
}
static void sh_init_env(void) {
    g_env_n = 0;
    g_shell_cwd[0] = '/'; g_shell_cwd[1] = 0;
    env_set("HOME", "/home/root");
    env_set("PATH", "/bin:/usr/bin:/sbin:/usr/sbin");
    env_set("USER", "root");
    env_set("LOGNAME", "root");
    env_set("SHELL", "/bin/sh");
    env_set("TERM", "xterm");
    env_set("PWD", "/");
}

// $VAR / ${VAR} 展开 (整行)
static void expand_env(const char* in, char* out, int outsz) {
    int oi = 0;
    for (int i = 0; in[i] && oi < outsz - 1; ) {
        char c = in[i];
        if (c == '$' && in[i+1]) {
            int start, end;
            if (in[i+1] == '{') { start = i+2; end = start; while (in[end] && in[end] != '}') end++; i = (in[end]=='}'?end+1:end); }
            else { start = i+1; end = start; while (in[end] && ((in[end]>='A'&&in[end]<='Z')||(in[end]>='a'&&in[end]<='z')||(in[end]>='0'&&in[end]<='9')||in[end]=='_')) end++; i = end; }
            char nm[64]; int ni = 0; for (int k = start; k < end && ni < 63; k++) nm[ni++] = in[k]; nm[ni] = 0;
            const char* v = env_get(nm); if (v) { for (int k = 0; v[k] && oi < outsz-1; k++) out[oi++] = v[k]; }
            continue;
        }
        out[oi++] = c; i++;
    }
    out[oi] = 0;
}

// ---- VFS 助手 ----
static int vfs_slurp(const char* cwd, const char* path, char* dst, int sz) {
    int ofd = vfs_open(cwd, path, VFS_O_RDONLY, 0);
    if (ofd < 0) return -1;
    int n = 0; char tmp[512]; int r;
    while ((r = vfs_read(ofd, tmp, sizeof tmp)) > 0) {
        if (n + r > sz - 1) r = sz - 1 - n;
        for (int i = 0; i < r; i++) dst[n++] = tmp[i];
        if (n >= sz - 1) break;
    }
    vfs_close(ofd); dst[n] = 0; return n;
}
static int vfs_dump(const char* cwd, const char* path, const char* data, int len, int append) {
    int ofd = vfs_open(cwd, path, VFS_O_WRONLY | VFS_O_CREAT | (append ? VFS_O_APPEND : VFS_O_TRUNC), 0644);
    if (ofd < 0) return -1;
    int w = 0; while (w < len) { int k = vfs_write(ofd, data + w, len - w); if (k <= 0) break; w += k; }
    vfs_close(ofd); return w;
}
static void path_join(const char* dir, const char* nm, char* out, int sz) {
    int i = 0;
    if (dir[0] == '/' && dir[1] == 0) { out[i++] = '/'; }
    else { for (int k = 0; dir[k] && i < sz-1; k++) out[i++] = dir[k]; if (i>0 && out[i-1] != '/') out[i++] = '/'; }
    for (int k = 0; nm[k] && i < sz-1; k++) out[i++] = nm[k];
    out[i] = 0;
}
static int sh_slurp_stdin(char* dst, int sz) {
    int n = 0;
    while (g_stage_in_pos < g_stage_in_len && n < sz - 1) dst[n++] = g_stage_in[g_stage_in_pos++];
    dst[n] = 0; return n;
}

// ---- 分词 ----
#define TK_MAX 64
static char g_tok[TK_MAX][TERM_INPUT_MAX + 1];
static int  g_tok_isop[TK_MAX];
static int  g_ntok;
static int tokenize(const char* s) {
    g_ntok = 0; const char* p = s;
    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (g_ntok >= TK_MAX) break;
        char* t = g_tok[g_ntok]; int ti = 0; int op = 0;
        if (*p == '\'') { p++; while (*p && *p != '\'') { if (ti < TERM_INPUT_MAX) t[ti++] = *p++; } if (*p == '\'') p++; t[ti] = 0; g_tok_isop[g_ntok] = 0; g_ntok++; continue; }
        if (*p == '"') { p++; while (*p && *p != '"') { if (ti < TERM_INPUT_MAX) t[ti++] = *p++; } if (*p == '"') p++; t[ti] = 0; g_tok_isop[g_ntok] = 0; g_ntok++; continue; }
        while (*p && *p != ' ' && *p != '\t') {
            if (*p == '<') { if (ti) { t[ti] = 0; g_tok_isop[g_ntok] = 0; g_ntok++; ti = 0; } g_tok[g_ntok][0]='<'; g_tok[g_ntok][1]=0; g_tok_isop[g_ntok]=1; g_ntok++; p++; op = 1; break; }
            if (*p == '>') { if (ti) { t[ti] = 0; g_tok_isop[g_ntok] = 0; g_ntok++; ti = 0; } if (*(p+1) == '>') { g_tok[g_ntok][0]='>'; g_tok[g_ntok][1]='>'; g_tok[g_ntok][2]=0; g_tok_isop[g_ntok]=1; g_ntok++; p+=2; } else { g_tok[g_ntok][0]='>'; g_tok[g_ntok][1]=0; g_tok_isop[g_ntok]=1; g_ntok++; p++; } op = 1; break; }
            if (ti < TERM_INPUT_MAX) t[ti++] = *p++;
        }
        if (!op && ti) { t[ti] = 0; g_tok_isop[g_ntok] = 0; g_ntok++; }
    }
    return g_ntok;
}

static cmd_entry_t* cmd_lookup(const char* name) {
    for (int i = 0; i < g_ncmds; i++) if (str_cmp(g_cmds[i].name, name) == 0) return &g_cmds[i];
    return 0;
}

// 外部命令: 在 PATH 中查找, .sh 当脚本跑, 否则当 ELF 交给 Linuxulator
static void sh_try_external(const char* name, const char* args) {
    char path[VFS_PATH_MAX]; vfs_stat_t st;
    if (name[0] == '/') { str_cpy(path, name); }
    else {
        const char* dirs[4] = {"", "/bin", "/usr/bin", "/sbin"};
        int found = 0;
        for (int d = 0; d < 4; d++) {
            if (d == 0) { str_cpy(path, name); }
            else { str_cpy(path, dirs[d]); int l = str_len(path); if (path[l-1] != '/') { path[l] = '/'; path[l+1] = 0; } str_cpy(path + str_len(path), name); }
            if (vfs_stat(g_shell_cwd, path, &st) == 0) { found = 1; break; }
        }
        if (!found) { buf_write(name, COL_LRED); buf_write(": command not found\r\n", COL_LRED); g_last_rc = 127; return; }
    }
    if (run_str_has_ext(path, ".sh") || run_str_has_ext(path, ".bash")) {
        static char data[16384]; int n = vfs_slurp(g_shell_cwd, path, data, sizeof data);
        if (n < 0) { g_last_rc = 126; return; }
        char* line = data;
        for (int k = 0; k <= n; k++) {
            if (k == n || data[k] == '\n') {
                char saved = data[k]; data[k] = 0;
                char* s = line; while (*s == ' ' || *s == '\t') s++;
                if (*s && *s != '#') run_command(s);
                data[k] = saved; line = data + k + 1;
                while (line < data + n && (*line == '\r' || *line == '\n')) line++;
                if (line >= data + n) break;
                k = (int)(line - data) - 1;
            }
        }
        return;
    }
    int pid = linux_exec(path);
    if (pid < 0) { buf_write(name, COL_LRED); buf_write(": cannot execute\r\n", COL_LRED); g_last_rc = 126; }
}

// 执行单个管道阶段 (已切出单个 stage 字符串)
static int exec_single_stage(char* stage, int is_last, char* final_out, int final_out_sz, int* final_len) {
    int nt = tokenize(stage);
    // 前导赋值 VAR=val
    int assign_idx[TK_MAX]; int nassign = 0;
    int i = 0;
    while (i < nt && !g_tok_isop[i]) {
        char* t = g_tok[i];
        char* eq = str_chr(t, '=');
        if (eq && eq > t && t[0] != '/' && t[0] != '-' && !str_chr(t, '/')) { assign_idx[nassign++] = i; i++; continue; }
        break;
    }
    int ci = i;
    if (ci >= nt || g_tok_isop[ci]) {
        for (int a = 0; a < nassign; a++) { char* t = g_tok[assign_idx[a]]; char* e = str_chr(t, '='); *e = 0; env_set(t, e + 1); }
        return 0;
    }
    char* cmdname = g_tok[ci];
    char args[TERM_INPUT_MAX + 1]; int ai = 0; args[0] = 0;
    const char* infile = 0; const char* outfile = 0; int append = 0;
    for (int j = ci + 1; j < nt; j++) {
        if (g_tok_isop[j]) {
            if (g_tok[j][0] == '<') { if (j + 1 < nt && !g_tok_isop[j+1]) infile = g_tok[j+1]; j++; continue; }
            if (g_tok[j][0] == '>') { if (j + 1 < nt && !g_tok_isop[j+1]) outfile = g_tok[j+1]; if (g_tok[j][1] == '>') append = 1; j++; continue; }
        }
        if (ai && ai < TERM_INPUT_MAX) args[ai++] = ' ';
        for (int c = 0; g_tok[j][c] && ai < TERM_INPUT_MAX; c++) args[ai++] = g_tok[j][c];
    }
    args[ai] = 0;
    for (int a = 0; a < nassign; a++) { char* t = g_tok[assign_idx[a]]; char* e = str_chr(t, '='); *e = 0; env_set(t, e + 1); }

    if (infile) {
        static char tmp[16384]; int n = vfs_slurp(g_shell_cwd, infile, tmp, sizeof tmp);
        if (n < 0) { buf_write("sh: ", COL_LRED); buf_write(infile, COL_LRED); buf_write(": No such file\r\n", COL_LRED); g_last_rc = 1; return 1; }
        g_stage_in_len = n; g_stage_in_pos = 0; for (int k = 0; k < n; k++) g_stage_in[k] = tmp[k];
    }

    int do_redir_out = (outfile != 0);
    int cap = (!is_last) ? 1 : (final_out ? 2 : (do_redir_out ? 1 : 0));
    if (cap) { g_capturing = 1; g_cap_dst = (cap == 2) ? final_out : g_cap_buf; g_cap_dst_sz = (cap == 2) ? final_out_sz : (int)sizeof g_cap_buf; g_cap_len = 0; }
    else g_capturing = 0;

    g_last_rc = 0;
    cmd_entry_t* ce = cmd_lookup(cmdname);
    if (ce) { g_cur_macro = ce->macro ? ce : 0; ce->fn(args); }
    else sh_try_external(cmdname, args);

    if (do_redir_out) vfs_dump(g_shell_cwd, outfile, g_cap_buf, g_cap_len, append);
    if (final_len && cap == 2) *final_len = g_cap_len;
    if (cap == 2 && final_out) final_out[g_cap_len < final_out_sz ? g_cap_len : final_out_sz - 1] = 0;
    g_capturing = 0;
    for (int a = 0; a < nassign; a++) { char* t = g_tok[assign_idx[a]]; if (*t) env_unset(t); }
    return g_last_rc;
}

// 按 '|' 拆管道
static int exec_statement(const char* seg) {
    char buf[TERM_INPUT_MAX*2 + 32]; str_cpy(buf, seg);
    const char* p = buf; int stage = 0; static char prev[16384]; int prev_len = 0; int last_rc = 0;
    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        char stg[TERM_INPUT_MAX*2 + 32]; int si = 0; int q = 0;
        while (*p && !(!q && *p == '|')) { if (*p == '\'') { q = !q; stg[si++] = *p++; continue; } stg[si++] = *p++; if (si >= (int)sizeof stg - 1) break; }
        stg[si >= (int)sizeof stg - 1 ? (int)sizeof stg - 1 : si] = 0;   // 必须补 NUL
        if (*p == '|') p++;
        int         is_last = (*p == 0);
        if (stage > 0) { g_stage_in_len = prev_len; g_stage_in_pos = 0; for (int k = 0; k < prev_len; k++) g_stage_in[k] = prev[k]; }
        int fl = 0;
        last_rc = exec_single_stage(stg, is_last, is_last ? g_st_final : 0, is_last ? g_st_final_sz : 0, &fl);
        if (!is_last) { prev_len = g_cap_len; for (int k = 0; k < g_cap_len; k++) prev[k] = g_cap_buf[k]; }
        stage++;
    }
    return last_rc;
}

// 按 ; && || 拆语句 (支持注释 #)
static void exec_line(const char* line) {
    char buf[TERM_INPUT_MAX*2 + 32]; str_cpy(buf, line);
    char* p = buf; int prev_ok = 1;
    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        char seg[TERM_INPUT_MAX*2 + 32]; int si = 0; int cond = 0; int q = 0;
        while (*p) {
            if (*p == '\'') { q = !q; seg[si++] = *p++; continue; }
            if (!q) {
                if (*p == ';') { p++; cond = 0; break; }
                if (*p == '&' && *(p+1) == '&') { p += 2; cond = 1; break; }
                if (*p == '|' && *(p+1) == '|') { p += 2; cond = 2; break; }
            }
            seg[si++] = *p++; if (si >= (int)sizeof seg - 1) break;
        }
        seg[si >= (int)sizeof seg - 1 ? (int)sizeof seg - 1 : si] = 0;   // 必须补 NUL
        while (si > 0 && (seg[si-1] == ' ' || seg[si-1] == '\t')) { seg[si-1] = 0; si--; }
        if (cond == 1 && !prev_ok) continue;
        if (cond == 2 && prev_ok) continue;
        if (seg[0] && seg[0] != '#') { int rc = exec_statement(seg); prev_ok = (rc == 0); }
        else prev_ok = 1;
    }
}

// ---- 原生命令 (Linux 语义, 基于 VFS) ----
static void cmd_ls(char* args) {
    int longfmt = 0, all = 0; char path[VFS_PATH_MAX]; int have = 0;
    char* p = args;
    for (;;) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (p[0] == '-') { char* f = p + 1; while (*f && *f != ' ' && *f != '\t') { if (*f == 'l') longfmt = 1; if (*f == 'a') all = 1; f++; } p = f; continue; }
        int i = 0; while (*p && *p != ' ' && *p != '\t' && i < VFS_PATH_MAX-1) path[i++] = *p++; path[i] = 0; have = 1;
    }
    const char* tp = have ? path : g_shell_cwd;
    static char buf[4096];
    int n = vfs_getdents(g_shell_cwd, tp, buf, sizeof buf);
    if (n < 0) { buf_write("ls: ", COL_LRED); buf_write(tp, COL_LRED); buf_write(": No such file or directory\r\n", COL_LRED); g_last_rc = 1; return; }
    uint8_t* q = (uint8_t*)buf; int off = 0; int cnt = 0;
    while (off < n) {
        uint16_t rl = *(uint16_t*)(q + 16); uint8_t dt = *(uint8_t*)(q + 18); char* nm = (char*)(q + 19);
        if (!all && nm[0] == '.') { q += rl; off += rl; continue; }   // 默认隐藏 . 与 ..
        if (longfmt) {
            char full[VFS_PATH_MAX]; path_join(tp, nm, full, sizeof full);
            char line[TERM_COLS + 1]; int li = 0;
            vfs_stat_t st; int got = (vfs_stat(g_shell_cwd, full, &st) == 0);
            if (!got) got = (vfs_stat(g_shell_cwd, nm, &st) == 0);
            uint32_t m = got ? st.st_mode : 0;
            if (!m) m = (dt == 4) ? (0040000u | 0755u) : (dt == 2) ? (0020000u | 0666u) : (0100000u | 0644u);
            line[li++] = (m & 0040000u) ? 'd' : (m & 0020000u) ? 'c' : '-';
            { const char* pw = "rwxrwxrwx";
              for (int b = 8; b >= 0; b--) line[li++] = (m & (1u << b)) ? pw[8 - b] : '-'; }
            line[li++] = ' ';
            if (got) { char sz[12]; u32_to_dec((uint32_t)st.st_size, sz); for (int k = 0; sz[k]; k++) line[li++] = sz[k]; }
            else line[li++] = '0';
            line[li++] = ' ';
            for (int k = 0; nm[k] && li < TERM_COLS - 2; k++) line[li++] = nm[k];
            line[li] = 0; buf_line(line, (dt == 4) ? COL_LBLUE : COL_LGRAY);
        } else {
            buf_write(nm, (dt == 4) ? COL_LBLUE : COL_LGRAY); buf_write("  ", COL_LGRAY);
            if (++cnt % 6 == 0) buf_write("\r\n", COL_LGRAY);
        }
        q += rl; off += rl;
    }
    if (!longfmt) buf_write("\r\n", COL_LGRAY);
}

static void cmd_pwd(char* a) { (void)a; buf_line(g_shell_cwd, COL_WHITE); }

static void cmd_cd(char* args) {
    char* p = args; while (*p == ' ' || *p == '\t') p++;
    char* a = 0; if (*p) { a = p; while (*p && *p != ' ' && *p != '\t') p++; }
    const char* target = a ? a : env_get("HOME"); if (!target) target = "/home/root";
    char old[VFS_PATH_MAX]; str_cpy(old, g_shell_cwd);
    if (vfs_chdir(g_shell_cwd, g_shell_cwd, sizeof g_shell_cwd, target) != 0) {
        buf_write("cd: ", COL_LRED); buf_write(target, COL_LRED); buf_write(": No such directory\r\n", COL_LRED); g_last_rc = 1;
    } else { env_set("OLDPWD", old); env_set("PWD", g_shell_cwd); }
}

static void cmd_cat(char* args) {
    char* p = args; int any = 0;
    for (;;) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (p[0] == '-') { p++; while (*p && *p != ' ' && *p != '\t') p++; continue; }
        int i = 0; char f[VFS_PATH_MAX]; while (*p && *p != ' ' && *p != '\t' && i < VFS_PATH_MAX-1) f[i++] = *p++; f[i] = 0;
        int ofd = vfs_open(g_shell_cwd, f, VFS_O_RDONLY, 0);
        if (ofd < 0) { buf_write("cat: ", COL_LRED); buf_write(f, COL_LRED); buf_write(": No such file or directory\r\n", COL_LRED); g_last_rc = 1; continue; }
        char tmp[512]; int r; while ((r = vfs_read(ofd, tmp, sizeof tmp)) > 0) { tmp[r] = 0; buf_write(tmp, COL_LGRAY); } vfs_close(ofd); any = 1;
    }
    if (!any) { char tmp[512]; int r; while ((r = sh_slurp_stdin(tmp, sizeof tmp)) > 0) { buf_write(tmp, COL_LGRAY); } }
}

static void cmd_mkdir(char* args) {
    int pflag = 0; char* p = args;
    for (;;) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (p[0] == '-') { if (p[1] == 'p') pflag = 1; p++; while (*p && *p != ' ' && *p != '\t') p++; continue; }
        int i = 0; char f[VFS_PATH_MAX]; while (*p && *p != ' ' && *p != '\t' && i < VFS_PATH_MAX-1) f[i++] = *p++; f[i] = 0;
        if (vfs_mkdir(g_shell_cwd, f, 0755) != 0 && !pflag) { buf_write("mkdir: ", COL_LRED); buf_write(f, COL_LRED); buf_write(": create failed\r\n", COL_LRED); g_last_rc = 1; }
    }
}

static void cmd_rm(char* args) {
    int ignore = 0; char* p = args;
    for (;;) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (p[0] == '-') { if (p[1] == 'f') ignore = 1; p++; while (*p && *p != ' ' && *p != '\t') p++; continue; }
        int i = 0; char f[VFS_PATH_MAX]; while (*p && *p != ' ' && *p != '\t' && i < VFS_PATH_MAX-1) f[i++] = *p++; f[i] = 0;
        vfs_stat_t st; int rc = -1;
        if (vfs_stat(g_shell_cwd, f, &st) == 0 && ((st.st_mode & 0170000) == 0040000)) rc = vfs_rmdir(g_shell_cwd, f);
        else rc = vfs_unlink(g_shell_cwd, f);
        if (rc != 0 && !ignore) { buf_write("rm: ", COL_LRED); buf_write(f, COL_LRED); buf_write(": remove failed\r\n", COL_LRED); g_last_rc = 1; }
    }
}

static void cmd_touch(char* args) {
    char* p = args;
    for (;;) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        int i = 0; char f[VFS_PATH_MAX]; while (*p && *p != ' ' && *p != '\t' && i < VFS_PATH_MAX-1) f[i++] = *p++; f[i] = 0;
        int ofd = vfs_open(g_shell_cwd, f, VFS_O_WRONLY | VFS_O_CREAT, 0644);
        if (ofd < 0) { buf_write("touch: ", COL_LRED); buf_write(f, COL_LRED); buf_write(": create failed\r\n", COL_LRED); g_last_rc = 1; }
        else vfs_close(ofd);
    }
}

static void cmd_cp(char* args) {
    char* p = args; char src[VFS_PATH_MAX]; char dst[VFS_PATH_MAX]; int si = 0, di = 0, stg = 0;
    for (;;) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        int i = 0; char t[VFS_PATH_MAX]; while (*p && *p != ' ' && *p != '\t' && i < VFS_PATH_MAX-1) t[i++] = *p++; t[i] = 0;
        if (stg == 0) str_cpy(src, t); else str_cpy(dst, t);
        stg++;
    }
    if (stg < 2) { buf_write("usage: cp <src> <dst>\r\n", COL_LRED); g_last_rc = 1; return; }
    static char data[16384]; int n = vfs_slurp(g_shell_cwd, src, data, sizeof data);
    if (n < 0) { buf_write("cp: ", COL_LRED); buf_write(src, COL_LRED); buf_write(": No such file\r\n", COL_LRED); g_last_rc = 1; return; }
    vfs_dump(g_shell_cwd, dst, data, n, 0);
}

static void cmd_mv(char* args) {
    char* p = args; char src[VFS_PATH_MAX]; char dst[VFS_PATH_MAX]; int stg = 0;
    for (;;) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        int i = 0; char t[VFS_PATH_MAX]; while (*p && *p != ' ' && *p != '\t' && i < VFS_PATH_MAX-1) t[i++] = *p++; t[i] = 0;
        if (stg == 0) str_cpy(src, t); else str_cpy(dst, t); stg++;
    }
    if (stg < 2) { buf_write("usage: mv <src> <dst>\r\n", COL_LRED); g_last_rc = 1; return; }
    if (vfs_rename(g_shell_cwd, src, dst) != 0) { buf_write("mv: ", COL_LRED); buf_write(src, COL_LRED); buf_write(": rename failed\r\n", COL_LRED); g_last_rc = 1; }
}

static int sh_substr(const char* h, const char* n, int ic) {
    int hl = str_len(h), nl = str_len(n); if (nl == 0) return 1; if (nl > hl) return 0;
    for (int i = 0; i + nl <= hl; i++) { int ok = 1; for (int j = 0; j < nl; j++) { char a = h[i+j], b = n[j]; if (ic) { if (a>='A'&&a<='Z') a+=32; if (b>='A'&&b<='Z') b+=32; } if (a != b) { ok = 0; break; } } if (ok) return 1; }
    return 0;
}
static void cmd_grep(char* args) {
    int ic = 0, inv = 0; char* p = args; char pat[256]; int havepat = 0; char files[16][VFS_PATH_MAX]; int nf = 0;
    while (1) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (p[0] == '-' && !havepat) { char* f = p + 1; while (*f && *f != ' ' && *f != '\t') { if (*f == 'i') ic = 1; if (*f == 'v') inv = 1; f++; } p = f; continue; }
        if (!havepat) { int i = 0; while (*p && *p != ' ' && *p != '\t' && i < 255) pat[i++] = *p++; pat[i] = 0; havepat = 1; continue; }
        int i = 0; while (*p && *p != ' ' && *p != '\t' && i < VFS_PATH_MAX-1) files[nf][i++] = *p++; files[nf][i] = 0; nf++;
    }
    if (!havepat) { buf_write("usage: grep [-iv] <pattern> [files...]\r\n", COL_LRED); g_last_rc = 2; return; }
    int matched = 0;
    int do_src = 0;
    while (1) {
        static char data[16384]; int n;
        if (nf > 0) { /* iterate files */ if (do_src >= nf) break; n = vfs_slurp(g_shell_cwd, files[do_src], data, sizeof data); if (n < 0) { buf_write("grep: ", COL_LRED); buf_write(files[do_src], COL_LRED); buf_write(": No such file\r\n", COL_LRED); g_last_rc = 2; do_src++; continue; } }
        else { n = sh_slurp_stdin(data, sizeof data); if (n == 0 && nf == 0) { if (do_src) break; do_src = 1; if (n == 0) break; } }
        int s = 0;
        for (int e = 0; e <= n; e++) {
            if (e == n || data[e] == '\n') {
                int ll = e - s; if (ll > 0 && data[s+ll-1] == '\r') ll--;
                char line[TERM_COLS + 1]; int li = 0; for (int k = s; k < s+ll && li < TERM_COLS-1; k++) line[li++] = data[k]; line[li] = 0;
                int m = sh_substr(line, pat, ic);
                if (m != inv) { buf_line(line, COL_LGRAY); matched = 1; }
                s = e + 1;
            }
        }
        if (nf > 0) do_src++; else break;
        if (nf == 0) break;
    }
    if (!matched) g_last_rc = 1;
}

static void cmd_chmod(char* args) {
    char* p = args; char mode[16]; int havemode = 0; int mi = 0;
    for (;;) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (!havemode && p[0] != '-') { while (*p && *p != ' ' && *p != '\t' && mi < 15) mode[mi++] = *p++; mode[mi] = 0; havemode = 1; continue; }
        int i = 0; char f[VFS_PATH_MAX]; while (*p && *p != ' ' && *p != '\t' && i < VFS_PATH_MAX-1) f[i++] = *p++; f[i] = 0;
        if (havemode) {
            int m = 0, ok = 1; for (int k = 0; mode[k]; k++) { if (mode[k]>='0'&&mode[k]<='7') m = m*8 + (mode[k]-'0'); else ok = 0; }
            if (ok) { if (vfs_chmod(g_shell_cwd, f, m) != 0) { buf_write("chmod: ", COL_LRED); buf_write(f, COL_LRED); buf_write(": failed\r\n", COL_LRED); g_last_rc = 1; } }
        }
    }
}

static void cmd_head_tail(char* args, int is_tail) {
    int lines = 10; char* p = args; char path[VFS_PATH_MAX]; int have = 0;
    for (;;) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (p[0] == '-') {
            if (p[1] == 'n') {
                char* f = p + 2;
                if (*f >= '0' && *f <= '9') { int v = 0; while (*f >= '0' && *f <= '9') { v = v*10 + (*f-'0'); f++; } lines = v; p = f; }
                else { p += 2; while (*p == ' ' || *p == '\t') p++; int v = 0; while (*p >= '0' && *p <= '9') { v = v*10 + (*p-'0'); p++; } if (v > 0) lines = v; }
                continue;
            }
            if (p[1] >= '0' && p[1] <= '9') { char* f = p + 1; int v = 0; while (*f >= '0' && *f <= '9') { v = v*10 + (*f-'0'); f++; } lines = v; p = f; continue; }
            p++; while (*p && *p != ' ' && *p != '\t') p++; continue;
        }
        int i = 0; while (*p && *p != ' ' && *p != '\t' && i < VFS_PATH_MAX-1) path[i++] = *p++; path[i] = 0; have = 1;
    }
    static char data[16384]; int n;
    if (have) n = vfs_slurp(g_shell_cwd, path, data, sizeof data); else n = sh_slurp_stdin(data, sizeof data);
    if (have && n < 0) { buf_write(is_tail?"tail: ":"head: ", COL_LRED); buf_write(path, COL_LRED); buf_write(": No such file\r\n", COL_LRED); g_last_rc = 1; return; }
    // 收集行起始
    int starts[1024]; int nl = 0; starts[nl++] = 0;
    for (int e = 0; e < n; e++) if (data[e] == '\n' && nl < 1023) starts[nl++] = e + 1;
    if (nl == 0) return;
    int from, to;
    if (!is_tail) { from = 0; to = (lines < nl) ? lines : nl; }
    else { from = (lines < nl) ? nl - lines : 0; to = nl; }
    for (int k = from; k < to; k++) {
        int s = starts[k]; int e = (k + 1 < nl) ? starts[k+1] : n; int ll = e - s; if (ll > 0 && data[s+ll-1] == '\n') ll--; if (ll > 0 && data[s+ll-1] == '\r') ll--;
        char line[TERM_COLS + 1]; int li = 0; for (int j = s; j < s+ll && li < TERM_COLS-1; j++) line[li++] = data[j]; line[li] = 0; buf_line(line, COL_LGRAY);
    }
}
static void cmd_head(char* a) { cmd_head_tail(a, 0); }
static void cmd_tail(char* a) { cmd_head_tail(a, 1); }

static void cmd_wc(char* args) {
    char* p = args; char path[VFS_PATH_MAX]; int have = 0;
    for (;;) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (p[0] == '-') { p++; while (*p && *p != ' ' && *p != '\t') p++; continue; }
        int i = 0; while (*p && *p != ' ' && *p != '\t' && i < VFS_PATH_MAX-1) path[i++] = *p++; path[i] = 0; have = 1;
    }
    static char data[16384]; int n;
    if (have) n = vfs_slurp(g_shell_cwd, path, data, sizeof data); else n = sh_slurp_stdin(data, sizeof data);
    if (have && n < 0) { buf_write("wc: ", COL_LRED); buf_write(path, COL_LRED); buf_write(": No such file\r\n", COL_LRED); g_last_rc = 1; return; }
    int l = 0, w = 0, c = 0, inw = 0;
    for (int i = 0; i < n; i++) { c++; char ch = data[i]; if (ch == '\n') l++; if (ch==' '||ch=='\t'||ch=='\n') inw = 0; else if (!inw) { w++; inw = 1; } }
    char line[64]; int li = 0;
    { char t[12]; u32_to_dec((uint32_t)l, t); for (int k=0;t[k];k++) line[li++]=t[k]; line[li++]=' '; }
    { char t[12]; u32_to_dec((uint32_t)w, t); for (int k=0;t[k];k++) line[li++]=t[k]; line[li++]=' '; }
    { char t[12]; u32_to_dec((uint32_t)c, t); for (int k=0;t[k];k++) line[li++]=t[k]; line[li++]=' '; }
    if (have) { for (int k=0; path[k] && li<TERM_COLS-1;k++) line[li++]=path[k]; }
    line[li] = 0; buf_line(line, COL_LGRAY);
}

static void cmd_env(char* a) { (void)a; for (int i = 0; i < g_env_n; i++) { char line[TERM_COLS+1]; int li=0; const char* pre=g_env_nm[i]; const char* val=g_env_vl[i]; for(int k=0;pre[k]&&li<TERM_COLS-2;k++) line[li++]=pre[k]; line[li++]='='; for(int k=0;val[k]&&li<TERM_COLS-1;k++) line[li++]=val[k]; line[li]=0; buf_line(line, COL_LGRAY); } }
static void cmd_export(char* args) {
    char* p = args; int any = 0;
    for (;;) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        int i = 0; char t[TERM_INPUT_MAX+1]; while (*p && *p != ' ' && *p != '\t' && i < TERM_INPUT_MAX) t[i++] = *p++; t[i] = 0;
        char* e = str_chr(t, '=');
        if (e) { *e = 0; env_set(t, e + 1); }
        else env_set(t, env_get(t) ? env_get(t) : "");
        any = 1;
    }
    if (!any) cmd_env(0);
}

static void cmd_uname(char* args) {
    if (args[0] == '-' && (args[1] == 'a' || args[1] == 'A')) {
        buf_line("Linux fsos 0.2 #1 SMP x86_64 GNU/Linux", COL_WHITE);
    } else {
        buf_line("Linux", COL_WHITE);
    }
}

// ---- 启动期 shell 自检 (由内核在 VFS 初始化后调用, 结果供串口打印) ----
char g_selftest_log[8192];
int  g_selftest_log_len;
int  g_selftest_fail;
static void st_log(const char* s) {
    while (*s && g_selftest_log_len < (int)sizeof g_selftest_log - 1) g_selftest_log[g_selftest_log_len++] = *s++;
    g_selftest_log[g_selftest_log_len] = 0;
}
static void st_case(const char* line, const char* label, const char* expect) {
    static char out[4096]; out[0] = 0;
    g_st_final = out; g_st_final_sz = sizeof out - 1;
    g_stage_in_len = 0; g_stage_in_pos = 0; g_capturing = 0; g_cap_len = 0;
    run_command(line);          // 走完整入口: 含 $VAR 展开
    g_st_final = 0; g_st_final_sz = 0;
    st_log(label); st_log(" => ["); st_log(out); st_log("] ");
    int ok = (expect == 0) || sh_substr(out, expect, 0);
    if (!ok) { g_selftest_fail = 1; st_log("FAIL\r\n"); } else st_log("OK\r\n");
}
// 不捕获执行 (用于 > 重定向等需要真正落盘的场景)
static void st_run(const char* line) {
    g_stage_in_len = 0; g_stage_in_pos = 0; g_capturing = 0; g_cap_len = 0;
    g_st_final = 0; g_st_final_sz = 0;
    run_command(line);
}
void term_shell_selftest(void) {
    g_selftest_log_len = 0; g_selftest_log[0] = 0; g_selftest_fail = 0;
    sh_init_env(); term_init_cmds();
    st_case("pwd", "pwd", "/");
    st_case("ls", "ls", "bin");
    st_case("echo hello", "echo hello", "hello");
    st_case("mkdir /tmp/st", "mkdir", 0);
    st_case("touch /tmp/st/f.txt", "touch", 0);
    st_case("ls /tmp/st", "ls /tmp/st", "f.txt");
    st_run("echo abc > /tmp/st/f.txt");        // 真正写入文件
    st_case("cat /tmp/st/f.txt", "cat", "abc");
    st_run("echo def >> /tmp/st/f.txt");       // 追加
    st_case("cat /tmp/st/f.txt", "cat(append)", "def");
    st_case("ls / | head -n 3", "pipe|head", "bin");
    st_case("grep abc < /tmp/st/f.txt", "grep <", "abc");
    st_case("cat /tmp/st/f.txt | grep def", "pipe|grep", "def");
    st_case("wc -l < /tmp/st/f.txt", "wc <", 0);
    st_case("uname -a", "uname -a", "Linux");
    st_case("echo $HOME", "echo $HOME", "/home/root");
    st_case("cd /tmp && pwd", "cd && pwd", "/tmp");
    st_case("chmod 755 /tmp/st/f.txt", "chmod", 0);
    st_case("unknowncmd", "notfound", "command not found");
    st_log("env HOME="); st_log(env_get("HOME") ? env_get("HOME") : "(null)");
    st_log(" PATH="); st_log(env_get("PATH") ? env_get("PATH") : "(null)"); st_log("\r\n");
    st_log(g_selftest_fail ? "SHELL SELFTEST FAIL\r\n" : "SHELL SELFTEST PASS\r\n");
}

// 诊断: 切换 TTY 字节转储 (输出到串口)
static void cmd_ttydbg(char* a) {
    (void)a;
    g_linux_tty_dbg = g_linux_tty_dbg ? 0 : 1;
    buf_line(g_linux_tty_dbg ? "tty dump ON (serial)" : "tty dump OFF", COL_YELLOW);
}

// 诊断: 以 fd 方式枚举目录 (与 busybox ls 走同一条 getdents64 路径), 打印 d_type 与名字
static void cmd_ddump(char* args) {
    char path[VFS_PATH_MAX]; int have = 0; char* p = args;
    while (*p == ' ' || *p == '\t') p++;
    if (*p) { int i = 0; while (*p && *p != ' ' && *p != '\t' && i < VFS_PATH_MAX-1) path[i++] = *p++; path[i] = 0; have = 1; }
    const char* tp = have ? path : g_shell_cwd;
    int ofd = vfs_open(g_shell_cwd, tp, VFS_O_RDONLY | VFS_O_DIRECTORY, 0);
    if (ofd < 0) { buf_line("ddump: open failed", COL_LRED); return; }
    static char buf[2048];
    int n = vfs_getdents_ofd(ofd, buf, sizeof buf);
    vfs_close(ofd);
    char line[TERM_COLS+1]; int li = 0;
    const char* pre = "records="; for (int i=0;pre[i];i++) line[li++]=pre[i];
    { char t[12]; u32_to_dec((uint32_t)(n<0?0:n), t); for (int i=0;t[i];i++) line[li++]=t[i]; }
    line[li]=0; buf_line(line, COL_YELLOW);
    if (n <= 0) return;
    uint8_t* q = (uint8_t*)buf; int off = 0;
    while (off < n) {
        uint16_t rl = *(uint16_t*)(q+16); uint8_t dt = *(uint8_t*)(q+18); char* nm = (char*)(q+19);
        li = 0;
        const char* pre2 = "  type="; for (int i=0;pre2[i];i++) line[li++]=pre2[i];
        line[li++] = '0'+dt;
        const char* pre3 = " len="; for (int i=0;pre3[i];i++) line[li++]=pre3[i];
        { char t[12]; u32_to_dec(rl, t); for (int i=0;t[i];i++) line[li++]=t[i]; }
        const char* pre4 = " name=["; for (int i=0;pre4[i];i++) line[li++]=pre4[i];
        for (int i = 0; nm[i] && li < TERM_COLS-3; i++) line[li++] = nm[i];
        line[li++]=']'; line[li]=0; buf_line(line, COL_LGRAY);
        q += rl; off += rl;
    }
}

// ---------------- 蓝牙命令（异步，蓝牙状态由桌面轮询推进） ----------------
static void n_append(char* line, int* li, const char* s);
static void n_append_int(char* line, int* li, int v);
static int conn_arg(const char* a,const char* b){while(*a&&*a==*b){a++;b++;}return !*a&&!*b;}
static void bt_text(char* line,int* n,const char* s){while(*s&&*n<TERM_COLS)line[(*n)++]=*s++;line[*n]=0;}
static void cmd_bluetooth(char* args) {
    const char* p=args?args:"";while(*p==' '||*p=='\t')p++;
    bt_status_t st;bt_get_status(&st);int r=0;
    if(conn_arg(p,"on")){r=bt_power_on();if(!r)buf_line("Bluetooth probe requested; check bluetooth status.",COL_LGRAY);}
    else if(conn_arg(p,"off")){bt_power_off();buf_line("FSOS Bluetooth session closed.",COL_LGRAY);}
    else if(conn_arg(p,"scan")){r=bt_scan_request(8);if(!r)buf_line("Searching; use bluetooth list for results.",COL_LGRAY);}
    else if(conn_arg(p,"stop")){r=bt_scan_cancel();if(!r)buf_line("Inquiry cancellation requested.",COL_LGRAY);}
    else if(p[0]=='p'&&p[1]=='a'&&p[2]=='i'&&p[3]=='r'&&p[4]==' '){
        p+=5;while(*p==' ')p++;int index=0,digits=0;
        while(*p>='0'&&*p<='9'&&index<100){index=index*10+*p++-'0';digits++;}
        while(*p==' ')p++;
        if(!digits||*p||index<1||index>bt_device_count()){buf_line("usage: bluetooth pair <list number>",COL_LRED);g_last_rc=1;return;}
        r=bt_pair_request(index-1);if(!r)buf_line("Confirm pairing in the Windows dialog.",COL_LGRAY);
    }else if(conn_arg(p,"list")){
        if(!st.n_devices)buf_line(st.scanning?"Searching; no results yet.":"No discovered devices. Use bluetooth scan.",COL_LGRAY);
        for(int i=0;i<st.n_devices;i++){
            bt_dev_t d;if(bt_device_get(i,&d))break;
            char line[TERM_COLS+1],addr[20],num[12];int n=0;u32_to_dec(i+1,num);bt_addr_str(d.addr,addr);
            bt_text(line,&n,num);bt_text(line,&n,". ");bt_text(line,&n,addr);bt_text(line,&n," ");
            bt_text(line,&n,d.paired?"[paired] ":"");bt_text(line,&n,d.connected?"[connected] ":"");
            bt_text(line,&n,d.name[0]?d.name:"Bluetooth device");buf_line(line,COL_LGRAY);
        }
    }else if(!*p||conn_arg(p,"status")){
        buf_line(st.initializing?"Bluetooth: probing":st.pairing?"Bluetooth: awaiting Windows pairing":st.cancelling?"Bluetooth: stopping inquiry":!st.present?"Bluetooth: no supported adapter":!st.powered?"Bluetooth: session off":st.scanning?"Bluetooth: searching":"Bluetooth: ready",st.powered?COL_LGREEN:COL_LGRAY);
        if(st.present){buf_line(st.host_bridge?"Transport: Windows classic Bluetooth bridge":"Transport: H4 UART (COM2)",COL_LGRAY);buf_line(st.addr_str,COL_LGRAY);}
        if(st.last_error)buf_line(bt_error_string(st.last_error),COL_LRED);
    }else{buf_line("bluetooth [status|on|off|scan|stop|list|pair N]",COL_LRED);g_last_rc=1;return;}
    if(r<0){buf_line(bt_error_string(-r),COL_LRED);g_last_rc=1;}
}

// ---------------- 网络命令 (ifconfig / ping / arp / dhcp) ----------------
static void cmd_ifconfig(char* a) {
    const char* p=a?a:"";while(*p==' '||*p=='\t')p++;
    if(*p){
        if(!conn_arg(p,"up")&&!conn_arg(p,"down")){buf_line("usage: ifconfig [up|down]",COL_LRED);g_last_rc=1;return;}
        if(net_set_enabled(conn_arg(p,"up"))<0){buf_line("ifconfig: no supported network adapter",COL_LRED);g_last_rc=1;return;}
    }
    static char out[1024];
    net_ifconfig(out, sizeof out);
    buf_write(out, COL_LGRAY);
}
static void cmd_arp(char* a) {
    (void)a;
    static char out[1024];
    net_arp_dump(out, sizeof out);
    buf_write(out, COL_LGRAY);
}
static void cmd_dhcp(char* a) {
    (void)a;
    if(net_dhcp_start()!=0){buf_line("dhcp: enable a connected network adapter first",COL_LRED);g_last_rc=1;return;}
    buf_line("DHCP requested; use ifconfig to check the address.",COL_LGRAY);
}
static int net_parse_ip(const char* s, uint8_t ip[4]) {
    int v[4], n = 0, cur = 0, digits = 0;
    for (; *s; s++) {
        if (*s >= '0' && *s <= '9') { cur = cur * 10 + (*s - '0'); digits = 1; if (cur > 255) return -1; }
        else if (*s == '.') { if (!digits || n >= 3) return -1; v[n++] = cur; cur = 0; digits = 0; }
        else break;
    }
    if (!digits || n != 3) return -1;
    v[n] = cur;
    for (int i = 0; i < 4; i++) ip[i] = (uint8_t)v[i];
    return 0;
}
static void n_append(char* line, int* li, const char* s) { while (*s) line[(*li)++] = *s++; }
static void n_append_int(char* line, int* li, int v) {
    char t[12]; int ti = 0;
    if (v == 0) t[ti++] = '0';
    while (v) { t[ti++] = (char)('0' + v % 10); v /= 10; }
    while (ti) line[(*li)++] = t[--ti];
}
static void cmd_ping(char* args) {
    char* p = args;
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) { buf_line("usage: ping [-c count] <ip>", COL_LRED); g_last_rc = 1; return; }
    int count = 4;
    char ipstr[32]; int i = 0;
    if (p[0] == '-' && p[1] == 'c') {              // ping -c N <ip>
        p += 2; while (*p == ' ') p++;
        int c = 0; while (*p >= '0' && *p <= '9') { c = c * 10 + (*p - '0'); p++; }
        if (c > 0) count = c > 10 ? 10 : c;
        while (*p == ' ' || *p == '\t') p++;
    }
    while (*p && *p != ' ' && *p != '\t' && i < 31) ipstr[i++] = *p++;
    ipstr[i] = 0;
    uint8_t ip[4];
    if (net_parse_ip(ipstr, ip) != 0) { buf_line("ping: bad address", COL_LRED); g_last_rc = 1; return; }
    int ok = 0;
    for (int s = 1; s <= count; s++) {
        int rtt = net_ping(ip, 800);
        char line[160]; int li = 0;
        if (rtt >= 0) {
            n_append(line, &li, "64 bytes from ");
            n_append(line, &li, ipstr);
            n_append(line, &li, ": icmp_seq=");
            n_append_int(line, &li, s);
            n_append(line, &li, " time=");
            n_append_int(line, &li, rtt);
            n_append(line, &li, " ms");
            ok++;
        } else {
            n_append(line, &li, "Request timeout for icmp_seq=");
            n_append_int(line, &li, s);
        }
        line[li] = 0;
        buf_line(line, rtt >= 0 ? COL_LGREEN : COL_LRED);
    }
    { char line[160]; int li = 0;
      n_append(line, &li, "--- "); n_append(line, &li, ipstr); n_append(line, &li, " ping statistics ---");
      line[li] = 0; buf_line(line, COL_LGRAY); }
    { char line[160]; int li = 0;
      n_append_int(line, &li, count); n_append(line, &li, " packets transmitted, ");
      n_append_int(line, &li, ok);    n_append(line, &li, " received");
      line[li] = 0; buf_line(line, COL_LGRAY); }
    if (ok == 0) g_last_rc = 1;
}

// ---------------- DNS / TCP / wget (域名解析 + TCP 连接 + 下载) ----------------
static void net_log_cb(const char* msg, int color) {
    int c = COL_WHITE;
    switch (color) {
        case NET_LOG_OK:   c = COL_LGREEN; break;
        case NET_LOG_ERR:  c = COL_LRED;   break;
        case NET_LOG_WARN: c = COL_YELLOW; break;
        case NET_LOG_INFO: c = COL_LGRAY;  break;
        default:           c = COL_WHITE;  break;
    }
    buf_line((char*)msg, c);
}

static void cmd_dns(char* args) {
    char* p = args;
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) { buf_line("usage: dns <host>  (解析域名到 IPv4)", COL_LRED); g_last_rc = 1; return; }
    char host[128]; int i = 0;
    while (*p && *p != ' ' && *p != '\t' && i < 127) host[i++] = *p++; host[i] = 0;
    uint8_t ip[4];
    int r = net_dns_resolve(host, ip, 3000);
    if (r == 0) {
        char line[160]; int li = 0;
        n_append(line, &li, host); n_append(line, &li, " -> ");
        char b[16]; net_ip_str(ip, b); n_append(line, &li, b);
        line[li] = 0; buf_line(line, COL_LGREEN);
    } else {
        char line[160]; int li = 0;
        n_append(line, &li, "dns: 解析失败 (无网络/无响应) "); n_append(line, &li, host);
        line[li] = 0; buf_line(line, COL_LRED); g_last_rc = 1;
    }
}

static void cmd_tcp(char* args) {
    char* p = args;
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) { buf_line("usage: tcp <host> <port>  (TCP 连接测试)", COL_LRED); g_last_rc = 1; return; }
    char host[128]; int i = 0;
    while (*p && *p != ' ' && *p != '\t' && i < 127) host[i++] = *p++; host[i] = 0;
    while (*p == ' ' || *p == '\t') p++;
    int port = 0; while (*p >= '0' && *p <= '9') { port = port * 10 + (*p++ - '0'); }
    if (port <= 0 || port > 65535) { buf_line("tcp: 无效端口", COL_LRED); g_last_rc = 1; return; }
    uint8_t ip[4];
    if (net_dns_resolve(host, ip, 3000) != 0) { buf_line("tcp: 无法解析主机 (无网络?)", COL_LRED); g_last_rc = 1; return; }
    char line[160]; int li = 0;
    n_append(line, &li, "tcp: 连接 "); char b[16]; net_ip_str(ip, b); n_append(line, &li, b);
    n_append(line, &li, ":"); n_append_int(line, &li, port); buf_line(line, COL_LGRAY);
    void* conn = 0;
    int r = net_tcp_connect(ip, (uint16_t)port, &conn, 5000);
    if (r == 0) {
        buf_line("tcp: 三次握手完成, 连接已建立 (ESTABLISHED)", COL_LGREEN);
        net_tcp_close(conn);
        buf_line("tcp: 已关闭连接", COL_LGRAY);
    } else {
        buf_line("tcp: 连接失败/超时 (网络不可达或端口未开放)", COL_LRED); g_last_rc = 1;
    }
}

static void cmd_wget(char* args) {
    char* p = args;
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) { buf_line("usage: wget <url>  (http://host[:port]/path)", COL_LRED); g_last_rc = 1; return; }
    char url[256]; int i = 0;
    while (*p && *p != ' ' && *p != '\t' && i < 255) url[i++] = *p++; url[i] = 0;
    static char out[65536];
    int body_off = 0;
    int n = net_wget(url, out, (int)sizeof out, &body_off, net_log_cb);
    if (n < 0) { buf_line("wget: 下载失败", COL_LRED); g_last_rc = 1; return; }
    // 决定保存文件名
    char name[64]; name[0] = 0;
    {
        const char* s = url;
        if (s[0]=='h'&&s[1]=='t'&&s[2]=='t'&&s[3]=='p'&&s[4]==':'&&s[5]=='/'&&s[6]=='/') s += 7;
        const char* sl = str_chr(s, '/');
        const char* base = (sl && sl[1]) ? sl + 1 : 0;
        int ni = 0;
        if (base) { for (int k = 0; base[k] && base[k] != '?' && base[k] != '#' && ni < 62; k++) name[ni++] = base[k]; }
        if (ni == 0) { const char* ix = "index.html"; for (int k = 0; ix[k] && ni < 62; k++) name[ni++] = ix[k]; }
        name[ni] = 0;
    }
    int w = vfs_dump(g_shell_cwd, name, out, n, 0);
    char line[160]; int li = 0;
    n_append(line, &li, "已保存 ");
    if (g_shell_cwd[0] == '/' && g_shell_cwd[1] == 0) n_append(line, &li, "/");
    else { n_append(line, &li, g_shell_cwd); if (line[li-1] != '/') n_append(line, &li, "/"); }
    n_append(line, &li, name);
    n_append(line, &li, " ("); n_append_int(line, &li, w > 0 ? w : n); n_append(line, &li, " 字节)");
    line[li] = 0; buf_line(line, COL_LGREEN);
}

// 阶段6: 运行磁盘原始区的静态 busybox (bb [args...])
static void cmd_bb(char* args) {
    static char a0[] = "busybox";
    static char ab[8][128];
    static const char* av[10];
    av[0] = a0; int ac = 1;
    char* p = args;
    for (;;) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p || ac >= 9) break;
        int i = 0;
        while (*p && *p != ' ' && *p != '\t' && i < 127) ab[ac-1][i++] = *p++;
        ab[ac-1][i] = 0;
        av[ac] = ab[ac-1];
        ac++;
    }
    av[ac] = 0;
    int pid = linux_exec_big(av, ac);
    if (pid < 0) buf_line("bb: failed to launch busybox", COL_LRED);
    else         buf_line("busybox: started", COL_LGREEN);
}

// ---- Linux 进程 TTY 桥 ----
// Linux ELF 的 fd 1/2 输出接到本终端窗口 (而非串口), fd 0 读终端输入。
void term_tty_out(const char* s, int n) {
    int cap = g_capturing; char* d = g_cap_dst; int sz = g_cap_dst_sz; int l = g_cap_len;
    g_capturing = 0;                        // 强制落到终端屏幕
    buf_write_n(s, n, COL_LGREEN);
    g_capturing = cap; g_cap_dst = d; g_cap_dst_sz = sz; g_cap_len = l;
}
int term_tty_in(char* dst, int max) { (void)dst; (void)max; return 0; }

extern char __kernel_end[];

static void cmd_meminfo(char* args) { (void)args;
    char tmp[16];
    uint32_t size = (uint32_t)((uintptr_t)__kernel_end - 0x100000u);
    u32_to_hex((uint32_t)(uintptr_t)__kernel_end, tmp);
    line2("Kernel end : ", tmp, COL_WHITE);
    u32_to_dec(size / 1024, tmp);
    line2("Kernel size: ", tmp, COL_WHITE);
    buf_line("Base 0x00100000  FB 0xA0000 (64KB)", COL_LGRAY);
}

static void cmd_uptime(char* args) { (void)args;
    uint32_t ms = get_ticks();
    char tmp[16];
    u32_to_dec(ms / 1000u, tmp);
    line2("Uptime     : ", tmp, COL_WHITE);
    u32_to_dec(ms % 1000u, tmp);
    line2("  millis   : ", tmp, COL_WHITE);
    buf_line("  (PIT timer, 1000 Hz)", COL_LGRAY);
}

static void cmd_diskinfo(char* args) { (void)args;
    uint16_t id[256];
    // ATA IDENTIFY (master, PIO)
    outb(0x1F6, 0xA0);
    outb(0x1F1, 0); outb(0x1F2, 0); outb(0x1F3, 0);
    outb(0x1F4, 0); outb(0x1F5, 0);
    outb(0x1F7, 0xEC);
    int ok = -1;
    for (int i = 0; i < 100000; i++) {
        uint8_t st = inb(0x1F7);
        if (st & 0x80) continue;          // BSY
        if (st & 0x01) break;             // ERR
        if (st & 0x08) {                  // DRQ
            for (int j = 0; j < 256; j++) id[j] = inw(0x1F0);
            ok = 0;
            break;
        }
    }
    if (ok != 0) {
        buf_line("No ATA drive responded", COL_LRED);
        return;
    }
    char model[41];
    for (int i = 0; i < 20; i++) {
        model[i * 2]     = (char)(id[27 + i] >> 8);
        model[i * 2 + 1] = (char)(id[27 + i] & 0xFF);
    }
    model[40] = '\0';
    int e = 39;
    while (e > 0 && model[e] == ' ') { model[e] = '\0'; e--; }
    uint32_t sectors = (uint32_t)id[60] | ((uint32_t)id[61] << 16);
    char tmp[16];
    buf_write("Model : ", COL_LGRAY);
    buf_write(model, COL_WHITE);
    buf_newline();
    buf_write("Size  : ", COL_LGRAY);
    u32_to_dec(sectors / 2048, tmp);
    buf_write(tmp, COL_WHITE);
    buf_write(" MB (", COL_LGRAY);
    u32_to_dec(sectors, tmp);
    buf_write(tmp, COL_WHITE);
    buf_write(" sectors)", COL_LGRAY);
    buf_newline();
}

static void cmd_users(char* args) { (void)args;
    char tmp[16];
    char line[TERM_COLS + 1];
    int cnt = user_count();
    buf_write("Total users: ", COL_LGRAY);
    u32_to_dec((uint32_t)cnt, tmp);
    buf_write(tmp, COL_WHITE);
    buf_newline();
    for (int i = 0; i < cnt; i++) {
        const UserRec* u = user_get(i);
        if (!u) break;
        int j = 0;
        if (i < 10) line[j++] = (char)('0' + i);
        line[j++] = ' ';
        for (int c = 0; u->name[c] && j < TERM_COLS - 9; c++) line[j++] = u->name[c];
        for (; j < TERM_COLS - 9; j++) line[j] = ' ';
        const char* r = (u->role == ROLE_ADMIN) ? "[admin]" : "[user]";
        for (int c = 0; r[c] && j < TERM_COLS; c++) line[j++] = r[c];
        line[j] = '\0';
        buf_line(line, (u->role == ROLE_ADMIN) ? COL_YELLOW : COL_WHITE);
    }
}

static void cmd_useradd(char* args) {
    char* p = args;
    char* name = next_tok(&p);
    char* pass = next_tok(&p);
    char* role = next_tok(&p);
    if (!name || !pass) {
        buf_line("usage: useradd <name> <pass> [1=admin]", COL_LRED);
        return;
    }
    uint8_t r = (role && role[0] == '1') ? ROLE_ADMIN : ROLE_NORMAL;
    int rc = user_add(name, pass, r);
    if (rc == 0) {
        user_save();
        buf_line("user added", COL_LGREEN);
    } else if (rc == -2) {
        buf_line("ERROR: name already exists", COL_LRED);
    } else {
        buf_line("ERROR: cannot add user", COL_LRED);
    }
}

static void cmd_userdel(char* args) {
    char* p = args;
    char* name = next_tok(&p);
    if (!name) {
        buf_line("usage: userdel <name>", COL_LRED);
        return;
    }
    int idx = user_find(name);
    if (idx < 0) {
        buf_line("ERROR: user not found", COL_LRED);
        return;
    }
    int rc = user_remove(idx);
    if (rc == 0) {
        user_save();
        buf_line("user deleted", COL_LGREEN);
    } else if (rc == -2) {
        buf_line("ERROR: cannot delete last admin", COL_LRED);
    } else {
        buf_line("ERROR: cannot delete", COL_LRED);
    }
}

static void cmd_passwd(char* args) {
    char* p = args;
    char* name = next_tok(&p);
    char* pass = next_tok(&p);
    if (!name || !pass) {
        buf_line("usage: passwd <name> <pass>", COL_LRED);
        return;
    }
    int idx = user_find(name);
    if (idx < 0) {
        buf_line("ERROR: user not found", COL_LRED);
        return;
    }
    user_setpass(idx, pass);
    user_save();
    buf_line("password changed", COL_LGREEN);
}

static void cmd_setrole(char* args) {
    char* p = args;
    char* name = next_tok(&p);
    char* role = next_tok(&p);
    if (!name || !role) {
        buf_line("usage: setrole <name> <0|1>", COL_LRED);
        return;
    }
    int idx = user_find(name);
    if (idx < 0) {
        buf_line("ERROR: user not found", COL_LRED);
        return;
    }
    uint8_t r = (role[0] == '1') ? ROLE_ADMIN : ROLE_NORMAL;
    // 不允许移除最后一个管理员
    if (r == ROLE_NORMAL && user_get(idx)->role == ROLE_ADMIN) {
        int admins = 0;
        for (int i = 0; i < user_count(); i++)
            if (user_get(i)->role == ROLE_ADMIN) admins++;
        if (admins <= 1) {
            buf_line("ERROR: last admin cannot be demoted", COL_LRED);
            return;
        }
    }
    user_setrole(idx, r);
    user_save();
    buf_line("role updated", COL_LGREEN);
}

static void cmd_theme(char* args) {
    if (!perm_can_modify()) { buf_line("permission denied (need root/admin)", COL_LRED); return; }
    char* p = args;
    char* tok = next_tok(&p);
    if (!tok || tok[0] < '0' || tok[0] > '2' || tok[1] != '\0') {
        buf_line("usage: theme 0|1|2   (0=blue 1=dark 2=green)", COL_LRED);
        return;
    }
    sysconf()->theme = (uint8_t)(tok[0] - '0');
    if (sysconf_save() == 0) {
        char msg[32];
        const char* names[3] = {"blue", "dark", "green"};
        // 安全拼接
        int i = 0;
        const char* pre = "theme set to ";
        while (pre[i]) { msg[i] = pre[i]; i++; }
        int j = 0;
        while (names[sysconf()->theme][j] && i < 30) { msg[i++] = names[sysconf()->theme][j++]; }
        msg[i] = '\0';
        buf_line(msg, COL_LGREEN);
        buf_line("(applies on next desktop launch; core untouched)", COL_LGRAY);
    } else {
        buf_line("ERROR: cannot save config", COL_LRED);
    }
}

static void cmd_config(char* args) { (void)args;
    sysconf_t* c = sysconf();
    buf_write("hostname : ", COL_LGRAY);
    buf_write(c->hostname, COL_WHITE);
    buf_newline();
    buf_write("theme    : ", COL_LGRAY);
    const char* names[3] = {"blue", "dark", "green"};
    uint8_t t = c->theme < 3 ? c->theme : 0;
    buf_write(names[t], COL_WHITE);
    buf_newline();
    buf_write("wallpaper: COL ", COL_LGRAY);
    char tmp[8]; u32_to_dec(c->wallpaper, tmp);
    buf_write(tmp, COL_WHITE);
    buf_newline();
    buf_line("core: read-only (kernel region protected)", COL_ORANGE);
}

static void cmd_ver(char* args) { (void)args;
    buf_line("FSOS (Freedom Security OS) v0.2  (i686 kernel)", COL_WHITE);
    buf_line("Terminal 1.0  root shell", COL_LGREEN);
}

// 列出全部系统驱动及其状态 (root 可经 krn.driver_load() 加载动态驱动)
static void cmd_drivers(char* args) { (void)args;
    char line[TERM_COLS + 1];
    int n = drv_count();
    buf_write("Drivers (", COL_LGRAY);
    char tmp[8]; u32_to_dec((uint32_t)n, tmp);
    buf_write(tmp, COL_WHITE);
    buf_write("):", COL_LGRAY);
    buf_newline();
    for (int i = 0; i < n; i++) {
        driver_t* d = drv_get(i);
        if (!d) break;
        int j = 0;
        for (int c = 0; d->name[c] && j < 10; c++) line[j++] = d->name[c];
        for (; j < 10; j++) line[j] = ' ';
        const char* t = drv_type_str(d->type);
        for (int c = 0; t[c] && j < 18; c++) line[j++] = t[c];
        for (; j < 18; j++) line[j] = ' ';
        const char* st = drv_status_str(d->status);
        for (int c = 0; st[c] && j < 26; c++) line[j++] = st[c];
        for (; j < 26; j++) line[j] = ' ';
        for (int c = 0; d->desc[c] && j < TERM_COLS; c++) line[j++] = d->desc[c];
        line[j] = '\0';
        buf_line(line, (d->status > 0) ? COL_LGREEN
                    : (d->status < 0) ? COL_LRED : COL_LGRAY);
    }
    buf_line("core drivers are read-only; root can register extras.", COL_ORANGE);
}

// ---- 统一 run：包/脚本/程序 ----
static int run_str_has_ext(const char* name, const char* ext) {
    int nl = str_len(name), el = str_len(ext);
    if (el > nl) return 0;
    for (int i = 0; i < el; i++) {
        char a = name[nl - el + i], b = ext[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a + ('a' - 'A'));
        if (b >= 'A' && b <= 'Z') b = (char)(b + ('a' - 'A'));
        if (a != b) return 0;
    }
    return 1;
}

static void cmd_run(char* args) {
    while (*args == ' ') args++;
    if (!*args) { buf_line("usage: run <file>", COL_LGRAY); return; }
    char name[TERM_INPUT_MAX + 1];
    int ni = 0;
    while (args[ni] && args[ni] != ' ' && ni < TERM_INPUT_MAX) { name[ni] = args[ni]; ni++; }
    name[ni] = 0;
    if (name[0] == '.' && name[1] == '/') {
        for (int i = 0; i <= ni - 2; i++) name[i] = name[i + 2];
    }

    // ELF 直接交给 Linuxulator。二进制文件必须走 fs_read_bin()，不能当文本处理。
    if (run_str_has_ext(name, ".elf")) {
        int pid = linux_exec(name);
        if (pid < 0) {
            buf_write("ELF start failed: ", COL_LRED); buf_write(name, COL_LRED);
            buf_newline();
        } else {
            buf_write("ELF started: ", COL_LGREEN); buf_write(name, COL_WHITE);
            buf_line("", COL_WHITE);
        }
        return;
    }

    char src[FS_MAX_SIZE + 1];
    int n = fs_read(name, src, FS_MAX_SIZE + 1);
    if (n < 0) {
        buf_write("file not found: ", COL_LRED); buf_write(name, COL_LRED); buf_newline();
        return;
    }
    src[n] = 0;

    // .sh/.bash/.command/.cmd/.bat：逐行通过同一个 run_command() 执行。
    // 这是 FSOS 的轻量脚本格式，不是假装完整实现 bash。
    if (run_str_has_ext(name, ".sh") || run_str_has_ext(name, ".bash") ||
        run_str_has_ext(name, ".command") || run_str_has_ext(name, ".cmd") ||
        run_str_has_ext(name, ".bat") || (src[0] == '#' && src[1] == '!')) {
        char* line = src;
        for (;;) {
            char* end = line;
            while (*end && *end != '\n' && *end != '\r') end++;
            char saved = *end;
            *end = 0;
            while (*line == ' ' || *line == '\t') line++;
            if (*line && *line != '#') {
                // Windows 风格 @echo off / shell set 语句按无操作处理。
                if (str_cmp(line, "@echo off") != 0 && str_cmp(line, "echo off") != 0 &&
                    str_cmp(line, "set -e") != 0 && str_cmp(line, "set +e") != 0 &&
                    str_cmp(line, "set -u") != 0 && str_cmp(line, "set +u") != 0) {
                    run_command(line);
                }
            }
            if (!saved) break;
            line = end + 1;
            while (*line == '\r' || *line == '\n') line++;
            if (!*line) break;
        }
        buf_write("script finished: ", COL_LGREEN); buf_line(name, COL_WHITE);
        return;
    }

    // Python/C/Java：复用现有语言运行时。
    const char* lang = 0;
    if (run_str_has_ext(name, ".py")) lang = "Python";
    else if (run_str_has_ext(name, ".c") || run_str_has_ext(name, ".cc") ||
             run_str_has_ext(name, ".cpp") || run_str_has_ext(name, ".cxx")) lang = "C/C++";
    else if (run_str_has_ext(name, ".java")) lang = "Java";
    if (!lang) {
        buf_write("unsupported executable type: ", COL_LRED); buf_write(name, COL_LRED); buf_newline();
        buf_line("supported: .py .sh .bash .command .cmd .bat .elf .c .cpp .java", COL_LGRAY);
        return;
    }
    console_clear();
    int rc = lang_launch(lang, src, name);
    char outbuf[4096];
    int on = console_drain(outbuf, (int)sizeof(outbuf)-1);
    if(on<0) on=0;
    if(on>(int)sizeof(outbuf)-1) on=(int)sizeof(outbuf)-1;
    outbuf[on]=0;
    if(outbuf[0]) buf_write(outbuf, rc==0 ? COL_WHITE : COL_LRED);
    if (rc == 0) {
        buf_write("program finished: ", COL_LGREEN); buf_line(name, COL_WHITE);
    } else {
        buf_write("program failed: ", COL_LRED); buf_line(name, COL_LRED);
    }
}

// ---- 系统电源 ----
static void sys_reboot(void) {
    vga_clear(COL_BLACK);
    vga_draw_text_center(90, "Rebooting...", COL_WHITE, COL_BLACK);
    for (volatile int i = 0; i < 2000000; i++) { }
    if (reboot_system() != 0) outb(0x64, 0xFE);
}

static void sys_poweroff(void) {
    vga_clear(COL_BLACK);
    vga_draw_text_center(90, "Power off...", COL_WHITE, COL_BLACK);
    for (volatile int i = 0; i < 2000000; i++) { }
    // 不再以 cli; hlt 充当“关机”。没有可用 ACPI 时让命令返回，避免 VMware 显示
    // “CPU is disabled by guest”而让用户误以为系统完成了真正断电。
    if (poweroff_system() != 0) {
        vga_draw_text_center(116, "ACPI power-off unavailable", COL_LRED, COL_BLACK);
    }
}

// 注册全部内置命令 (放在所有 cmd_* 定义之后, 以便引用其函数指针)
static void term_init_cmds(void) {
    g_ncmds=0;
    cmd_add("help",cmd_help,"Linux compatibility help",0,0);
    cmd_add("clear",cmd_clear,"clear screen",0,0);
}

// ============================================================
// 命令分发
// ============================================================
void run_command(const char* line) {
    if (!line) return;
    if (linux_console_status(0)>0) {
        char input[202]; int n=0;
        while(line[n] && n<200) { input[n]=line[n]; n++; }
        input[n++]='\n';
        if(linux_console_input(0,input,n)<0) buf_line("Input not accepted.",COL_LRED);
        return;
    }
    if (!*line) return;
    if (!str_cmp(line,"clear")) { g_nlines=0; return; }
    if (!str_cmp(line,"help")) {
        buf_line("Linux compatibility: BusyBox ash -c (cwd retained)",COL_WHITE);
        buf_line("Try echo, pwd, cd, ls, cat, uname. Ctrl+C cancels.",COL_LGRAY);
        buf_line("sh opens a persistent shell. Ctrl+D sends EOF. SSH/VS Code pending.",COL_LGRAY);
        return;
    }
    if (linux_console_command(0,line)==-16)
        buf_line("Command running; Ctrl+C cancels.",COL_LRED);
}

static int terminal_poll_linux(void) {
    char output[1024];
    int n=linux_console_poll(0,output,sizeof output);
    if (n>0) buf_write_n(output,n,COL_WHITE);
    return n>0;
}

int         term_cmd_count(void)      { return g_ncmds; }
const char* term_cmd_name(int i)      { return (i >= 0 && i < g_ncmds) ? g_cmds[i].name : 0; }

// 记录历史 (去重相邻)
static void hist_add(const char* cmd) {
    if (g_hist_cnt > 0 && str_cmp(g_cmdhist[g_hist_cnt - 1], cmd) == 0) return;
    if (g_hist_cnt < TERM_CMD_HIST) {
        str_cpy(g_cmdhist[g_hist_cnt], cmd);
        g_hist_cnt++;
    } else {
        for (int i = 0; i < TERM_CMD_HIST - 1; i++) str_cpy(g_cmdhist[i], g_cmdhist[i + 1]);
        str_cpy(g_cmdhist[TERM_CMD_HIST - 1], cmd);
    }
}

// ============================================================
// 内置 C 终端主循环
// ------------------------------------------------------------
// 这是 FSOS 自带的轻量终端实现。当前系统终端默认走
// Better terminal (见下方 terminal_run), 本函数作为回退路径:
// 当内核未编译 MicroPython 时 (mp_available() == 0), 保证"终端"
// 仍然是一个可用的入口, 而不是只剩一句"功能未启用"的提示。
// ============================================================
static void terminal_run_c(void) {
    g_nlines = 0;
    g_inlen = 0; g_input[0] = '\0';
    g_hist_cnt = 0; g_hist_pos = 0; g_hist_scratch[0] = '\0';
    g_edit_row = -1;     // 默认用底部输入行

    // 终端以 ROOT 身份运行: 可修改除核心以外的所有配置
    perm_set_role(ROLE_ROOT);
    sysconf_load();
    sh_init_env();      // 初始化 shell 环境变量与 cwd
    term_init_cmds();   // 构建命令表 (表驱动)

    buf_line("FSOS Terminal", COL_YELLOW);
    buf_line("You are logged in as root (highest privileges).", COL_LGREEN);
    buf_line("Type 'help' for commands, 'exit' to return to desktop.", COL_LGRAY);
    buf_line("F2: toggle Chinese pinyin input.", COL_LGRAY);
    buf_line("Tip: click any line in the output to type a command there.", COL_LGRAY);
    buf_newline();

    static mouse_state_t g_prev_mouse = {0};

    for (;;) {
        terminal_poll_linux();
        term_draw();
        gfx_flip();              // 刷新画面 (终端用 kb_poll 非阻塞, 需手动翻页)

        // 鼠标: 检测左键按下边沿 -> 在返回页点击位置开启活动输入行
        mouse_state_t m;
        mouse_get(&m);
        if (m.left && !g_prev_mouse.left) {
            if (m.y >= 14) {
                int row = (m.y - 14) / 8;
                int vis_rows = term_visible_rows();
                if (row >= vis_rows - 1) {
                    g_edit_row = -1;        // 点到底部输入行区域 => 用底部输入
                } else {
                    g_edit_row = row;       // 点中返回页某行 => 在该行输入
                    g_inlen = 0; g_input[0] = '\0';
                    g_hist_pos = g_hist_cnt;
                }
            }
        }
        g_prev_mouse = m;

        // 键盘: 非阻塞, 处理所有排队按键 (鼠标点击不阻塞键盘)
        int k;
        while ((k = kb_poll()) != 0) {
            if (k == 3) {
                linux_console_cancel(0); buf_line("^C",COL_LGRAY);
                g_inlen=0; g_input[0]=0; g_edit_row=-1; g_hist_pos=g_hist_cnt;
                continue;
            }
            if (k == 4) {
                if (!g_inlen) { linux_console_eof(0); continue; }
                k=KEY_ENTER;
            }
            // F2: 切换拼音输入法
            if (k == KEY_F2) {
                pinyin_toggle();
                continue;
            }
            // 拼音模式: 字母/空格/数字/退格/Esc 送入拼音引擎
            if (pinyin_active() && ((k >= 'a' && k <= 'z') || k == ' ' ||
                (k >= '1' && k <= '9') || k == KEY_BS || k == KEY_ESC)) {
                int r = pinyin_feed(k);
                if (r == -1) {
                    // 选出汉字: 插入 UTF-8 到输入缓冲
                    const char* out = pinyin_get_output();
                    for (int i = 0; out[i] && g_inlen < TERM_INPUT_MAX; i++) {
                        g_input[g_inlen++] = out[i];
                    }
                    g_input[g_inlen] = '\0';
                }
                continue;
            }
            if (k >= 32 && k <= 126) {
                if (g_inlen < TERM_INPUT_MAX) {
                    g_input[g_inlen++] = (char)k;
                    g_input[g_inlen] = '\0';
                }
            } else if (k == KEY_BS) {
                if (g_inlen > 0) { g_inlen--; g_input[g_inlen] = '\0'; }
            } else if (k == KEY_ENTER) {
                // 提交提示符行到滚动缓冲
                char full[TERM_INPUT_MAX + 24];
                str_cpy(full, PROMPT);
                str_cpy(full + str_len(PROMPT), g_input);
                buf_line(full, COL_LGREEN);

                g_edit_row = -1;             // 退出活动输入行

                if (g_inlen == 0 && !linux_console_status(0)) continue;
                if (str_cmp(g_input, "exit") == 0 && !linux_console_status(0)) return;

                hist_add(g_input);
                run_command(g_input);
                g_inlen = 0; g_input[0] = '\0';
                g_hist_pos = g_hist_cnt;
            } else if (k == KEY_UP) {
                if (g_hist_cnt > 0) {
                    if (g_hist_pos == g_hist_cnt) str_cpy(g_hist_scratch, g_input);
                    if (g_hist_pos > 0) {
                        g_hist_pos--;
                        str_cpy(g_input, g_cmdhist[g_hist_pos]);
                        g_inlen = str_len(g_input);
                    }
                }
            } else if (k == KEY_DOWN) {
                if (g_hist_pos < g_hist_cnt) {
                    g_hist_pos++;
                    if (g_hist_pos < g_hist_cnt) {
                        str_cpy(g_input, g_cmdhist[g_hist_pos]);
                        g_inlen = str_len(g_input);
                    } else {
                        str_cpy(g_input, g_hist_scratch);
                        g_inlen = str_len(g_input);
                    }
                }
            } else if (k == KEY_ESC) {
                if (g_edit_row >= 0) {       // ESC 优先取消活动输入行
                    g_edit_row = -1;
                    g_inlen = 0; g_input[0] = '\0';
                    g_hist_pos = g_hist_cnt;
                } else {
                    return;                   // 否则退出终端
                }
            }
        }

        // 无输入时让出 CPU (等待键盘/鼠标中断唤醒)
        __asm__ volatile("sti; hlt");
        g_idle_ticks++;   // 计入空闲统计
    }
}


// ============================================================
// 原生窗口终端（WM app_t 后端）
// ============================================================
// 第一性原则：终端必须是“窗口”，而不是阻塞 wm_demo_run() 的模态循环。
// 这样桌面可以继续负责焦点、最小化、关闭、Alt+Tab、Dock 与电源操作。
// Better terminal/MicroPython 保留给 legacy terminal_run()，窗口终端使用同一命令表。
static int g_term_open = 0;
static int g_term_cursor_phase = 1;

static int terminal_output_rows(int out_h, int rh) {
    int rows = out_h / (rh > 0 ? rh : 1);
    return rows < 1 ? 1 : rows;
}

static int terminal_scroll_max(int rows) {
    int maxs = g_nlines - rows;
    return maxs > 0 ? maxs : 0;
}

static void terminal_scroll_clamp(int rows) {
    int maxs = terminal_scroll_max(rows);
    if (g_scroll_lines < 0) g_scroll_lines = 0;
    if (g_scroll_lines > maxs) g_scroll_lines = maxs;
}

static void terminal_scroll_page(int direction, int rows) {
    int step = rows > 3 ? rows - 3 : 1;
    if (direction < 0) g_scroll_lines += step;
    else if (direction > 0) g_scroll_lines -= step;
    terminal_scroll_clamp(rows);
}

static void terminal_scroll_lines(int delta, int rows) {
    g_scroll_lines += delta;
    terminal_scroll_clamp(rows);
}

static void terminal_scroll_home(int rows) {
    (void)rows;
    g_scroll_lines = terminal_scroll_max(rows);
}

static void terminal_scroll_end(void) {
    g_scroll_lines = 0;
}

static void terminal_reset_state(void) {
    g_nlines = 0;
    g_inlen = 0;
    g_input[0] = '\0';
    g_hist_cnt = 0;
    g_hist_pos = 0;
    g_hist_scratch[0] = '\0';
    g_edit_row = -1;
    g_scroll_lines = 0;
    g_term_rows_last = 1;
    g_term_cursor_phase = 1;
    perm_set_role(ROLE_ROOT);
    sysconf_load();
    sh_init_env();
    term_init_cmds();
    buf_line("FSOS Terminal", COL_YELLOW);
    buf_line("root@fsos:~#  ready", COL_LGREEN);
    buf_line("Type 'help' for commands.", COL_LGRAY);
    buf_line("Enter executes; Esc/Ctrl+D closes the terminal.", COL_LGRAY);
    buf_newline();
}

void terminal_open(void) {
    terminal_reset_state();
    g_term_open = 1;
}

static int term_out_x,term_out_y,term_out_w,term_out_h;
void terminal_draw(int x,int y,int w,int h){
    if(!g_term_open) terminal_open();
    uint8_t panel=theme_get_color_idx(COLOR_BG_PANEL),title=theme_get_color_idx(COLOR_BG_TITLE),field=theme_get_color_idx(COLOR_FIELD),fg=theme_get_color_idx(COLOR_FG),soft=theme_get_color_idx(COLOR_FG_SOFT),accent=theme_get_color_idx(COLOR_ACCENT);
    int fh=theme_get_font_h(FONT_TOKEN_BODY),cw=theme_get_font_w(FONT_TOKEN_ASCII),rh=fh+4,header=fh+12,status=fh+8;
    int input_y=y+h-status-rh-12;
    term_out_x=x+6;term_out_y=y+header+6;term_out_w=w-12;term_out_h=input_y-term_out_y-6;if(term_out_h<0)term_out_h=0;
    int rows=terminal_output_rows(term_out_h,rh);g_term_rows_last=rows;terminal_scroll_clamp(rows);
    int start=g_nlines-rows-g_scroll_lines;if(start<0)start=0;
    int geom=term_out_w*4096+term_out_h;
    int delta=g_draw_scroll_base-start;
    int use_incr=(g_draw_scroll_base>=0 && geom==g_draw_geom_hash && delta!=0 && delta>-rows && delta<rows);
    if(use_incr){
        gfx_fill_idx(x,y,x+w-1,term_out_y-1,panel);
        if(term_out_y+term_out_h<=y+h-1) gfx_fill_idx(x,term_out_y+term_out_h,x+w-1,y+h-1,panel);
        if(term_out_x>x) gfx_fill_idx(x,term_out_y,term_out_x-1,term_out_y+term_out_h-1,panel);
        if(term_out_x+term_out_w<=x+w-1) gfx_fill_idx(term_out_x+term_out_w,term_out_y,x+w-1,term_out_y+term_out_h-1,panel);
        fill_round(x,y,x+140,y+header-1,6,title);cjk_ui_text(x+12,y+6,"FSOS Terminal",fg,title);
        int dy=delta*rh;
        if(gfx_is_lfb()){uint8_t R,G,B;gfx_idx_rgb(field,&R,&G,&B);gfx_scroll_rgb(term_out_x,term_out_y,term_out_w,term_out_h,dy,R,G,B);}
        else gfx_scroll_idx(term_out_x,term_out_y,term_out_w,term_out_h,dy,field);
        int adelta=delta<0?-delta:delta;
        int i0=delta>0?start:start+rows-adelta;
        int i1=delta>0?start+adelta-1:start+rows-1;
        for(int i=i0,yy=term_out_y+(i0-start)*rh;i<=i1&&i<g_nlines&&yy+fh<=term_out_y+term_out_h;i++,yy+=rh){
            uint8_t color=g_col[i];if(color==COL_LGRAY||color==COL_WHITE)color=fg;
            cjk_ui_text_ellipsis(term_out_x+4,yy,g_lines[i],term_out_w-16,color,field);
        }
    } else {
        gfx_fill_idx(x,y,x+w-1,y+h-1,panel);
        fill_round(x,y,x+140,y+header-1,6,title);cjk_ui_text(x+12,y+6,"FSOS Terminal",fg,title);
        gfx_fill_idx(term_out_x,term_out_y,term_out_x+term_out_w-1,term_out_y+term_out_h-1,field);
        for(int i=start,yy=term_out_y;i<g_nlines&&yy+fh<=term_out_y+term_out_h;i++,yy+=rh){
            if(gfx_clip_active()&&!gfx_clip_intersects(term_out_x+4,yy,term_out_x+term_out_w-5,yy+fh-1))continue;
            uint8_t color=g_col[i];if(color==COL_LGRAY||color==COL_WHITE)color=fg;
            cjk_ui_text_ellipsis(term_out_x+4,yy,g_lines[i],term_out_w-16,color,field);
        }
    }
    g_draw_scroll_base=start; g_draw_geom_hash=geom;
    int maxs=terminal_scroll_max(rows);
    if(maxs>0){control_t bar;control_init(&bar,CTRL_SCROLLBAR,0,x+w-10,term_out_y,8,term_out_h,0);bar.min_val=0;bar.max_val=maxs;bar.value=maxs-g_scroll_lines;control_draw(&bar);}
    fill_round(x+4,input_y,x+w-5,input_y+rh+4,4,field);rect_round(x+4,input_y,x+w-5,input_y+rh+4,4,accent);
    const char*prompt=w<320?"# ":PROMPT;int pw=cjk_ui_text_w(prompt);
    cjk_ui_text(x+10,input_y+4,prompt,theme_get_color_idx(COLOR_SUCCESS),field);
    const char*show=g_input;int room=w-28-pw;
    while(*show&&cjk_ui_text_w(show)+cw>room){show++;while(*show&&((unsigned char)*show&192)==128)show++;}
    cjk_ui_text_ellipsis(x+10+pw,input_y+4,show,room,fg,field);
    if(g_term_cursor_phase){int cx=x+10+pw+cjk_ui_text_w(show);gfx_fill_idx(cx,input_y+4,cx+1,input_y+fh+3,fg);}
    {int cx=x+10+pw+cjk_ui_text_w(show);g_term_cursor_rx=cx;g_term_cursor_ry=input_y+4;g_term_cursor_rw=2;g_term_cursor_rh=fh;}
    cjk_ui_text_ellipsis(x+8,y+h-status+4,g_scroll_lines?"历史输出 · 滚轮翻页":"Enter 执行 · Ctrl+C 取消 · Ctrl+D EOF",w-16,soft,panel);
}

static void terminal_append_input(const char* p) {
    while(*p){
        unsigned char ch=(unsigned char)*p;int n=ch<0x80?1:ch<0xe0?2:ch<0xf0?3:4;
        if(g_inlen+n>TERM_INPUT_MAX)break;
        int valid=1;for(int j=1;j<n;j++)if(!p[j]||((unsigned char)p[j]&192)!=128){valid=0;break;}
        if(!valid)break;
        for(int j=0;j<n;j++)g_input[g_inlen++]=(p[j]=='\n'||p[j]=='\r')?' ':p[j];
        p+=n;
    }
    g_input[g_inlen]=0;
}

int terminal_key(int k) {
    if (!g_term_open) return 0;
    if (k==3) {
        linux_console_cancel(0); buf_line("^C",COL_LGRAY);
        g_inlen=0; g_input[0]=0; g_scroll_lines=0; g_hist_pos=g_hist_cnt;
        return 1;
    }
    if (k==4) {
        if (!g_inlen) { linux_console_eof(0); return 1; }
        k=KEY_ENTER;
    }
    if(k==24){gui_clipboard_set(g_input,g_inlen);g_inlen=0;g_input[0]=0;return 1;}
    if(k==22){terminal_append_input(gui_clipboard_get());return 1;}

    if (k == KEY_F2) {
        pinyin_toggle();
        return 1;
    }

    if (pinyin_active() && ((k >= 'a' && k <= 'z') || k == ' ' ||
        (k >= '1' && k <= '9') || k == KEY_BS || k == KEY_ESC)) {
        int r = pinyin_feed(k);
        if (r == -1) {
            const char* out = pinyin_get_output();
            terminal_append_input(out);
        }
        return 1;
    }

    if (k >= 32 && k <= 126) {
        if (g_inlen < TERM_INPUT_MAX) {
            g_input[g_inlen++] = (char)k;
            g_input[g_inlen] = '\0';
        }
        return 1;
    }

    if (k == KEY_BS) {
        if (g_inlen > 0) {
            g_inlen--;
            while(g_inlen>0&&((unsigned char)g_input[g_inlen]&192)==128)g_inlen--;
            g_input[g_inlen] = '\0';
        }
        return 1;
    }

    if (k == KEY_ENTER) {
        char full[TERM_INPUT_MAX + 24];
        str_cpy(full, PROMPT);
        str_cpy(full + str_len(PROMPT), g_input);
        buf_line(full, COL_LGREEN);

        if (g_inlen == 0 && !linux_console_status(0)) return 1;
        if (!linux_console_status(0) &&
            (str_cmp(g_input, "exit") == 0 || str_cmp(g_input, "quit") == 0))
            return 2;

        hist_add(g_input);
        g_scroll_lines = 0;
        run_command(g_input);
        g_scroll_lines = 0;
        g_inlen = 0;
        g_input[0] = '\0';
        g_hist_pos = g_hist_cnt;
        return 1;
    }

    if (k == KEY_UP) {
        if (g_hist_cnt > 0) {
            if (g_hist_pos == g_hist_cnt)
                str_cpy(g_hist_scratch, g_input);
            if (g_hist_pos > 0) {
                g_hist_pos--;
                str_cpy(g_input, g_cmdhist[g_hist_pos]);
                g_inlen = str_len(g_input);
            }
        }
        return 1;
    }

    if (k == KEY_DOWN) {
        if (g_hist_pos < g_hist_cnt) {
            g_hist_pos++;
            if (g_hist_pos < g_hist_cnt) {
                str_cpy(g_input, g_cmdhist[g_hist_pos]);
                g_inlen = str_len(g_input);
            } else {
                str_cpy(g_input, g_hist_scratch);
                g_inlen = str_len(g_input);
            }
        }
        return 1;
    }

    if (k == KEY_PGUP) {
        // PageUp 浏览历史输出，不修改命令输入内容。
        terminal_scroll_page(-1, g_term_rows_last);
        return 1;
    }

    if (k == KEY_PGDN) {
        terminal_scroll_page(1, g_term_rows_last);
        return 1;
    }

    if (k == KEY_WHEEL_UP || k == KEY_WHEEL_DOWN) {
        terminal_scroll_lines(k == KEY_WHEEL_UP ? 3 : -3, g_term_rows_last);
        return 1;
    }

    if (k == KEY_ESC) return 2;

    return 0;
}

int terminal_on_mouse(int x, int y, int ldown) {
    if (!g_term_open) return 0;
    if (!ldown) return 0;

    if(x>=term_out_x&&x<term_out_x+term_out_w&&y>=term_out_y&&y<term_out_y+term_out_h){
        // 点击输出区: 上半滚动 3 行 / 下半滚回 3 行 (原为整页跳转, 手感突兀)
        terminal_scroll_lines(y<term_out_y+term_out_h/2?3:-3,g_term_rows_last);return 1;
    }
    return 0;
}

int terminal_on_tick(void) {
    if (!g_term_open) return 0;
    if (terminal_poll_linux()) {
        term_dirty_add(term_out_x,term_out_y,term_out_w,term_out_h);
        return 1;
    }
    static uint32_t last=0;uint32_t now=get_ticks()/500;
    if(now==last)return 0;last=now;g_term_cursor_phase=!g_term_cursor_phase;
    term_dirty_add(g_term_cursor_rx, g_term_cursor_ry, g_term_cursor_rw, g_term_cursor_rh);
    return 1;
}

int terminal_wheel(int delta) {
    if (!g_term_open) return 0;
    if (delta == 0) return 0;
    int before = g_scroll_lines;
    terminal_scroll_lines(delta * 3, g_term_rows_last);
    int change = g_scroll_lines - before;
    if (change == 0) return 0;
    int fh = theme_get_font_h(FONT_TOKEN_BODY);
    int rh = fh + 4;
    int rows = g_term_rows_last;
    int abs_c = change < 0 ? -change : change;
    if (abs_c > 0 && abs_c < rows) {
        if (change > 0)
            term_dirty_add(term_out_x, term_out_y, term_out_w, abs_c * rh);
        else
            term_dirty_add(term_out_x, term_out_y + term_out_h - abs_c * rh, term_out_w, abs_c * rh);
    } else {
        term_dirty_add(term_out_x, term_out_y, term_out_w, term_out_h);
    }
    term_dirty_add(term_out_x + term_out_w + 2, term_out_y, 8, term_out_h);
    return 1;
}

int terminal_take_dirty(int* x, int* y, int* w, int* h) {
    if (!g_term_dirty_valid) return 0;
    if (!x || !y || !w || !h) return 0;
    *x = g_term_dirty_x; *y = g_term_dirty_y;
    *w = g_term_dirty_w; *h = g_term_dirty_h;
    g_term_dirty_valid = 0;
    return 1;
}

void terminal_close(void) {
    linux_console_close(0);
    g_term_open = 0;
    g_inlen = 0;
    g_input[0] = '\0';
}

// ============================================================
// 系统终端统一入口
// ------------------------------------------------------------
// Both terminal surfaces use real BusyBox programs via the Linux console backend.
// Interactive PTY and SSH compatibility remain in development.
void terminal_run(void) {
    terminal_run_c();
    linux_console_close(0);
}
