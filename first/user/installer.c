// installer.c - 图形化安装向导 (mode13h, 双缓冲 gfx_*)
//
// 目标: 提供"像 Windows 一样"的多步骤图形安装体验。
// 流程:
//   欢迎 -> 用户账户 -> 主机名 -> 磁盘确认 -> 写入进度 -> 完成重启
//
// 交互: 同时支持鼠标点击与键盘。
//   - 鼠标: 移动光标, 左键点击按钮/文本框聚焦, 再次点击已聚焦文本框开始输入。
//   - 键盘: Tab / 方向键 切换焦点, Enter 进入下一步/确认, Esc 取消(重启不写盘)。
//   文本框聚焦后直接键入字符(密码框显示 '*')。
//
// 写入前会把定制数据作为 RAM 补丁叠加到写盘缓冲上 (只读镜像 install_image 始终不改写):
// 用户库(超级块 + 管理员 + 可选 guest) 与 sysconf 的主机名, 使安装出的系统直接带有
// 自定义账户与主机名; 由于源镜像不变, 按 Back 回来重装也天然幂等。

#include "installer.h"
#include "gfx.h"
#include "vga.h"        // COL_* 调色板索引, FONT_W
#include "kb.h"
#include "mouse.h"
#include "ata.h"
#include "io.h"
#include "serial.h"      // 安装载荷缺失时的串口诊断
#include "layout.h"
#include <stdint.h>

// 内嵌"待安装镜像"(由 boot/install_payload.asm 的 .rodata 提供)。
//
// ⚠️ 必须声明为 weak, 理由是一个真实的构建阻塞缺陷:
//   当前构建链 (kernel_build.py / CMakeLists.txt) **既不汇编** boot/install_payload.asm,
//   工作区也**不存在**它 %include 的 install_inc.inc (已全仓检索确认), 链接脚本也没有
//   PROVIDE 这两个符号。因此普通 extern 声明会让整个内核以
//   "undefined reference to `install_image'" 链接失败 —— 与安装器是否被调用无关。
//   声明为 weak 后, 缺失时取值为 NULL/0, 由下面的 installer_run() 显式检测并如实报错。
//
// 真要恢复图形安装器, 需要让构建链生成 install_inc.inc 并汇编该 .asm; 但要注意
// image.img 现在是 4GB 稀疏镜像, **不能再整体 incbin 进内核**(旧实现嵌的是 1.44MB 软盘镜像),
// 这正是该路径被遗留下来的历史原因。
extern const uint8_t  install_image[] __attribute__((weak));
extern const uint32_t install_image_size __attribute__((weak));   // 镜像字节数

#define SECTOR      512
#define MARKER_LBA  (DISK_SECTORS - 1)               // 磁盘最后一扇区 (旧注释的 4095 已过时)
#define HOST_OFF    (LBA_SYSCONF * SECTOR + 8)        // sysconf.hostname
#define SB_OFF      (LBA_USER_SB  * SECTOR)           // 用户库超级块
#define REC_OFF     (LBA_USER_REC * SECTOR)           // 用户记录区
#define ROOT_ROLE   2                                 // ROLE_ROOT
#define ADMIN_ROLE 1
#define GUEST_ROLE 0

// ---- 屏幕常量 (hires: 动态适配分辨率) ----
#define SW VGA_W
#define SH SCREEN_H
#define BG  COL_BLUE
// hires: 比例缩放宏 (320x200 基准)
#define SX(x) ((x) * SW / 320)
#define SY(y) ((y) * SH / 200)

// ---- 控件类型 ----
typedef enum { CT_BUTTON, CT_TEXT, CT_CHECK } ctl_type;
typedef struct {
    ctl_type type;
    int   x, y, w;
    const char* label;     // 按钮文字 / 文本框前的提示
    char* buf;             // 文本框编辑缓冲 (CT_TEXT)
    int   max;             // 文本框最大长度
    int   hide;            // 密码隐藏
    int   checked;         // CT_CHECK 状态
    int   enabled;         // 0 = 灰显不可点
} ctl_t;

// ---- 全局向导状态 ----
static int      g_focus = 0;
static ctl_t*   g_ctls[16];
static int      g_nctl = 0;
static uint8_t  g_cur_btn = COL_LGREEN;   // 当前按钮配色基

// ---- 小工具 ----
// 限长追加: 把 src 追加到 dst 的 *n 处 (最多 max 字节, max<=0 表示整串),
// 始终保持 '\0' 结尾且绝不越过 dst[cap-1]。原 sprintf_cat() 没有长度上限, 依赖调用方
// 自己保证目标已终止 —— 摘要页正是因此读到过未初始化的栈数据, 这里换成有界版本。
static void copy_into(char* dst, int cap, int* n, const char* src, int max) {
    if (cap <= 0) return;
    int i = 0;
    while (src && src[i] && (max <= 0 || i < max) && *n < cap - 1) dst[(*n)++] = src[i++];
    dst[*n] = 0;
}

static void reboot(void) {
    for (volatile int i = 0; i < 2000000; i++) { }
    outb(0x64, 0xFE);                 // 8042 键盘控制器复位
    for (;;) __asm__ volatile("cli; hlt");
}

// 控件索引辅助 (需用全局数组下标)。声明在前, 定义见文件下方。
static int ctl_index(ctl_t* b);

static void fill(int x0, int y0, int x1, int y1, uint8_t c) {
    gfx_fill_idx(x0, y0, x1, y1, c);
}
static void rect(int x0, int y0, int x1, int y1, uint8_t c) {
    gfx_rect_idx(x0, y0, x1, y1, c);
}
static void text(int x, int y, const char* s, uint8_t fg, uint8_t bg) {
    gfx_text_idx(x, y, s, fg, bg);
}
static int text_w(const char* s) {
    int w = 0;
    int sc = gfx_font_scale();
    while (*s) { w += FONT_W * sc; s++; }
    return w;
}

static void title(void) {
    fill(0, 0, SW - 1, 13, COL_TITLEBG);
    rect(0, 0, SW - 1, 13, COL_LBLUE);
    text(6, 4, "FSOS (Freedom Security OS)", COL_WHITE, COL_TITLEBG);
    text(SW - 44, 4, "v1", COL_LGRAY, COL_TITLEBG);
}

// 绘制一个按钮 (focus 时高亮)
static void draw_button(ctl_t* b) {
    uint8_t bg = (b->enabled == 0) ? COL_DGRAY : (g_focus == ctl_index(b) ? COL_PANEL_HI : COL_PANEL);
    uint8_t fg = (b->enabled == 0) ? COL_DGRAY : (g_focus == ctl_index(b) ? COL_WHITE : COL_LGRAY);
    fill(b->x, b->y, b->x + b->w, b->y + 16, bg);
    rect(b->x, b->y, b->x + b->w, b->y + 16,
         (b->enabled == 0) ? COL_DGRAY : (g_focus == ctl_index(b) ? COL_LBLUE : COL_LGRAY));
    int tw = text_w(b->label);
    text(b->x + (b->w - tw) / 2, b->y + 4, b->label, fg, bg);
}

// 绘制文本框 (含标签 + 编辑区)
static void draw_text(ctl_t* b) {
    int lx = b->x, ly = b->y;
    if (b->label && *b->label) {
        text(lx, ly, b->label, COL_LGRAY, BG);
        lx += text_w(b->label) + 4;
    }
    int ex = lx, ey = ly;
    int ew = b->w;
    fill(ex, ey, ex + ew, ey + 12, COL_FIELD);
    rect(ex, ey, ex + ew, ey + 12,
         (g_focus == ctl_index(b)) ? COL_WHITE : COL_DGRAY);
    int len = 0; while (b->buf[len]) len++;
    int cx = ex + 3;
    for (int i = 0; i < len; i++) {
        char c = b->hide ? '*' : b->buf[i];
        char tmp[2] = { c, 0 };
        text(cx, ey + 2, tmp, COL_BLACK, COL_FIELD);
        cx += FONT_W * gfx_font_scale();
    }
    if (g_focus == ctl_index(b)) {
        int ccur = ex + 3 + len * FONT_W * gfx_font_scale();
        text(ccur, ey + 2, "_", COL_BLACK, COL_FIELD);
    }
}

static void draw_check(ctl_t* b) {
    int bx = b->x, by = b->y;
    fill(bx, by, bx + 11, by + 11, COL_FIELD);
    rect(bx, by, bx + 11, by + 11, (g_focus == ctl_index(b)) ? COL_WHITE : COL_DGRAY);
    if (b->checked) {
        text(bx + 2, by + 1, "X", COL_BLACK, COL_FIELD);
    }
    text(bx + 16, by + 1, b->label, COL_LGRAY, BG);
}

// 绘制鼠标光标 (简单箭头)
static void draw_cursor(int mx, int my) {
    uint8_t c = COL_WHITE;
    for (int i = 0; i < 9; i++) gfx_pixel_idx(mx + i, my + 0, c);
    for (int i = 0; i < 8; i++) gfx_pixel_idx(mx + i, my + 1 + i, c);
    gfx_pixel_idx(mx + 1, my + 1, COL_BLACK);
    gfx_pixel_idx(mx + 0, my + 1, COL_BLACK);
}

// 控件索引辅助 (需用全局数组下标)
static int ctl_index(ctl_t* b) {
    for (int i = 0; i < g_nctl; i++) if (g_ctls[i] == b) return i;
    return -1;
}

// 命中测试: 返回命中的控件下标, 无则 -1
static int hit_test(int mx, int my) {
    for (int i = 0; i < g_nctl; i++) {
        ctl_t* b = g_ctls[i];
        if (b->enabled == 0) continue;
        int x1 = b->x + b->w, y1 = b->y + 16;
        if (mx >= b->x && mx <= x1 && my >= b->y && my <= y1) return i;
    }
    return -1;
}

// 重新绘制整个控件集 (调用方先清屏)
static void draw_ctls(void) {
    for (int i = 0; i < g_nctl; i++) {
        ctl_t* b = g_ctls[i];
        if (b->type == CT_BUTTON) draw_button(b);
        else if (b->type == CT_TEXT) draw_text(b);
        else if (b->type == CT_CHECK) draw_check(b);
    }
}

// 通用事件循环: 返回被选中的按钮索引, 或 -2 (Esc 取消)
// 鼠标左键点击按钮即触发; 键盘 Enter 触发当前焦点按钮; Tab/方向键切焦点。
static int run_page(void) {
    mouse_state_t m;
    int last_btn = 0;
    for (;;) {
        int k = kb_poll();
        if (k == KEY_TAB || k == KEY_DOWN) {
            // 找下一个 enabled 控件
            int i = g_focus;
            for (int n = 0; n < g_nctl; n++) {
                i = (i + 1) % g_nctl;
                if (g_ctls[i]->enabled) { g_focus = i; break; }
            }
        } else if (k == KEY_UP) {
            int i = g_focus;
            for (int n = 0; n < g_nctl; n++) {
                i = (i - 1 + g_nctl) % g_nctl;
                if (g_ctls[i]->enabled) { g_focus = i; break; }
            }
        } else if (k == KEY_ENTER) {
            return g_focus;
        } else if (k == 27) {            // ESC
            return -2;
        } else if (k == ' ' && g_ctls[g_focus]->type == CT_CHECK) {
            g_ctls[g_focus]->checked ^= 1;
        }

        mouse_get(&m);
        int h = hit_test(m.x, m.y);
        if (m.left && !last_btn) {       // 左键按下沿
            if (h >= 0) {
                g_focus = h;
                if (g_ctls[h]->type == CT_CHECK) {
                    g_ctls[h]->checked ^= 1;
                } else {
                    return h;            // 按钮点击直接确认
                }
            }
        }
        last_btn = m.left;

        gfx_flip();
        __asm__ volatile("pause");
    }
}

// 在已聚焦文本框里接收输入 (直到 Enter/Esc)。返回 0 正常, -2 取消整页。
static int edit_focused(void) {
    ctl_t* b = g_ctls[g_focus];
    if (b->type != CT_TEXT) return 0;
    for (;;) {
        int len = 0; while (b->buf[len]) len++;
        // 重画本框
        draw_text(b);
        gfx_flip();
        int k = kb_poll();
        if (k == KEY_ENTER || k == 27) return 0;
        if (k == KEY_TAB || k == KEY_DOWN || k == KEY_UP) return 0;
        if (k == '\b') { if (len > 0) b->buf[--len] = 0; }
        else if (k >= 32 && k < 127 && len < b->max - 1) b->buf[len++] = (char)k;
    }
}

// ---- 用户记录写入 ----
static void set_rec(uint8_t* base, int idx, uint8_t role,
                    const char* name, const char* pass) {
    uint8_t* r = base + idx * 32;
    r[0] = 0x55;            // magic
    r[1] = role;
    for (int i = 0; i < 15; i++) { r[2 + i] = 0; r[17 + i] = 0; }
    for (int i = 0; name[i] && i < 14; i++) r[2 + i] = (uint8_t)name[i];
    for (int i = 0; pass[i] && i < 14; i++) r[17 + i] = (uint8_t)pass[i];
}
static void cpy(uint8_t* dst, const char* src, int n) {
    for (int i = 0; i < n && src[i]; i++) dst[i] = (uint8_t)src[i];
}

// ---- 安装镜像补丁 (见 write 阶段的说明) ----
// install_image 定义在 boot/install_payload.asm 的 .rodata, 是只读的镜像数据:
//   * 原实现直接 (uint8_t*)install_image 后写入, 属于对 const 数据的就地篡改;
//   * 一旦用户按 Back 回到前面的页面再点 Install, 就是在已经打过补丁的镜像上再打一次;
//   * 取消勾选 guest 也擦不掉上一次写进去的 guest 记录 —— 而 kernel/core/user.c:72-75
//     是按记录里的 magic==0x55 重新统计用户数的 (并不信任超级块的 count), 残留记录
//     会被当成一个真实可登录的 guest 账户。
// 现在改为: 定制数据先算进下面几块 RAM 补丁, 分块写盘时再叠加到临时拷贝上,
// 源镜像从头到尾只读, 因此重复安装天然幂等, 也不会写到 .rodata。
#define IMG_CHUNK     64                        // 每次写盘的扇区数 (与原实现一致)
#define PATCH_REC_LEN (32 * 2)                  // 用户记录区前两条: 管理员 + guest
typedef struct { uint32_t off; int len; uint8_t* src; } img_patch_t;

static uint8_t   g_p_host[16];                  // sysconf 主机名 (HOST_OFF)
static uint8_t   g_p_sb[8];                     // 用户库超级块 "USR1" + 用户数 (SB_OFF)
static uint8_t   g_p_rec[PATCH_REC_LEN];        // 用户记录 (REC_OFF)
static img_patch_t g_patch[3];
static int       g_npatch;
static uint8_t   g_stage[IMG_CHUNK * SECTOR];   // 单块暂存 (32KB .bss)

// 按当前向导输入重建 RAM 补丁表 (可重复调用; 每次都从零重建, 不含上次的残留)
static void prepare_patches(const char* host, const char* admin, const char* adminpw, int want_guest) {
    int n = 0;
    // 1) 主机名: 与原实现同语义 (最多 15 字节, 遇 NUL 停止, 不补零)
    if (host && host[0]) {
        cpy(g_p_host, host, 15);
        int l = 0; while (l < 15 && g_p_host[l]) l++;
        g_patch[n].off = HOST_OFF; g_patch[n].len = l; g_patch[n].src = g_p_host; n++;
    }
    // 2) 超级块: magic + 用户数 (1 = 仅管理员; 2 = 管理员 + guest)
    g_p_sb[0] = 'U'; g_p_sb[1] = 'S'; g_p_sb[2] = 'R'; g_p_sb[3] = '1';
    g_p_sb[4] = (uint8_t)(want_guest ? 2 : 1);
    g_patch[n].off = SB_OFF; g_patch[n].len = 5; g_patch[n].src = g_p_sb; n++;
    // 3) 用户记录: [0] = 管理员, [1] = guest 或整条清零 (未勾选时抹掉镜像里的残留记录)
    for (int i = 0; i < PATCH_REC_LEN; i++) g_p_rec[i] = 0;
    set_rec(g_p_rec, 0, ROOT_ROLE, admin, adminpw);
    if (want_guest) set_rec(g_p_rec, 1, GUEST_ROLE, "guest", "guest");
    g_patch[n].off = REC_OFF; g_patch[n].len = PATCH_REC_LEN; g_patch[n].src = g_p_rec; n++;
    g_npatch = n;
}

// 把与暂存块 [lba0, lba0+nsect) 相交的补丁字节叠加到 dst 上 (越界的补丁自然不生效)
static void apply_patches(uint8_t* dst, int lba0, int nsect) {
    // 用 64 位算偏移: 即使镜像很大也不会在 "lba * 512" 上回绕
    uint64_t c0 = (uint64_t)lba0 * SECTOR;
    uint64_t c1 = c0 + (uint64_t)nsect * SECTOR;
    for (int i = 0; i < g_npatch; i++) {
        uint64_t p0 = (uint64_t)g_patch[i].off, p1 = p0 + (uint64_t)g_patch[i].len;
        if (p1 <= c0 || p0 >= c1) continue;                 // 与本块不相交
        uint64_t s = (p0 > c0) ? p0 : c0;
        uint64_t e = (p1 < c1) ? p1 : c1;
        for (uint64_t k = s; k < e; k++) dst[k - c0] = g_patch[i].src[k - p0];
    }
}

// ---- 各页 ----

// 页 0: 欢迎
static int page_welcome(void) {
    fill(0, 0, SW - 1, SH - 1, BG);
    title();
    text(40, 50, "Welcome to FSOS Setup", COL_WHITE, BG);
    text(40, 70, "This wizard will install the operating system", COL_LGRAY, BG);
    text(40, 82, "onto your hard disk.", COL_LGRAY, BG);
    text(40, 104, "WARNING: all data on the target disk will be erased.", COL_YELLOW, BG);
    text(40, 130, "Click 'Next' or press ENTER to continue.", COL_LGREEN, BG);
    text(40, 144, "ESC to cancel (reboot without changes).", COL_DGRAY, BG);

    g_nctl = 0;
    static ctl_t btn_next = { CT_BUTTON, 230, 165, 70, "Next", 0, 0, 0, 0, 1 };
    g_ctls[g_nctl++] = &btn_next;
    g_focus = 0;

    draw_ctls();
    mouse_state_t m; mouse_get(&m); draw_cursor(m.x, m.y); gfx_flip();
    return run_page();
}

// 页 1: 用户账户 (管理员 + 可选 guest)
static int page_account(char* admin, char* adminpw, ctl_t* guest_chk) {
    fill(0, 0, SW - 1, SH - 1, BG);
    title();
    text(SX(40), SY(26), "Create your administrator account", COL_WHITE, BG);

    g_nctl = 0;
    static ctl_t t_admin = { CT_TEXT, 40, 50, 150, "Admin :", 0, 0, 0, 0, 1 };
    t_admin.x = SX(40); t_admin.y = SY(50); t_admin.w = SX(150);
    t_admin.buf = admin; t_admin.max = 16;
    static ctl_t t_adminpw = { CT_TEXT, 40, 78, 150, "Password :", 0, 0, 1, 0, 1 };
    t_adminpw.x = SX(40); t_adminpw.y = SY(78); t_adminpw.w = SX(150);
    t_adminpw.buf = adminpw; t_adminpw.max = 16;
    // guest 复选框的 checked 属于"用户输入", 由调用方 (installer_run 的 guest_chk) 持有。
    // 这里只更新几何, 不能整块 *guest_chk = chk_guest 覆盖: 那样每次重新进入本页
    // (例如从主机名页按 Back 回来) 都会把 checked 重置成模板值 0, 用户刚勾选的
    // "创建 guest" 会被静默丢弃, 摘要页与最终写盘结果也跟着变。
    guest_chk->x = SX(40); guest_chk->y = SY(108);
    static ctl_t btn_next = { CT_BUTTON, 230, 165, 70, "Next", 0, 0, 0, 0, 1 };
    btn_next.x = SX(230); btn_next.y = SY(165); btn_next.w = SX(70);
    static ctl_t btn_back = { CT_BUTTON, 150, 165, 70, "Back", 0, 0, 0, 0, 1 };
    btn_back.x = SX(150); btn_back.y = SY(165); btn_back.w = SX(70);
    g_ctls[g_nctl++] = &t_admin;
    g_ctls[g_nctl++] = &t_adminpw;
    g_ctls[g_nctl++] = guest_chk;
    g_ctls[g_nctl++] = &btn_back;
    g_ctls[g_nctl++] = &btn_next;
    g_focus = 0;

    for (;;) {
        draw_ctls();
        mouse_state_t m; mouse_get(&m); draw_cursor(m.x, m.y); gfx_flip();
        int r = run_page();
        if (r == -2) return -2;
        if (r == ctl_index(&t_admin) || r == ctl_index(&t_adminpw)) {
            g_focus = r; edit_focused(); continue;
        }
        if (r == ctl_index(&btn_back)) return 0;   // 回欢迎
        if (r == ctl_index(&btn_next)) {
            if (admin[0] == 0) { text(40, 130, "Admin name required.", COL_RED, BG); continue; }
            if (adminpw[0] == 0) { text(40, 130, "Admin password required.", COL_RED, BG); continue; }
            return 2;   // 去主机名页
        }
    }
}

// 页 2: 主机名
static int page_hostname(char* host) {
    fill(0, 0, SW - 1, SH - 1, BG);
    title();
    text(40, 30, "Computer name", COL_WHITE, BG);
    text(40, 50, "This name identifies the computer on a network.", COL_LGRAY, BG);

    g_nctl = 0;
    static ctl_t t_host = { CT_TEXT, 40, 74, 160, "Hostname :", 0, 0, 0, 0, 1 };
    t_host.buf = host; t_host.max = 16;
    static ctl_t btn_next = { CT_BUTTON, 230, 165, 70, "Next", 0, 0, 0, 0, 1 };
    static ctl_t btn_back = { CT_BUTTON, 150, 165, 70, "Back", 0, 0, 0, 0, 1 };
    g_ctls[g_nctl++] = &t_host;
    g_ctls[g_nctl++] = &btn_back;
    g_ctls[g_nctl++] = &btn_next;
    g_focus = 0;

    for (;;) {
        draw_ctls();
        mouse_state_t m; mouse_get(&m); draw_cursor(m.x, m.y); gfx_flip();
        int r = run_page();
        if (r == -2) return -2;
        if (r == ctl_index(&t_host)) { g_focus = r; edit_focused(); continue; }
        if (r == ctl_index(&btn_back)) return 1;
        if (r == ctl_index(&btn_next)) {
            if (host[0] == 0) { text(40, 100, "Hostname required.", COL_RED, BG); continue; }
            return 3;
        }
    }
}

// 页 3: 磁盘确认 (显示目标盘)
static int page_diskinfo(int disk_ok, char* summary) {
    fill(0, 0, SW - 1, SH - 1, BG);
    title();
    text(40, 28, "Ready to install", COL_WHITE, BG);
    text(40, 48, "Review the installation summary:", COL_LGRAY, BG);

    // 摘要
    int y = 70;
    const char* lines[6];
    int n = 0;
    lines[n++] = summary;
    for (int i = 0; i < n; i++) text(40, y + i * 12, lines[i], COL_WHITE, BG);

    if (!disk_ok) {
        text(40, 150, "ERROR: no hard disk found.", COL_RED, BG);
    }

    g_nctl = 0;
    static ctl_t btn_install = { CT_BUTTON, 230, 165, 70, "Install", 0, 0, 0, 0, 1 };
    static ctl_t btn_back = { CT_BUTTON, 150, 165, 70, "Back", 0, 0, 0, 0, 1 };
    btn_install.enabled = disk_ok ? 1 : 0;
    g_ctls[g_nctl++] = &btn_back;
    g_ctls[g_nctl++] = &btn_install;
    g_focus = disk_ok ? ctl_index(&btn_install) : ctl_index(&btn_back);

    for (;;) {
        draw_ctls();
        mouse_state_t m; mouse_get(&m); draw_cursor(m.x, m.y); gfx_flip();
        int r = run_page();
        if (r == -2) return -2;
        if (r == ctl_index(&btn_back)) return 2;
        if (r == ctl_index(&btn_install) && disk_ok) return 4;
    }
}

// 页 4: 二次确认擦除 (防误操作: 必须再次点击 Install 才真正写盘)
static int page_confirm(void) {
    fill(0, 0, SW - 1, SH - 1, BG);
    title();
    text(40, 40, "Confirm disk erase", COL_WHITE, BG);
    text(40, 64, "WARNING: this will PERMANENTLY erase ALL", COL_YELLOW, BG);
    text(40, 76, "data on the target hard disk.", COL_YELLOW, BG);
    text(40, 100, "This operation cannot be undone.", COL_YELLOW, BG);
    text(40, 128, "Click 'Install' to proceed, or 'Back'/ESC to cancel.", COL_LGRAY, BG);

    g_nctl = 0;
    static ctl_t btn_install = { CT_BUTTON, 230, 165, 70, "Install", 0, 0, 0, 0, 1 };
    static ctl_t btn_back = { CT_BUTTON, 150, 165, 70, "Back", 0, 0, 0, 0, 1 };
    g_ctls[g_nctl++] = &btn_back;
    g_ctls[g_nctl++] = &btn_install;
    g_focus = ctl_index(&btn_back);

    for (;;) {
        draw_ctls();
        mouse_state_t m; mouse_get(&m); draw_cursor(m.x, m.y); gfx_flip();
        int r = run_page();
        if (r == -2) return -2;                    // ESC 取消不写盘
        if (r == ctl_index(&btn_back)) return 3;   // 回磁盘确认页
        if (r == ctl_index(&btn_install)) return 5; // 去写入页
    }
}

static void progress(int pct) {
    int x0 = 44, y0 = 120, x1 = 276, y1 = 134;
    rect(x0 - 1, y0 - 1, x1 + 1, y1 + 1, COL_WHITE);
    int w = (x1 - x0) * pct / 100;
    if (w > 0) fill(x0, y0, x0 + w, y1, COL_LGREEN);
    gfx_flip();
}

void installer_run(void) {

    // ---- 载荷缺失: 如实报错并停机, 不解引用 NULL, 也不静默返回 ----
    // installer_run 的契约是"永不返回"(装完/取消都 reboot)。若这里 return,
    // kernel.c 会继续打印 "system installed, continue boot" 并启动一个**未安装**的系统,
    // 让缺失的载荷看起来像安装成功。因此选择明确停机。
    if (install_image == 0 || install_image_size == 0) {
        serial_debug_puts("[installer] FATAL: embedded install payload missing\r\n");
        serial_debug_puts("[installer] install_image / install_image_size are undefined\r\n");
        serial_debug_puts("[installer] boot/install_payload.asm is not assembled by any build\r\n");
        serial_debug_puts("[installer] step and its install_inc.inc does not exist.\r\n");
        fill(0, 0, SW - 1, SH - 1, BG);
        title();
        text(30, 80,  "Installer payload not embedded.", COL_RED,   BG);
        text(30, 100, "This build cannot install to disk.", COL_WHITE, BG);
        text(30, 120, "See boot/install_payload.asm.", COL_LGRAY, BG);
        gfx_flip();
        for (;;) __asm__ volatile("cli; hlt");
    }

    mouse_init();

    // 状态缓冲
    char admin[16];   for (int i = 0; i < 16; i++) admin[i] = 0;
    char adminpw[16]; for (int i = 0; i < 16; i++) adminpw[i] = 0;
    char host[16];    for (int i = 0; i < 16; i++) host[i] = 0;
    const char* def = "fsos";
    for (int i = 0; def[i] && i < 15; i++) host[i] = def[i];
    // guest 账户默认"不勾选"(FIX 8): 安装出的系统只带用户自己填的管理员账户。
    // 需要 guest 的用户可以在账户页显式勾选 —— 该状态保存在本结构里, 跨页返回不丢
    // (page_account 现在只更新几何, 不再整块覆盖本结构)。
    ctl_t guest_chk = { CT_CHECK, 40, 108, 0, "Create a guest account", 0, 0, 0, 0, 1 };
    guest_chk.checked = 0;
    char summary[64];

    int page = 0;
    for (;;) {
        if (page == 0) {
            int r = page_welcome();
            if (r == -2) reboot();
            page = 1;
        } else if (page == 1) {
            int r = page_account(admin, adminpw, &guest_chk);
            if (r == -2) reboot();
            if (r == 0) page = 0; else page = 2;
        } else if (page == 2) {
            int r = page_hostname(host);
            if (r == -2) reboot();
            if (r == 1) page = 1; else page = 3;
        } else if (page == 3) {
            int disk_ok = (ata_probe() == 0);
            // 构造摘要 (一行)。摘要必须反映账户页的真实勾选状态, 而 guest 默认不创建。
            // 拼接一律走 copy_into() 限长, 不会写越界 —— 原实现用 sprintf_cat 扫描
            // summary[] 未初始化的尾部, 管理员名占满 14 字符时会读越界。
            int n = 0;
            copy_into(summary, sizeof summary, &n, admin, 14);
            copy_into(summary, sizeof summary, &n, " (admin) | host: ", 0);
            copy_into(summary, sizeof summary, &n, host, 14);
            copy_into(summary, sizeof summary, &n,
                      guest_chk.checked ? " | guest: yes" : " | guest: no", 0);
            int r = page_diskinfo(disk_ok, summary);
            if (r == -2) reboot();
            if (r == 2) page = 2; else page = 6;   // 去二次确认页
        } else if (page == 6) {
            int r = page_confirm();
            if (r == -2) reboot();
            if (r == 3) page = 3; else page = 5;   // 确认后去写入页
        } else if (page == 5) {
            // ---- 写入进度页 ----
            fill(0, 0, SW - 1, SH - 1, BG);
            title();
            text(40, 45, "Installing FSOS...", COL_WHITE, BG);
            progress(0);
            gfx_flip();

            if (ata_probe() != 0) {
                text(40, 150, "ERROR: no hard disk found.", COL_RED, BG);
                gfx_flip();
                for (;;) __asm__ volatile("pause");
            }

            // 定制数据只装进 RAM 补丁表, 不再改写只读镜像 (见 prepare_patches 说明)。
            // 未勾选 guest 时, 补丁会把记录区第 2 条整条清零, 避免上一轮安装残留的
            // guest/guest 记录被 user.c 的 magic 扫描当成真实账户。
            prepare_patches(host, admin, adminpw, guest_chk.checked);

            int total = (int)(install_image_size / SECTOR);
            // 容量自检: 镜像扇区数不得超过磁盘容量, 且安装标记扇区必须在盘内。
            // 否则 ata_write_sectors 会越界回绕写坏数据。
            uint64_t disk_total = ata_total_sectors();
            if ((uint64_t)total > disk_total || (uint64_t)MARKER_LBA >= disk_total) {
                text(40, 150, "ERROR: image does not fit on disk.", COL_RED, BG);
                gfx_flip();
                for (;;) __asm__ volatile("pause");
            }
            int chunk = IMG_CHUNK;
            for (int lba = 0; lba < total; lba += chunk) {
                int nn = (total - lba < chunk) ? (total - lba) : chunk;
                // 先把本块从只读镜像拷进 RAM 暂存区, 再叠加补丁后写盘:
                // 镜像本身 (install_image) 全程只读, 重复安装不会累积修改。
                int bytes = nn * SECTOR;
                for (int i = 0; i < bytes; i++) g_stage[i] = install_image[(uintptr_t)lba * SECTOR + i];
                apply_patches(g_stage, lba, nn);
                if (ata_write_sectors((uint32_t)lba, (uint8_t)nn, g_stage) != 0) {
                    text(40, 150, "ERROR: disk write failed.", COL_RED, BG);
                    gfx_flip();
                    for (;;) __asm__ volatile("pause");
                }
                progress((lba + nn) * 100 / total);
            }

            // 安装标记
            uint8_t marker[SECTOR];
            for (int i = 0; i < SECTOR; i++) marker[i] = 0;
            marker[0] = 'P'; marker[1] = 'S'; marker[2] = 'B'; marker[3] = '1';
            ata_write_sectors(MARKER_LBA, 1, marker);
            progress(100);

            // ---- 完成页 ----
            fill(0, 0, SW - 1, SH - 1, BG);
            title();
            text(70, 70, "Installation complete!", COL_LGREEN, BG);
            text(40, 90, "Remove the install media and press ENTER to reboot.", COL_WHITE, BG);
            gfx_flip();
            for (;;) {
                int k = kb_poll();
                if (k == KEY_ENTER || k == 27) reboot();
                __asm__ volatile("pause");
            }
        } else {
            page = 0;
        }
    }
}
