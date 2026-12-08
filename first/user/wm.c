// wm.c - FSOS（自由安全操作系统）桌面环境（统一主题、居中任务栏与可复用控件）
//
// 特性:
//   - 优先使用 UEFI/VBE 原生帧缓冲，桌面布局以实际分辨率为设计基准
//   - 蓝紫夜色壁纸 + 居中任务栏 / 开始菜单（纯色分层模拟玻璃感）
//   - 原创几何图标 (不照搬 Windows 图标) + 中文标签
//   - 桌面图标 (双击打开) + 网格化开始菜单 (单击启动)
//   - 窗口: 标题栏(可拖动)、最小化/最大化/关闭按钮、z 序、焦点
//   - 真实 RTC 时钟读 CMOS, 任务栏显示 HH:MM
//   - 快捷键/帮助覆盖层已中文化
//
#include "wm.h"
#include "gfx.h"
#include "vga.h"
#include "mouse.h"
#include "kb.h"
#include "user.h"
#include "terminal.h"
#include "taskmgr.h"
#include "lang.h"
#include "vscode.h"
#include "filemgr.h"
#include "disktool.h"
#include "sysconf.h"
#include "settings.h"
#include "connectivity.h"
#include "idt.h"
#include "mp_entry.h"
#include "cjk.h"
#include "icon.h"
#include "io.h"
#include "control.h"
#include "theme.h"    // ui_polish: 圆角半径/对比组合集中声明
#include "window.h"    // gui_framework Phase 3: 窗口管理器 (app_t, wm_draw_window 等)
#include "overlay.h"   // window_startup_fix T4: 桌面浮层互斥仲裁 (overlay_close_except)
#include "compositor.h" // gui_framework Phase 3: 合成器
#include "event_queue.h" // gui_framework Phase 3: 事件队列
#include "safe_callback.h" // gui_framework Phase 3: 应用回调异常隔离
#include "shell.h"       // gui_framework Phase 4: 桌面外壳
#include "taskbar.h"     // gui_framework Phase 5: 任务栏
#include "startmenu.h"
#include "toolbox.h"     // 桌面"FSOS 应用": 系统软件工具箱面板
#include "sidebar.h"
#include "browser.h"     // 系统内置 Chrome 风格浏览器
#include "chrome.h"      // 内置 Chrome 启动编排与降级决策
#include "animation.h"   // gui_framework Phase 6: 开始菜单
#include "aurora_wallpaper.h"
#include "win_snap.h"    // gui_full_upgrade Phase 4: Window Snap
#include "linux.h"     // Linuxulator: Ctrl+Alt+L 运行 FS 中的 Linux ELF (HELLO.ELF)
#include "seccenter.h"  // 安全中心: 用户/权限/加密/审计/配置
#include "syslogview.h" // 系统日志查看器
#include "syslog.h"     // 内核日志/审计
#include "config.h"     // 系统配置
#include "watchdog.h"   // 看门狗/故障监测
#include "sysgui.h"     // Phase 2: ring3 图形服务器 (外部窗口槽位)
#include "ui_layout.h"  // display_ux_overhaul P2.1: 内置窗口几何唯一来源
// text2x() 时钟大数字从内核内置字体取字形 (与 vga/gfx/cjk 一致, UEFI 下 0xB0000 不可靠)
#include "boot/uefi/font8x8.h"

// 桌面用动态分辨率 (vga.h 的 VGA_W/SCREEN_H), 适配 mode13h 320x200 或 VBE 高分辨率
#define SCREEN_W   VGA_W
// 布局常量已迁移至 window.h (WM_TASKBAR_H/WM_TASKBAR_Y/WM_TITLE_H), 保留兼容别名
#define TASKBAR_H  WM_TASKBAR_H
#define TASKBAR_Y  WM_TASKBAR_Y
#define TITLE_H    WM_TITLE_H

static void d_about(int x, int y, int w, int h);
static void d_users(int x, int y, int w, int h);
static void d_clock(int x, int y, int w, int h);

// ---- Phase 2: ring3 外部窗口槽位回调 (转发给内核图形服务器 sysgui) ----
// 每个槽位一组独立回调, 使 ring3 客户端窗口获得真实的标题栏/拖动/焦点/关闭按钮。
#define EXT_SLOT(n)                                                        \
    static void ext_draw##n(int x, int y, int w, int h) { sysgui_slot_draw(n, x, y, w, h); } \
    static int  ext_key##n(int k) { return sysgui_slot_key(n, k); }         \
    static int  ext_mouse##n(int x, int y, int d) { return sysgui_slot_mouse(n, x, y, d); }
EXT_SLOT(0) EXT_SLOT(1) EXT_SLOT(2) EXT_SLOT(3)

// g_app 定义在 wm.c (引用 wm.c 内部 static 函数), extern 供 window.c 访问
app_t g_app[NAPP] = {
    { "关于",     8,   8, 204, 112, 0,0,0,  8,  8,204,112, 0, d_about,  0 },
    { "用户",   126,  16, 184, 140, 0,0,0, 126,16,184,140, 0, d_users,  0 },
    { "时钟",   146,  56, 148, 108, 0,0,0, 146,56,148,108, 0, d_clock,  0 },
    { "设置",    44,   8, 196, 152, 0,0,0,  44, 8,196,152, 0, settings_draw, settings_on_key, settings_on_mouse },
    // Slot 4 is reserved for old saved IDs; launch redirects it to slot 5.
    { "已移除",   6,   6, 308, 170, 0,0,0,  6, 6,308,170, 0, 0, 0 },
    { "Visual Studio Code", 20, 40, 560, 320, 0,0,0, 20,40,560,320, 0, vscode_draw, vscode_key },
    // 文件管理器: 浏览/打开/新建/删除/改名 + 磁盘信息
    { "文件管理器", 6,   6, 308, 170, 0,0,0,  6, 6,308,170, 0, filemgr_draw, filemgr_key, filemgr_on_mouse, 0, filemgr_on_rmouse },
    // 磁盘工具: 磁盘几何 / 逻辑分区 / 格式化文件系统
    { "磁盘工具",   6,   6, 308, 170, 0,0,0,  6, 6,308,170, 0, disktool_draw, disktool_key, disktool_on_mouse, 0, 0 },
    // 原生终端：真正的 WM app，不阻塞桌面主循环。
    { "终端",       6,   6, 308, 170, 0,0,0,  6, 6,308,170, 0, terminal_draw, terminal_key, terminal_on_mouse, terminal_on_tick, 0, terminal_wheel, terminal_take_dirty },
    { "任务管理器", 6,6,308,170,0,0,0,6,6,308,170,0,taskmgr_draw,taskmgr_key,taskmgr_on_mouse,taskmgr_tick,0 },
    // 系统内置 Google Chrome: 经 chrome.c 能力位门控, 不满足时降级到 browser.c
    { "Chrome", 6, 6, 380, 240, 0,0,0, 6, 6, 380, 240, 0, chrome_draw, chrome_key, chrome_on_mouse, chrome_tick, 0, chrome_on_wheel },
    // 安全中心: 用户/权限(明文口令) + 数据加密(XTEA) + 审计 + 系统配置
    { "安全中心", 30, 30, 320, 210, 0,0,0, 30,30,320,210, 0, seccenter_draw, seccenter_key, seccenter_on_mouse, seccenter_tick, 0 },
    // 系统日志查看器: 可视化内核 syslog (INFO/WARN/ERR/SEC/DBG), 监控与故障排查
    { "系统日志", 30, 30, 320, 210, 0,0,0, 30,30,320,210, 0, syslogview_draw, syslogview_key, syslogview_on_mouse, syslogview_tick, 0 },
    // ---- Phase 2: ring3 外部窗口槽位 (由 sysgui 在客户端调用 SYS_GUI_CREATE 时打开) ----
    { "ring3 A", 60, 40, 220, 160, 0,0,0, 60,40,220,160, 0, ext_draw0, ext_key0, ext_mouse0, 0, 0 },
    { "ring3 B", 90, 70, 220, 160, 0,0,0, 90,70,220,160, 0, ext_draw1, ext_key1, ext_mouse1, 0, 0 },
    { "ring3 C", 120,100, 220, 160, 0,0,0, 120,100,220,160, 0, ext_draw2, ext_key2, ext_mouse2, 0, 0 },
    { "ring3 D", 150,130, 220, 160, 0,0,0, 150,130,220,160, 0, ext_draw3, ext_key3, ext_mouse3, 0, 0 },
};

// gui_framework Phase 3: g_maxz/g_focus/g_drag/g_dox/g_doy 已迁移至 window.c
// 读访问通过兼容宏, 写访问通过 wm_set_*/wm_next_z 函数
#define g_focus   (wm_get_focus())
#define g_maxz    (wm_get_maxz())
#define g_drag    (wm_get_drag())
#define g_dox     (wm_get_dox())
#define g_doy     (wm_get_doy())

// 控制中心面板覆盖宽度 (sidebar.c 面板宽 300/330/360 + 18 右边距, 取 380 覆盖全部档位)
// 用于脏区失效与裁剪判定: 旧值 300 会把宽屏上的面板左缘漏在重绘区外
#define SIDEBAR_SPAN 380

static int   g_gfx_inited = 0;
static int g_resize_edges=0;
static int g_client_mouse_capture=-1;
static cursor_kind_t g_last_cursor = CURSOR_ARROW;   // 上一帧光标形态, 用于形态变化时强制重绘
static int g_closing[NAPP];
static snap_region_t g_snap_region = SNAP_NONE;  // Phase 4: 拖动中 Snap 检测
// gui_framework Phase 4: 桌面状态 (extern 供 shell.c)
int   g_wallpaper_palette_ready = 0;

int   g_start_open = 0;
int   g_sel_icon = -1;
static uint32_t g_last_click_t = 0;
static int   g_last_click_icon = -1;
int   g_show_help = 0;
static int   g_wm_skip = 0;
static int   g_wm_quit = 0;

// 右键上下文菜单
int   g_ctx_open = 0;
int   g_ctx_x = 0, g_ctx_y = 0;
int   g_force_redraw = 0;
// 上次通知客户端的 ring3 窗口客户区尺寸 (用于检测几何变化, 触发 RESIZE 事件)
static int   s_sysgui_lw[SYSGUI_MAX_WINDOWS];
static int   s_sysgui_lh[SYSGUI_MAX_WINDOWS];
const ctx_entry_t g_ctx[] = {
    { "打开终端", ACT_TERMINAL },
    { "文件管理器", 6 },
    { "Visual Studio Code", 5 },
    { "磁盘工具", 7 },
    { "刷新桌面", -99 },
    { "自动排列图标", -96 },
    { "关于本机", 0 },
    { "关机",     -98 },
    { "重启",     -97 },
};
#define NCTX (sizeof(g_ctx)/sizeof(g_ctx[0]))
const int g_nctx = sizeof(g_ctx)/sizeof(g_ctx[0]);

// 新手提示: 进入桌面后显示 8 秒。
// g_tip_until 由 wm_session_reset() 在每次进入桌面时装载 (get_ticks()+8000),
// 到期由主循环统一关闭; shell.c 的 desktop_draw_tip() 只消费 g_tip_visible。
int   g_tip_visible = 1;
uint32_t g_tip_until = 0;

// Software entries; layout is derived by startmenu.c.
const startmenu_entry_t g_start[] = {
    { "文件管理器", 6,         10 },
    { "Visual Studio Code", 5, ICON_KIND_EDITOR },
    { "终端",    ACT_TERMINAL, 4 },
    { "设置",    3,           14 },
    { "关于",    0,           15 },
    { "用户",    1,           1 },
    { "时钟",    2,           13 },
    { "磁盘工具", 7,           11 },
    { "任务管理器", 9, 3 },
    { "Chrome",  10,          ICON_KIND_SEARCH },
    { "安全中心", 11,          ICON_KIND_LOCK },
    { "系统日志", 12,          3 },
    { "注销",    ACT_LOGOFF,   ICON_KIND_LOCK },
};
#define NSTART (sizeof(g_start)/sizeof(g_start[0]))
const int g_nstart = (int)(sizeof(g_start)/sizeof(g_start[0]));

// 桌面图标 (2 列 x 4 行)
const icon_entry_t g_icons[] = {
    { "此电脑",     6,            2 },
    { "Visual Studio Code", 5, ICON_KIND_EDITOR },
    { "Chrome",    10,          ICON_KIND_SEARCH },
    { "安全中心",  11,          ICON_KIND_LOCK },
    { "系统日志",  12,          3 },
    { "设置",       3,           14 },
    { "文档",       6,           17 },
    // 打开工具箱面板 (系统软件架): 不再弹 win 键样式的开始菜单; 开始菜单仍由 Dock/搜索按钮进入
    { "FSOS 应用", ACT_TOOLBOX,  16 },
};
#define NICON (sizeof(g_icons)/sizeof(g_icons[0]))
const int g_nicon = (int)(sizeof(g_icons)/sizeof(g_icons[0]));

// ============================================================
// 基础绘制助手
// ============================================================
static void fill(int x0,int y0,int x1,int y1,uint8_t c){
    if (gfx_clip_active() && !gfx_clip_intersects(x0,y0,x1,y1)) return;   // 脏区局部重绘: 整段跳过
    gfx_fill_idx(x0,y0,x1,y1,c);
}
static void rect(int x0,int y0,int x1,int y1,uint8_t c){
    if (gfx_clip_active() && !gfx_clip_intersects(x0,y0,x1,y1)) return;
    gfx_rect_idx(x0,y0,x1,y1,c);
}
static void txt(int x,int y,const char* s,uint8_t f,uint8_t b){ cjk_text(x,y,s,f,b); }
static void fill_round(int x0,int y0,int x1,int y1,int r,uint8_t c){
    if (gfx_clip_active() && !gfx_clip_intersects(x0,y0,x1,y1)) return;
    if (gfx_is_lfb()) {
        uint8_t cr,cg,cb; gfx_idx_rgb(c,&cr,&cg,&cb);
        gfx_fill_round_rgb_aa(x0,y0,x1,y1,r,cr,cg,cb);
    } else gfx_fill_round_idx(x0,y0,x1,y1,r,c);
}
static void rect_round(int x0,int y0,int x1,int y1,int r,uint8_t c){
    if (gfx_clip_active() && !gfx_clip_intersects(x0,y0,x1,y1)) return;
    if (gfx_is_lfb()) {
        uint8_t cr,cg,cb; gfx_idx_rgb(c,&cr,&cg,&cb);
        gfx_round_rect_rgb_aa(x0,y0,x1,y1,r,cr,cg,cb);
    } else gfx_round_rect_idx(x0,y0,x1,y1,r,c);
}

// 8x8 字体放大 2 倍绘制 ASCII (用于时钟大数字)
static void text2x(int x, int y, const char* s, uint8_t f, uint8_t b) {
    const uint8_t* font = (const uint8_t*)g_font8x8;   // 内置字体, 按 (ch-0x20)*8 索引 (与 vga/gfx 一致)
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch < 0x20) { x += 16; continue; }
        if (ch >= 128) ch = '?';
        const uint8_t* g = font + (uint32_t)(ch - 0x20) * 8;
        // font8x8.h: petme128 每字节一列, bit0=最上
        for (int col = 0; col < 8; col++) {
            uint8_t bits = g[col];
            for (int row = 0; row < 8; row++) {
                int on = (bits >> row) & 1;
                int c = on ? f : b;
                fill(x + col*2, y + row*2, x + col*2 + 1, y + row*2 + 1, c);
            }
        }
        x += 16;
    }
}

// 鼠标指针绘制已迁移至 window.c 的 wm_cursor_draw (多形态缩放光标, window_startup_fix T2)

// ============================================================
// 原创几何图标 (24x20 画布, 彩色方块底 + 白色图形)
// kind 0..8: 关于/用户/时钟/设置/终端/Python/C/Java/注销
// ============================================================
static void rect_square(int x,int y,int w,int h,uint8_t c) { rect(x,y,x+w-1,y+h-1,c); }

// gui_framework Phase 4: draw_icon 公开供 shell.c 使用
// 统一渲染器委托 (task 9.1): 消除 wm.c 与 icon.c 双份实现, 风格孤岛收敛为单一 icon_render_big
void draw_icon_big(int kind, int x, int y, int size) {
    icon_render_big(kind, x, y, size);
}

void draw_icon(int kind, int x, int y) {
    icon_render_big(kind, x, y, 26);
}

// ============================================================
// 应用窗口内容
// ============================================================
static void d_about(int x, int y, int w, int h) {
    uint8_t panel = theme_get_color_idx(COLOR_BG_PANEL);
    uint8_t field = theme_get_color_idx(COLOR_FIELD);
    uint8_t fg = theme_get_color_idx(COLOR_FG);
    uint8_t soft = theme_get_color_idx(COLOR_FG_SOFT);
    uint8_t accent = theme_get_color_idx(COLOR_ACCENT);
    int pad = theme_get_padding(PADDING_PANEL);
    int card_h = 40 * THEME_SF;
    if (card_h > h - 12 * THEME_SF) card_h = h - 12 * THEME_SF;
    fill_round(x + pad, y + pad, x + w - pad - 1, y + pad + card_h,
               theme_get_radius(RADIUS_CTRL_T), field);
    fill_round(x + pad + 7 * THEME_SF, y + pad + 7 * THEME_SF,
               x + pad + 27 * THEME_SF, y + pad + 27 * THEME_SF,
               7 * THEME_SF, accent);
    txt(x + pad + 12 * THEME_SF, y + pad + 10 * THEME_SF, "FS", fg, accent);
    txt(x + pad + 34 * THEME_SF, y + pad + 4 * THEME_SF, "FSOS", fg, field);
    txt(x + pad + 34 * THEME_SF, y + pad + 19 * THEME_SF, "现代原生桌面", soft, field);
    int yy = y + pad + card_h + 7 * THEME_SF;
    txt(x + pad, yy, "Aurora Desktop", accent, panel);
    txt(x + pad, yy + 14 * THEME_SF, "x86-64 - UEFI - 原生 GUI", soft, panel);
    txt(x + pad, yy + 28 * THEME_SF, "窗口、Dock、开始菜单统一设计", soft, panel);
}

static void d_users(int x, int y, int w, int h) {
    (void)h;
    uint8_t panel = theme_get_color_idx(COLOR_BG_PANEL);
    uint8_t field = theme_get_color_idx(COLOR_FIELD);
    uint8_t fg = theme_get_color_idx(COLOR_FG);
    uint8_t soft = theme_get_color_idx(COLOR_FG_SOFT);
    uint8_t accent = theme_get_color_idx(COLOR_ACCENT);
    int cnt = user_count();
    int row_h = 22 * THEME_SF;
    int pad = theme_get_padding(PADDING_PANEL);
    txt(x + pad, y + 2 * THEME_SF, "账户", fg, panel);
    txt(x + w - pad - 28 * THEME_SF, y + 2 * THEME_SF, "管理", accent, panel);
    for (int i = 0; i < cnt && i < 5; i++) {
        const UserRec* u = user_get(i);
        if (!u) break;
        int ry = y + 16 * THEME_SF + i * row_h;
        fill_round(x + pad, ry, x + w - pad - 1, ry + row_h - 3 * THEME_SF,
                   theme_get_radius(RADIUS_CTRL_T), field);
        fill_round(x + pad + 4 * THEME_SF, ry + 4 * THEME_SF,
                   x + pad + 16 * THEME_SF, ry + 16 * THEME_SF,
                   6 * THEME_SF, (u->role >= ROLE_ADMIN) ? accent : theme_get_color_idx(COLOR_ACCENT_SOFT));
        char line[32];
        int lp = 0;
        for (int c = 0; u->name[c] && lp < 20; c++) line[lp++] = u->name[c];
        line[lp] = 0;
        txt(x + pad + 22 * THEME_SF, ry + 3 * THEME_SF, line, fg, field);
        const char* role = (u->role == ROLE_ROOT) ? "root" : ((u->role == ROLE_ADMIN) ? "管理员" : "普通用户");
        txt(x + pad + 22 * THEME_SF, ry + 11 * THEME_SF, role, soft, field);
    }
}

static void d_clock(int x, int y, int w, int h) {
    (void)h;
    uint8_t panel = theme_get_color_idx(COLOR_BG_PANEL);
    uint8_t field = theme_get_color_idx(COLOR_FIELD);
    uint8_t fg = theme_get_color_idx(COLOR_FG);
    uint8_t soft = theme_get_color_idx(COLOR_FG_SOFT);
    uint8_t accent = theme_get_color_idx(COLOR_ACCENT);
    extern int rtc_h, rtc_m, rtc_s, rtc_ok;
    extern int rtc_y, rtc_mo, rtc_d;
    char buf[24];
    if (rtc_ok) {
        buf[0]=(char)('0'+rtc_h/10); buf[1]=(char)('0'+rtc_h%10); buf[2]=':';
        buf[3]=(char)('0'+rtc_m/10); buf[4]=(char)('0'+rtc_m%10); buf[5]=0;
    } else { buf[0]='-'; buf[1]='-'; buf[2]=':'; buf[3]='-'; buf[4]='-'; buf[5]=0; }
    fill_round(x + 8 * THEME_SF, y + 6 * THEME_SF,
               x + w - 8 * THEME_SF - 1, y + 44 * THEME_SF,
               theme_get_radius(RADIUS_CTRL_T), field);
    txt(x + 18 * THEME_SF, y + 13 * THEME_SF, buf, fg, field);
    if (rtc_ok) {
        int dp = 0;
        buf[dp++]='2'; buf[dp++]='0'; buf[dp++]=(char)('0'+rtc_y/10); buf[dp++]=(char)('0'+rtc_y%10);
        buf[dp++]='-'; buf[dp++]=(char)('0'+rtc_mo/10); buf[dp++]=(char)('0'+rtc_mo%10);
        buf[dp++]='-'; buf[dp++]=(char)('0'+rtc_d/10); buf[dp++]=(char)('0'+rtc_d%10); buf[dp]=0;
        txt(x + 18 * THEME_SF, y + 29 * THEME_SF, buf, soft, field);
    } else txt(x + 18 * THEME_SF, y + 29 * THEME_SF, "RTC 不可用", soft, field);
    uint32_t ms = get_ticks();
    uint32_t sec = ms / 1000u;
    int mm = (int)((sec / 60u) % 100u), ss = (int)(sec % 60u);
    buf[0]=(char)('0'+mm/10); buf[1]=(char)('0'+mm%10); buf[2]=':';
    buf[3]=(char)('0'+ss/10); buf[4]=(char)('0'+ss%10); buf[5]=0;
    txt(x + 8 * THEME_SF, y + 56 * THEME_SF, "运行时间", soft, panel);
    txt(x + 56 * THEME_SF, y + 56 * THEME_SF, buf, accent, panel);
}

// ============================================================
// RTC 时钟读取 (CMOS)
// ============================================================
int rtc_h = 0, rtc_m = 0, rtc_s = 0, rtc_ok = 0;
int rtc_y = 0, rtc_mo = 0, rtc_d = 0;

static uint8_t rtc_read_reg(uint8_t reg) {
    outb(0x70, reg);
    io_wait();
    return inb(0x71);
}

static int bcd_valid(uint8_t v) {
    return ((v >> 4) <= 9) && ((v & 0x0F) <= 9);
}

// rtc_update 已公开 (taskbar.h 声明, gui_framework Phase 5)
void rtc_update(void) {
    // 等待 CMOS 不处于更新中
    for (int i = 0; i < 1000; i++) {
        if (!(rtc_read_reg(0x0A) & 0x80)) break;
    }
    uint8_t s  = rtc_read_reg(0x00);
    uint8_t mi = rtc_read_reg(0x02);
    uint8_t h  = rtc_read_reg(0x04);
    uint8_t d  = rtc_read_reg(0x07);
    uint8_t mo = rtc_read_reg(0x08);
    uint8_t y  = rtc_read_reg(0x09);
    // 再读一次秒, 若相同则稳定
    uint8_t s2 = rtc_read_reg(0x00);
    if (s != s2) { s = s2; }

    // BCD 转二进制 (假设寄存器为 BCD; VMware 通常为 BCD 或二进制, 这里按 BCD 处理)
    auto_bcd:
    if (!bcd_valid(s) || !bcd_valid(mi) || !bcd_valid(h) ||
        !bcd_valid(d) || !bcd_valid(mo) || !bcd_valid(y)) {
        rtc_ok = 0;
        return;
    }
    rtc_s  = ((s  >> 4) * 10) + (s  & 0x0F);
    rtc_m  = ((mi >> 4) * 10) + (mi & 0x0F);
    rtc_h  = ((h  >> 4) * 10) + (h  & 0x0F);
    rtc_d  = ((d  >> 4) * 10) + (d  & 0x0F);
    rtc_mo = ((mo >> 4) * 10) + (mo & 0x0F);
    rtc_y  = ((y  >> 4) * 10) + (y  & 0x0F);
    if (rtc_h < 24 && rtc_m < 60 && rtc_s < 60 && rtc_mo >= 1 && rtc_mo <= 12 && rtc_d >= 1 && rtc_d <= 31) {
        rtc_ok = 1;
    } else {
        rtc_ok = 0;
    }
}

// ============================================================
// 窗口框架 (最大化/还原/最小化/关闭)
// gui_framework Phase 3: draw_window/win_hit/round_rect_hit/win_btn_x
// 已迁移至 window.c, 保留兼容别名供 wm.c 内部使用
// ============================================================
#define draw_window    wm_draw_window
#define win_hit        wm_hit_test
#define round_rect_hit wm_round_rect_hit
#define win_btn_x      wm_win_btn_x

// ============================================================
// 应用生命周期
// ============================================================
static void destroy_app(int idx) {
    if (idx < 0 || idx >= NAPP) return;
    g_closing[idx]=0;wm_window_anim_cancel(&g_app[idx]);wm_cursor_reset();
    // 统一的 else-if 链: 每个下标最多命中一个分支 (原来 idx==3 用的是独立 if,
    // 与后面的 else-if 链混用, 阅读上会误以为 idx==3 还可能落到其它分支)。
    if (idx == 3) settings_close();
    else if (idx == 5) vscode_close();
    else if (idx == 8) terminal_close();
    else if (idx == 10) browser_close();
    else if (idx >= SYSGUI_FIRST_APP) sysgui_on_wm_closed(idx - SYSGUI_FIRST_APP);  // ring3 客户端
    g_app[idx].open = 0;
    g_app[idx].minimized = 0;
    g_app[idx].maximized = 0;
    g_app[idx].z = 0;
    wm_set_drag(-1);
    wm_focus_top();
    g_force_redraw=1;
}

static void close_app(int idx){
    if(idx<0||idx>=NAPP||g_closing[idx])return;
    app_t*a=&g_app[idx];
    syslog(SYSLOG_INFO, "wm: window closing [%s]", a->name);
    anim_id_t id=wm_window_anim_begin(a,ANIM_WINDOW_CLOSE,a->x+a->w/20,a->y+a->h/20,a->w*9/10,a->h*9/10);
    if(id==ANIM_INVALID)destroy_app(idx);else g_closing[idx]=1;
    g_force_redraw=1;
}

static void wm_minimize_app(int idx) {
    if(idx<0 || idx>=NAPP || !g_app[idx].open)return;
    if(g_closing[idx]){destroy_app(idx);return;}
    wm_window_anim_cancel(&g_app[idx]);
    g_app[idx].minimized=1;
    if(g_focus==idx)wm_focus_top();
    g_force_redraw=1;
}

// ============================================================
// 启动动作
// ============================================================
static int launch(int act) {
    taskbar_context_close();
    overlay_close_except(OVERLAY_NONE);   // 任何启动动作前统一收起全部桌面浮层 (不叠加)
    if (act == ACT_LOGOFF) return 1;
    if (act == ACT_TOOLBOX) { toolbox_open(); return 0; }
    if (act == ACT_START || act == ACT_SEARCH) { g_start_open = 1; startmenu_set_open(1); return 0; }
    if (act == ACT_POWEROFF) { desktop_poweroff(); return 0; }
    if (act == ACT_TERMINAL) {
        // Phase 2 收尾: 终端已迁为 ring3 用户进程, 由内核按需派生 (替代内核内置终端)
        kernel_spawn_userland("terminal");
        return 0;
    }
    // Preserve saved launch IDs without resurrecting removed runtimes.
    if (act == 4 || act == ACT_PYTHON || act == ACT_CC || act == ACT_JAVA) act = 5;
    int app=act;
    if(app>=0&&app<NAPP){g_closing[app]=0;wm_window_anim_cancel(&g_app[app]);}
    if (act >= 0 && act < NAPP) {
        app_t* a = &g_app[act];
        // Reused process slots can only restore an existing client window.
        if(act>=SYSGUI_FIRST_APP&&!a->open)return 0;
        // Phase 4: 窗口数量上限检查
        if (!a->open) {
            int open_count = 0;
            for (int i = 0; i < NAPP; i++) if (g_app[i].open) open_count++;
            if (open_count >= NAPP) return 0;  // 所有窗口已打开, 拒绝
        }
        if (!a->open && act == 3) settings_open();
        if (!a->open && act == 5) vscode_open();
        if (!a->open && act == 6) filemgr_open();            // 文件管理器: 扫描磁盘文件
        if (!a->open && act == 9) taskmgr_open();
        if (!a->open && act == 7) disktool_open();           // 磁盘工具: 扫描磁盘/FS 信息
        if (!a->open && act == 10) chrome_open();            // 内置 Chrome (能力位门控, 降级到 browser.c)
        if (!a->open && act == 11) seccenter_open();         // 安全中心
        if (!a->open && act == 12) syslogview_open();        // 系统日志查看器
        if (!a->open) { a->open = 1; a->minimized = 0; a->maximized = 0;
            wm_window_anim_begin(a, ANIM_WINDOW_OPEN, a->x, a->y, a->w, a->h);
            syslog(SYSLOG_INFO, "wm: window opened [%s]", a->name); }
        else if (a->minimized) { a->minimized = 0;
            wm_window_anim_begin(a, ANIM_WINDOW_OPEN, a->x, a->y, a->w, a->h);
            syslog(SYSLOG_INFO, "wm: window restored [%s]", a->name); }
        a->z = wm_next_z();
        wm_set_focus(act);
    }
    return 0;
}

// 供其它模块 (如文件管理器) 在内部拉起一个窗口应用
void wm_launch_app(int act) { launch(act); }

// 供内核图形服务器 (sysgui) 关闭 ring3 客户端窗口
void wm_close_app(int idx) { close_app(idx); }

// ============================================================
// 快捷键系统
// ============================================================
static void hk_toggle_start(void);
static void hk_next_win(void);
static void hk_prev_win(void);
static void hk_show_desktop(void);
static void hk_terminal(void);
static void hk_taskmgr(void);
static void hk_help(void);
static void hk_close_win(void);
static void hk_logoff(void);
static void hk_settings(void);
static void hk_fullscreen(void);  // F11 全屏切换 (定义见后文)
static void hk_files(void){g_start_open=0;startmenu_set_open(0);launch(6);}
static void cycle_focus(int dir);

// hotkey_t 定义已迁移至 shell.h (gui_framework Phase 4)

// Ctrl+Alt+L: 从 FSOS 文件系统加载并运行 Linux ELF (默认 HELLO.ELF)
static void hk_linux_test(void) {
    int pid = linux_exec("HELLO.ELF");
    if (pid < 0) {
        // 失败: 在状态栏提示 (借用 taskmgr 思路? 这里简单忽略)
    }
}

const hotkey_t g_hotkeys[] = {
    { KB_MOD_GUI,             KEY_WIN, "Win 开始菜单",   hk_toggle_start },
    { KB_MOD_ALT,             KEY_TAB, "Alt+Tab 切换窗口",      hk_next_win },
    { KB_MOD_ALT|KB_MOD_SHIFT,KEY_TAB, "Shift+Tab 上一窗口",      hk_prev_win },
    { KB_MOD_GUI,            'd',     "Win+D 显示桌面", hk_show_desktop },
    { KB_MOD_GUI,            't',     "Win+T 终端",            hk_terminal },
    { KB_MOD_GUI,            'r',     "Win+R 运行",      hk_terminal },
    { KB_MOD_GUI,            'e',     "Win+E 文件", hk_files },
    { KB_MOD_GUI, 'i', "Win+I 设置", hk_settings },
    { KB_MOD_GUI,            'l',     "Win+L 注销",                hk_logoff },
    { KB_MOD_CTRL|KB_MOD_ALT,'t',     "Ctrl+Alt+T 终端", hk_terminal },
    { KB_MOD_CTRL|KB_MOD_ALT,KEY_DEL, "Ctrl+Alt+Del 任务",           hk_taskmgr },
    { KB_MOD_CTRL|KB_MOD_ALT,'l',     "Ctrl+Alt+L Linux", hk_linux_test },
    { KB_MOD_ALT,            KEY_F4,  "Alt+F4 关闭窗口",        hk_close_win },
    { 0,                      KEY_F11, "F11 全屏切换",            hk_fullscreen },
    { 0,                      KEY_F1, "F1 快捷键帮助",           hk_help },
};
#define NHK (sizeof(g_hotkeys)/sizeof(g_hotkeys[0]))
const int g_nhk = (int)(sizeof(g_hotkeys)/sizeof(g_hotkeys[0]));

static void cycle_focus(int dir) {
    int order[NAPP]; int n = 0;
    for (int i = 0; i < NAPP; i++) if (g_app[i].open) order[n++] = i;
    if (n == 0) return;
    int cur = -1;
    for (int i = 0; i < n; i++) if (order[i] == g_focus) { cur = i; break; }
    int nx = (cur + dir + n) % n;
    launch(order[nx]);
}

static void hk_toggle_start(void){
    taskbar_context_close();
    overlay_close_except(OVERLAY_START);   // T4: 打开开始菜单前关闭上下文菜单/工具箱, 再翻转
    g_start_open = !g_start_open; startmenu_set_open(g_start_open); g_show_help = 0;
}
static void hk_next_win(void){ cycle_focus(+1); }
static void hk_prev_win(void){ cycle_focus(-1); }
static void hk_show_desktop(void){
    taskbar_context_close();
    for (int i = 0; i < NAPP; i++) wm_minimize_app(i);
    overlay_close_except(OVERLAY_NONE);desktop_topbar_menu_close();sidebar_set_open(0);
    wm_set_focus(-1);g_show_help=0;
}
static void hk_terminal(void){ g_start_open = 0; startmenu_set_open(0); g_show_help = 0; launch(ACT_TERMINAL); g_wm_skip = 1; }
static void hk_taskmgr(void){ g_start_open = 0; startmenu_set_open(0); g_show_help = 0; launch(9); }
static void hk_help(void){ g_show_help = !g_show_help; toolbox_close(); g_start_open = 0; startmenu_set_open(0); }
static void hk_close_win(void){
    if (g_focus >= 0 && g_focus < NAPP && g_app[g_focus].open) {
        close_app(g_focus);
    }
    wm_set_focus(-1);
    for (int i = NAPP - 1; i >= 0; i--)
        if (g_app[i].open && !g_app[i].minimized) { wm_set_focus(i); break; }
}
static void hk_logoff(void){ g_wm_quit = 1; }
// 供控制中心"切换用户"/"锁定"调用: 回到登录界面要求重新登录
void wm_request_logoff(void){ g_wm_quit = 1; }
static void hk_settings(void){ g_start_open = 0; startmenu_set_open(0); g_show_help = 0; launch(3); }
// F11: 聚焦窗口切换全屏 (统一几何状态机的一部分)
static void hk_fullscreen(void){
    int f = wm_get_focus();
    if (f >= 0 && f < NAPP && g_app[f].open && !g_app[f].minimized)
        wm_toggle_fullscreen(&g_app[f]);
}

static int handle_hotkey(int k) {
    int mods = kb_mods();
    for (int i = 0; i < (int)NHK; i++) {
        if (mods == g_hotkeys[i].mods && k == g_hotkeys[i].key) {
            g_hotkeys[i].fn();
            return 1;
        }
    }
    return 0;
}

// gui_framework Phase 4: draw_help_overlay 已迁移至 shell.c
#define draw_help_overlay desktop_draw_help_overlay

// ============================================================
// gui_framework Phase 6: draw_start_menu/sm_* 已迁移至 startmenu.c
// ============================================================
#define draw_start_menu  startmenu_draw
#define sm_width         startmenu_width
#define sm_height        startmenu_height
#define sm_x0            startmenu_x0
#define sm_y0            startmenu_y0
#define sm_item_rect     startmenu_item_rect

// ============================================================
// gui_framework Phase 4: draw_icons/icon_hit 已迁移至 shell.c
// ============================================================
#define draw_icons    desktop_draw_icons
#define icon_hit      desktop_icon_hit

// ============================================================
// gui_framework Phase 5: draw_taskbar 已迁移至 taskbar.c
// ============================================================
#define draw_taskbar    taskbar_draw

// ============================================================
// gui_framework Phase 4: 壁纸/提示/右键菜单/电源 已迁移至 shell.c
// ============================================================
#define draw_wallpaper     desktop_draw_wallpaper
#define draw_tip           desktop_draw_tip
#define draw_context_menu  desktop_draw_context_menu
#define ctx_hit            desktop_ctx_hit
#define ctx_execute        desktop_ctx_execute
#define wm_poweroff        desktop_poweroff
#define wm_reboot          desktop_reboot

// ============================================================
// hires: 根据实际分辨率调整窗口初始几何 (比例缩放, 320x200 下不变)
// ============================================================
static void layout_put_dec(int v) {
    char buf[12]; int i = 0;
    if (v == 0) { gfx_ser_putc('0'); return; }
    if (v < 0) { gfx_ser_putc('-'); v = -v; }
    while (v && i < 10) { buf[i++] = (char)('0' + v % 10); v /= 10; }
    while (i > 0) gfx_ser_putc(buf[--i]);
}

static void wm_layout_init(void) {
    ui_metrics_t m;
    ui_metrics_compute(SCREEN_W, WM_TASKBAR_Y, desktop_topbar_h(), &m);
    // P2.8: 布局一次性输出 (仅初始化一次, 与 [perf] 同策略), 便于门禁检索证据。
    gfx_ser_str("[layout] work="); layout_put_dec(m.work_w);
    gfx_ser_putc('x'); layout_put_dec(m.work_h);
    gfx_ser_str(" scale_q8="); layout_put_dec(m.scale_q8);
    gfx_ser_str(" margin="); layout_put_dec(m.margin);
    gfx_ser_str("\r\n");
    for(int i=0;i<NAPP;i++){
        // Phase 2: ring3 外部窗口的几何由客户端请求 (sysgui_create) 决定, 此处不覆盖
        if (i >= SYSGUI_FIRST_APP) continue;
        int x,y,w,h;
        wm_layout_window(i,&m,&x,&y,&w,&h);
        g_app[i].x=x;g_app[i].y=y;g_app[i].w=w;g_app[i].h=h;
        g_app[i].ox=x;g_app[i].oy=y;g_app[i].ow=w;g_app[i].oh=h;
        g_app[i].rx=x;g_app[i].ry=y;g_app[i].rw=w;g_app[i].rh=h;
        g_app[i].geom_state=WM_GEOM_NORMAL;g_app[i].fullscreen=0;g_app[i].maximized=0;g_app[i].snap_region=SNAP_NONE;
        gfx_ser_str("[layout] win="); layout_put_dec(i);
        gfx_ser_str(" x="); layout_put_dec(x);
        gfx_ser_str(" y="); layout_put_dec(y);
        gfx_ser_str(" w="); layout_put_dec(w);
        gfx_ser_str(" h="); layout_put_dec(h);
        gfx_ser_str("\r\n");
    }
}


static int g_ev_quit = 0;        // 处理器请求退出桌面
static int g_ev_skip = 0;        // 处理器请求跳过一帧
static int g_ev_key_dirty = 0;   // 本帧有按键 -> 触发重绘

// T5: 回收所有 ring3 外部窗口槽位 (注销/退出桌面时调用)。
// 遍历 g_app[SYSGUI_FIRST_APP..NAPP-1], 对 open 槽位清零并通知客户端。
// 幂等: 对已关闭槽位无副作用。
void wm_ring3_reclaim_all(void) {
    for (int i = SYSGUI_FIRST_APP; i < NAPP; i++) {
        if (!g_app[i].open) continue;
        g_app[i].open = 0;
        g_app[i].minimized = 0;
        g_app[i].maximized = 0;
        g_app[i].z = 0;
        sysgui_on_wm_closed(i - SYSGUI_FIRST_APP);
    }
    g_force_redraw = 1;
}

// 分辨率运行时切换后重排内置窗口 (VGA_W/SCREEN_H 已是新值)。
// 已打开的窗口回到按新工作区计算的默认几何, 避免残留在屏幕外。
void wm_relayout(void) {
    wm_layout_init();
    g_force_redraw = 1;
}

static void wm_session_reset(void) {
    g_client_mouse_capture=-1;
    for (int i = 0; i < NAPP; i++) {
        // Phase 2: ring3 外部窗口不属于内置会话, 重置时保留 (否则客户端窗口会被清掉)
        if (i >= SYSGUI_FIRST_APP) continue;
        if (g_app[i].open) destroy_app(i);
        else { g_app[i].open=0; g_app[i].minimized=0; g_app[i].maximized=0; g_app[i].z=0; }
    }
    wm_layout_init();
    wm_set_maxz(1); wm_set_focus(-1); wm_set_drag(-1);
    wm_set_drag_offset(0,0);
    g_start_open=0; startmenu_set_open(0); toolbox_close(); g_show_help=0; g_ctx_open=0; g_sel_icon=-1;
    g_last_click_icon=-1; g_wm_skip=0; g_wm_quit=0; taskbar_session_reset(); g_force_redraw=1;
    // 新手提示: 每次进入桌面重新计时并显示 8 秒 (与 g_tip_visible/g_tip_until 的
    // 声明处注释一致)。原来这里写成 0/0 且没有任何地方给 g_tip_until 赋未来时刻,
    // 于是 shell.c 的 desktop_draw_tip() 永远不会显示 —— 提示功能实际不可达。
    g_tip_visible=1; g_tip_until=get_ticks()+8000u;
    g_wallpaper_palette_ready=0;
    g_ev_quit=0; g_ev_skip=0; g_ev_key_dirty=0;
    gfx_ser_str("[wm] session reset: ev_quit=0 ev_skip=0\n");
    syslog(SYSLOG_INFO, "wm: session reset @%u", get_ticks());
    // T5: 校验内置槽位残留 (供 T6 装载前定位)
    { int n = 0; for (int i = 0; i < SYSGUI_FIRST_APP; i++) if (g_app[i].open) n++;
      if (n > 1) syslog(SYSLOG_WARN, "wm: %d built-in windows open after session reset", n); }
    /* Start with a clean desktop. */
}

// T6: 启动窗口装载 — 开机进入桌面时的启动窗口策略。
// 遍历内置槽位 (i<SYSGUI_FIRST_APP): 若 >1 个 open 则仅保留第一个, 其余强制关闭。
// 开机不再强制弹出默认窗口 (原先无 open 槽位时会自动装载"关于"):
// 由用户通过顶栏菜单/开始菜单/桌面图标按需打开, 避免开机出现无关窗口。
void wm_startup_windows_load(void) {
    int first = -1;
    for (int i = 0; i < SYSGUI_FIRST_APP; i++) {
        if (!g_app[i].open) continue;
        if (first < 0) { first = i; continue; }
        // 多余的启动窗口: 强制关闭
        g_app[i].open = 0; g_app[i].minimized = 0; g_app[i].maximized = 0; g_app[i].z = 0;
    }
    if (first < 0) { g_force_redraw = 1; return; }   // 无启动窗口: 干净桌面
    app_t* a = &g_app[first];
    a->open = 1; a->minimized = 0; a->maximized = 0;
    wm_window_anim_begin(a, ANIM_WINDOW_OPEN, a->x, a->y, a->w, a->h);
    a->z = wm_next_z();
    wm_set_focus(first);
    g_force_redraw = 1;
    syslog(SYSLOG_INFO, "wm: startup window loaded [%s]", a->name);
}

// ============================================================
// gui_framework Phase 3: 全屏绘制回调 (注册至 compositor)
// ============================================================
static int s_draw_mx = 0, s_draw_my = 0;  // 当前鼠标位置 (供绘制回调使用)

static void wm_draw_all(const rect_t* region) {
    int mx = s_draw_mx, my = s_draw_my;
    // 脏区局部重绘: 每个脏区域单独重绘, 绘制前设置裁剪框 (region==NULL 表示全屏)。
    // 各元素先判断是否与裁剪框相交, 不相交则整段跳过, 避免无谓的整幅迭代。
    if (region) gfx_set_clip(region->x, region->y, region->x + region->w - 1, region->y + region->h - 1);
    else        gfx_reset_clip();

    draw_wallpaper();

    int top_h = desktop_topbar_h();
    if (gfx_clip_intersects(0, 0, VGA_W - 1, top_h - 1))
        desktop_draw_topbar(mx, my);
    draw_icons(mx, my);
    int order[NAPP], count=0;
    for(int i=0;i<NAPP;i++){int j=count;while(j>0&&g_app[order[j-1]].z>g_app[i].z){order[j]=order[j-1];j--;}order[j]=i;count++;}
    for (int zi=0;zi<count;zi++) {
        int i=order[zi]; app_t* a2=&g_app[i];
        if (!a2->open || (a2->minimized && !wm_window_anim_active(a2))) continue;
        if (gfx_clip_intersects(a2->x, a2->y, a2->x + a2->w + 5, a2->y + a2->h + 7))
            draw_window(a2, g_focus == i);
    }
    if (gfx_clip_intersects(0, 0, VGA_W - 1, SCREEN_H - 1))
        draw_tip();
    if (startmenu_is_visible() && gfx_clip_intersects(startmenu_x0(), startmenu_y0(),
            startmenu_x0() + startmenu_width() - 1, startmenu_y0() + startmenu_height() - 1))
        draw_start_menu(mx, my);
    if (toolbox_is_visible()) {
        int tx, ty, tw, th; toolbox_rect(&tx, &ty, &tw, &th);
        if (gfx_clip_intersects(tx, ty, tx + tw - 1, ty + th - 1)) toolbox_draw(mx, my);
    }
    {int dx,dy,dw,dh;taskbar_get_magnify_rect(&dx,&dy,&dw,&dh);
     if(gfx_clip_intersects(dx,dy,dx+dw-1,dy+dh-1))draw_taskbar(mx,my);}
    if (sidebar_is_open() && gfx_clip_intersects(VGA_W - SIDEBAR_SPAN, 0, VGA_W - 1, SCREEN_H - 1))
        sidebar_draw(mx, my);
    if (g_show_help) draw_help_overlay();
    if (g_ctx_open) draw_context_menu(mx, my);
    if (desktop_topbar_menu_get() >= 0) desktop_topbar_menu_draw(mx, my);  // 顶栏下拉菜单置于最上层
    if (taskbar_context_is_open()) taskbar_context_draw(mx,my);
    wm_cursor_draw(mx, my, wm_cursor_get());

    if (region) gfx_reset_clip();
}

// 是否存在"可见且未最小化"的聚焦窗口
static int wm_has_focus_window(void) {
    return g_focus >= 0 && g_focus < NAPP && g_app[g_focus].open && !g_app[g_focus].minimized;
}

// 轻量刷新 (应用 on_tick 光标闪烁 / 按键输入) 只失效受影响区域, 避免整屏重绘。
// 这是终端滚动/输入"卡顿"的主因修复: 以前每 0.5s 一次的光标闪烁 + 每次按键都会
// 触发 compositor_invalidate_all() (整屏 1920x1080 重绘)。
static void wm_inval_focus_regions(void) {
    if (wm_has_focus_window()) {
        app_t* a = &g_app[g_focus];
        int dx, dy, dw, dh;
        if (safe_callback_take_dirty(a, &dx, &dy, &dw, &dh))
            compositor_invalidate(dx, dy, dw, dh);
        else
            compositor_invalidate(a->x - 2, a->y - 2, a->w + 4, a->h + 4);   // 聚焦窗口(含阴影)
    }
    if (sidebar_is_open()) compositor_invalidate(VGA_W - SIDEBAR_SPAN, 0, SIDEBAR_SPAN, SCREEN_H);
    if (g_start_open)
        compositor_invalidate(startmenu_x0() - 4, startmenu_y0() - 6, startmenu_width() + 8, startmenu_height() + 12);
    if (g_ctx_open) {
        // P1B.6 (A10): 复用 desktop_ctx_rect 单一几何来源, 禁止硬编码尺寸
        int cx, cy, cw, ch, row;
        desktop_ctx_rect(&cx, &cy, &cw, &ch, &row);
        compositor_invalidate(cx, cy, cw, ch);
    }
}

// 纯鼠标移动时, 仅失效"光标矩形 + 受鼠标影响的热区", 由合成器局部重绘 -> 帧率大幅提升。
// 结构性变化(开窗口/点击/按键/动画/右键菜单/首帧/强制)仍走全屏重绘(行为不变)。
// 对热区按"旧位置或新位置任一端在内"失效, 同时覆盖进入与离开边界, 避免悬停高亮残留。
static void wm_inval_motion(int px0, int py0, int px1, int py1) {
    int W = VGA_W, H = SCREEN_H;
    int th = desktop_topbar_h();
    // 光标矩形: 与 wm_cursor_bounds 同源, 覆盖箭头/水平/垂直/双对角各形态最大外接框
    int bx,by,bw,bh;
    wm_cursor_bounds(px0,py0,&bx,&by,&bw,&bh);compositor_invalidate(bx,by,bw,bh);
    wm_cursor_bounds(px1,py1,&bx,&by,&bw,&bh);compositor_invalidate(bx,by,bw,bh);
    // 顶栏 (含日期时间)
    if ((py0 < th) || (py1 < th)) compositor_invalidate(0, 0, W, th);
    // Dock (悬停高亮随鼠标) — T4: 使用放大后矩形覆盖完整区域
    {int dx,dy,dw,dh;taskbar_get_magnify_rect(&dx,&dy,&dw,&dh);
     if((py0>=dy&&py0<dy+dh)||(py1>=dy&&py1<dy+dh)) compositor_invalidate(dx,dy,dw,dh);}
    // 侧边栏 (控制中心)
    if ((px0 >= W - SIDEBAR_SPAN && sidebar_is_open()) || (px1 >= W - SIDEBAR_SPAN && sidebar_is_open()))
        compositor_invalidate(W - SIDEBAR_SPAN, 0, SIDEBAR_SPAN, H);
    for(int i=0;i<g_nicon;i++){int x,y,w,h;desktop_icon_rect(i,&x,&y,&w,&h);
        if((px0>=x&&px0<x+w&&py0>=y&&py0<y+h)||(px1>=x&&px1<x+w&&py1>=y&&py1<y+h))
            compositor_invalidate(x,y,w,h);
    }
    // 窗口: 任一端落在某窗口内 -> 失效该窗口整窗 (标题栏按钮/客户区悬停随鼠标)
    for (int i = 0; i < NAPP; i++) {
        app_t* a = &g_app[i];
        if (!a->open || a->minimized) continue;
        int hit0 = (px0 >= a->x && px0 < a->x + a->w && py0 >= a->y && py0 < a->y + a->h);
        int hit1 = (px1 >= a->x && px1 < a->x + a->w && py1 >= a->y && py1 < a->y + a->h);
        if ((hit0 || hit1) && i < SYSGUI_FIRST_APP)
            compositor_invalidate(a->x, a->y, a->w, a->h);
    }
    if (g_start_open)
        compositor_invalidate(startmenu_x0() - 4, startmenu_y0() - 6, startmenu_width() + 8, startmenu_height() + 12);
    if (toolbox_is_open()) {                          // 工具箱悬停高亮随鼠标
        int tx, ty, tw, th; toolbox_rect(&tx, &ty, &tw, &th);
        compositor_invalidate(tx, ty, tw, th);
    }
    if (g_ctx_open) {
        // P1B.6 (A10): 复用 desktop_ctx_rect 单一几何来源, 禁止硬编码尺寸
        int cx, cy, cw, ch, row;
        desktop_ctx_rect(&cx, &cy, &cw, &ch, &row);
        compositor_invalidate(cx, cy, cw, ch);
    }
    if (desktop_topbar_menu_get() >= 0) {                 // 顶栏下拉悬停高亮随鼠标
        int mx2,my2,mw2,mh2; desktop_topbar_menu_rect(&mx2,&my2,&mw2,&mh2);
        if (mw2>0) compositor_invalidate(mx2, my2, mw2, mh2);
    }
}

// ============================================================
// 事件队列处理器 (T3.2/T3.3): 按优先级分发点击/按键
// 优先级: 控制中心/上下文菜单 > 开始菜单 > 任务栏 > 窗口 > 桌面 > 键盘
// ============================================================

// FSOS 应用工具箱面板 (桌面"FSOS 应用"图标入口): 点击/按键优先由面板消费。
// 返回 1=已消费; 0=未处理 (右键交给上下文菜单, Dock 点击放行给任务栏)。
static int h_toolbox(const gui_event_t* ev) {
    if (!toolbox_is_open()) return 0;
    int act = TOOLBOX_NONE;
    if (ev->type == EV_KEY) {
        if (ev->key == KEY_WIN || (kb_mods() & (KB_MOD_ALT | KB_MOD_GUI))) return 0;
        act = toolbox_on_key(ev->key, kb_mods());
    } else if (ev->type == EV_MOUSE_LEFT) {
        if (ev->y >= TASKBAR_Y || taskbar_hit_action(ev->x,ev->y)!=-1) {
            toolbox_close(); return 0;
        }   // Magnified icons can extend above the normal Dock strip.
        act = toolbox_on_click(ev->x, ev->y);
    } else if (ev->type == EV_MOUSE_RIGHT) {
        toolbox_close(); return 0;                                // 右键: 先收起, 交给上下文菜单
    } else return 0;
    g_force_redraw = 1;
    if (act == TOOLBOX_DISMISS) { toolbox_close(); return 1; }
    if (act != TOOLBOX_NONE) { if (launch(act)) g_ev_quit = 1; return 1; }   // launch() 内部收起面板
    return 1;
}

// PRIO_CTX_MENU: 控制中心浮动面板 + 上下文菜单 + 右键转发
static void dock_command(int command,int app) {
    if(command==DOCK_CMD_LAUNCH){if(launch(app))g_ev_quit=1;}
    else if(app>=0&&app<NAPP&&g_app[app].open){
        if(command==DOCK_CMD_MINIMIZE){
            wm_minimize_app(app);
        }else if(command==DOCK_CMD_CLOSE)close_app(app);
    }
    g_force_redraw=1;
}
static int h_priority_top(const gui_event_t* ev) {
    if(taskbar_context_is_open()){
        int app=-1;
        if(ev->type==EV_MOUSE_LEFT){int cmd=taskbar_context_mouse(ev->x,ev->y,&app);dock_command(cmd,app);return 1;}
        if(ev->type==EV_KEY){
            if(ev->key==KEY_WIN||(kb_mods()&(KB_MOD_ALT|KB_MOD_GUI)))taskbar_context_close();
            else {int cmd=taskbar_context_key(ev->key,&app);dock_command(cmd,app);return 1;}
        }
    }
    if(ev->type==EV_MOUSE_RIGHT){
        taskbar_context_close();
        if(taskbar_context_open(ev->x,ev->y)){
            overlay_close_except(OVERLAY_NONE);desktop_topbar_menu_close();
            sidebar_set_open(0);filemgr_close_ctx();g_force_redraw=1;return 1;
        }
    }
    // 工具箱面板优先消费 (与开始菜单互斥, 由打开方保证)
    if (toolbox_is_open() && h_toolbox(ev)) return 1;
    if (ev->type == EV_MOUSE_RIGHT) {
        // 桌面空白处弹出上下文菜单 (任务栏上不弹); T4: 先下沉开始菜单/工具箱浮层
        if (ev->y >= TASKBAR_Y) return 0;
        desktop_topbar_menu_close();   // 右键菜单与顶栏下拉互斥
        overlay_close_except(OVERLAY_CTX);
        int over_win = 0, target = -1, top_z = -1;
        for (int i = 0; i < NAPP; i++) {
            app_t* a = &g_app[i];
            if (a->open && !a->minimized &&
                ev->x >= a->x && ev->x < a->x + a->w && ev->y >= a->y && ev->y < a->y + a->h && a->z > top_z) { over_win = 1; target = i; top_z = a->z; }
        }
        if (!over_win) {
            g_ctx_open = 1; g_ctx_x = ev->x; g_ctx_y = ev->y; g_force_redraw = 1; filemgr_close_ctx();
        } else {
            app_t* a = &g_app[target];
            if(a->on_rmouse) safe_callback_on_rmouse(a, ev->x, ev->y);
            g_force_redraw = 1;
        }
        return 1;
    }
    if (ev->type != EV_MOUSE_LEFT) return 0;
    // 顶栏下拉菜单 (macOS 风格): 左键点击菜单项展开/收起, 点击条目执行
    if (ev->y < desktop_topbar_h()) {
        int idx = desktop_topbar_item_hit(ev->x, ev->y);
        if (idx >= 0) {
            if (desktop_topbar_menu_get() == idx) desktop_topbar_menu_close();
            else desktop_topbar_menu_open(idx);
            g_force_redraw = 1;
        } else if (desktop_topbar_menu_get() >= 0) {
            desktop_topbar_menu_close();   // 点到顶栏其它区域: 收起已开菜单
        }
        return 1;
    }
    // 下拉菜单打开且点击落在面板内: 执行对应条目
    if (desktop_topbar_menu_get() >= 0) {
        int act = desktop_topbar_menu_hit(ev->x, ev->y);
        if (act != -1) {
            if (act == -99) g_force_redraw = 1;          // 刷新桌面
            else launch(act);                            // 打开对应应用/窗口
            desktop_topbar_menu_close();
            g_force_redraw = 1;
            return 1;
        }
        desktop_topbar_menu_close();   // 点面板外: 收起 (点击透传给其它处理器)
        g_force_redraw = 1;
    }
    // 控制中心浮动面板优先接收点击
    if (sidebar_on_click(ev->x, ev->y)) { g_force_redraw = 1; return 1; }
    // 上下文菜单打开时优先消费
    if (g_ctx_open) {
        int hit = ctx_hit(ev->x, ev->y);
        if (hit >= 0) ctx_execute(hit);
        else g_ctx_open = 0;
        g_force_redraw = 1;
        return 1;
    }
    return 0;
}

// PRIO_START_MENU
static int h_start_menu(const gui_event_t* ev) {
    if(!g_start_open)return 0;
    desktop_topbar_menu_close();   // 开始菜单与顶栏下拉互斥
    int act=STARTMENU_NONE;
    if(ev->type==EV_KEY){if(ev->key==KEY_WIN||(kb_mods()&(KB_MOD_ALT|KB_MOD_GUI)))return 0;act=startmenu_on_key(ev->key,kb_mods());}
    else if(ev->type==EV_MOUSE_LEFT){
        if(ev->y>=TASKBAR_Y || taskbar_hit_action(ev->x,ev->y)!=-1){overlay_close_except(OVERLAY_NONE);return 0;}
        act=startmenu_on_click(ev->x,ev->y);
    }else return 0;
    g_force_redraw=1;
    if(act!=STARTMENU_NONE){overlay_close_except(OVERLAY_NONE);if(act!=STARTMENU_DISMISS&&launch(act))g_ev_quit=1;}
    return 1;
}

// PRIO_TASKBAR
static int h_taskbar(const gui_event_t* ev) {
    if (ev->type != EV_MOUSE_LEFT) return 0;
    int action = taskbar_hit_action(ev->x, ev->y);
    if(action==-1){
        int x,y,w,h;taskbar_get_rect(&x,&y,&w,&h);
        return ev->x>=x&&ev->x<x+w&&ev->y>=y&&ev->y<y+h;
    }
    taskbar_feedback(action);
    if(action==ACT_DOCK_PREV||action==ACT_DOCK_NEXT){taskbar_scroll(action==ACT_DOCK_PREV?-1:1);g_force_redraw=1;return 1;}
    if (action == ACT_START || action == ACT_SEARCH) { overlay_close_except(OVERLAY_START); g_start_open = action==ACT_SEARCH?1:!g_start_open; startmenu_set_open(g_start_open); }
    else if (action == ACT_TERMINAL) { hk_terminal(); }
    else if (action == ACT_POWEROFF) { desktop_poweroff(); }
    else if (action >= 0 && action < NAPP) {
        g_start_open = 0; startmenu_set_open(0);   // 从菜单选中应用后收起菜单 (与 ACT_TERMINAL 路径一致)
        app_t*a=&g_app[action];
        if(a->open&&!a->minimized&&g_focus==action&&!g_closing[action]){
            // A minimized window must not keep an opening/restore animation
            // alive: the compositor deliberately draws active animations.
            wm_minimize_app(action);
        }
        else launch(action);
    }
    g_force_redraw=1;
    return 1;
}

// PRIO_WINDOW: 标题栏拖动/关闭/最大化/最小化/客户区转发
static int h_window(const gui_event_t* ev) {
    if (ev->type != EV_MOUSE_LEFT) return 0;
    if (ev->y >= TASKBAR_Y) return 0;
    int mx = ev->x, my = ev->y;
    int hit_idx = -1, hit_what = -1, bestz = -1;
    for (int i = 0; i < NAPP; i++) {
        if (!g_app[i].open || g_app[i].minimized || g_closing[i]) continue;
        int what;
        if (win_hit(&g_app[i], mx, my, &what) && g_app[i].z > bestz) { bestz = g_app[i].z; hit_idx = i; hit_what = what; }
    }
    if (hit_idx < 0) return 0;
    wm_set_focus(hit_idx);
    g_app[hit_idx].z = wm_next_z();
    if (hit_what == 0) {                                    // 关闭
        close_app(hit_idx);
    } else if (hit_what == 1) {                             // 最大化/还原
        app_t* a = &g_app[hit_idx];
        wm_toggle_maximize(a);
    } else if (hit_what == 2) {                             // 最小化
        app_t* a = &g_app[hit_idx];
        int dcx, dcy;
        int ok = taskbar_item_center(hit_idx, &dcx, &dcy);
        anim_id_t aid = wm_window_anim_begin(a, ANIM_WINDOW_MINIMIZE,
            ok ? dcx - 24 : 10, ok ? dcy - 24 : TASKBAR_Y + 10, 48, 48);
        if (aid == ANIM_INVALID) wm_minimize_app(hit_idx);
    } else if (hit_what == 3) {                             // 标题栏拖动
        app_t* a = &g_app[hit_idx];
        if (a->geom_state != WM_GEOM_NORMAL) wm_restore_normal(a);
        g_resize_edges=0;
        wm_set_drag(hit_idx);
        wm_set_drag_offset(mx - a->x, my - a->y);
    } else if (hit_what >= HT_RESIZE_LEFT) {
        g_resize_edges=hit_what;wm_set_drag(hit_idx);
    } else if (hit_what == 4) {                             // 客户区: 转发鼠标给应用
        safe_callback_on_mouse(&g_app[hit_idx], mx, my, 1);
        if (hit_idx >= SYSGUI_FIRST_APP) g_client_mouse_capture=hit_idx;
    }
    g_force_redraw = 1;
    return 1;
}

// PRIO_DESKTOP: 桌面图标 (双击打开, 终端单击直接进入)
static int h_desktop(const gui_event_t* ev) {
    if (ev->type != EV_MOUSE_LEFT) return 0;
    // 点击桌面(命中图标或空白处)都收起所有浮层, 否则点空白桌面时启动器/工具箱仍残留
    overlay_close_except(OVERLAY_NONE);
    if (g_start_open) { g_start_open = 0; startmenu_set_open(0); }
    g_show_help = 0; toolbox_close(); g_ctx_open = 0;
    int hi = icon_hit(ev->x, ev->y);
    if (hi >= 0) {
        uint32_t now = get_ticks();
        int act = g_icons[hi].act;
        if (act == ACT_TERMINAL) {
            g_sel_icon = hi; g_last_click_icon = -1;
            if (launch(act)) g_ev_quit = 1; else g_ev_skip = 1;
        } else if (hi == g_last_click_icon && (now - g_last_click_t) < 400) {
            g_last_click_icon = -1;
            if (launch(act)) g_ev_quit = 1;
        } else {
            g_sel_icon = hi; g_last_click_icon = hi; g_last_click_t = now;
        }
    } else {
        g_sel_icon = -1; g_last_click_icon = -1;
    }
    g_force_redraw = 1;
    return 1;
}

// PRIO_KEYBOARD: 全局快捷键 > 焦点窗口 > 关闭/退出
static int h_keyboard(const gui_event_t* ev) {
    if (ev->type != EV_KEY) return 0;
    int k = ev->key;
    g_ev_key_dirty = 1;
    int consumed = 0;
    int closing = -1;
    if (handle_hotkey(k)) {
        consumed = 1;
    } else if (g_focus >= 0 && g_focus < NAPP && g_app[g_focus].open &&
               !g_app[g_focus].minimized && g_app[g_focus].on_key) {
        closing = g_focus;  // The callback may move focus before requesting close.
        consumed = safe_callback_on_key(&g_app[closing], k);
        // Client output becomes visible on commit, not when its input is queued.
        if (closing >= SYSGUI_FIRST_APP && consumed == 1) g_ev_key_dirty = 0;
    }
    if (consumed == GUI_KEY_CLOSE) {
        if (closing >= 0 && closing < NAPP && g_app[closing].open) {
            close_app(closing);
            if (g_focus == closing) {
                wm_set_focus(-1);
                for (int i = NAPP - 1; i >= 0; i--) {
                    if (g_app[i].open && !g_app[i].minimized) { wm_set_focus(i); break; }
                }
            }
        }
    } else if (!consumed) {
        if (k == KEY_ESC) {overlay_close_except(OVERLAY_NONE);g_show_help=0;}
    }
    return 1;
}

static void wm_register_handlers(void) {
    event_queue_register_handler(PRIO_CTX_MENU, h_priority_top);
    event_queue_register_handler(PRIO_START_MENU, h_start_menu);
    event_queue_register_handler(PRIO_TASKBAR, h_taskbar);
    event_queue_register_handler(PRIO_WINDOW, h_window);
    event_queue_register_handler(PRIO_DESKTOP, h_desktop);
    event_queue_register_handler(PRIO_KEYBOARD, h_keyboard);
}

// A client keeps the release even when the pointer leaves its window.
static void wm_client_mouse_update(const mouse_state_t* m,const mouse_state_t* prev) {
    int target=g_client_mouse_capture;
    if (target>=SYSGUI_FIRST_APP && target<NAPP) {
        app_t* a=&g_app[target];
        if (!a->open || a->minimized || g_closing[target]) g_client_mouse_capture=-1;
        else {
            if (!m->left || m->x!=prev->x || m->y!=prev->y)
                safe_callback_on_mouse(a,m->x,m->y,m->left);
            if (!m->left) g_client_mouse_capture=-1;
            return;
        }
    }
    if (m->left || (m->x==prev->x && m->y==prev->y) || g_drag>=0 ||
        g_start_open || toolbox_is_visible() || sidebar_is_open() || g_ctx_open ||
        taskbar_context_is_open() || desktop_topbar_menu_get()>=0) return;
    int top=-1, bestz=-1, what=-1;
    for(int i=0;i<NAPP;i++) {
        int hit;
        if(g_app[i].open && !g_app[i].minimized && !g_closing[i] &&
           win_hit(&g_app[i],m->x,m->y,&hit) && g_app[i].z>bestz) {
            top=i;bestz=g_app[i].z;what=hit;
        }
    }
    if(top>=SYSGUI_FIRST_APP && what==4)
        safe_callback_on_mouse(&g_app[top],m->x,m->y,0);
}

// Blur reads the whole panel backdrop. Repaint it together so previous text or
// glass pixels outside a small cursor damage rectangle never feed the filter.
static void wm_expand_blur_damage(void) {
    if(theme_get_blur_radius()<=0)return;
    rect_t panels[2];int count=0;
    if(sidebar_is_open())panels[count++]=(rect_t){VGA_W-SIDEBAR_SPAN,0,SIDEBAR_SPAN,SCREEN_H};
    if(toolbox_is_visible()) {
        rect_t* p=&panels[count++];toolbox_rect(&p->x,&p->y,&p->w,&p->h);
    }
    for(int p=0;p<count;p++) {
        rect_t regions[DIRTY_REGION_MAX];int n=compositor_get_regions(regions,DIRTY_REGION_MAX);
        for(int i=0;i<n;i++) {
            rect_t* r=&regions[i];rect_t* b=&panels[p];
            if(r->x<b->x+b->w && b->x<r->x+r->w && r->y<b->y+b->h && b->y<r->y+r->h) {
                compositor_invalidate(b->x,b->y,b->w,b->h);break;
            }
        }
    }
}

// ============================================================
// 主循环
// ============================================================

// 阶段 3 回滚开关 (T8.1): 置 1 时不经事件队列模块的优先级表, 主循环内直接按
// 优先级顺序同步调用各处理器; 置 0 使用 event_queue_dispatch()。用于隔离
// “事件队列分发”引入的回归, 不改动各处理器逻辑本身。
#define LEGACY_EVENT_LOOP 0

// T8: 渲染性能可观测 — FPS 与操作延迟告警
#define WM_FPS_WARN_THRESHOLD  20
#define WM_OP_WARN_THRESHOLD   100
#define WM_SCROLL_DIRTY_WARN_PCT 40

void wm_perf_check_fps(int fps, uint32_t now) {
    if (fps >= 0 && fps < WM_FPS_WARN_THRESHOLD)
        syslog(SYSLOG_WARN, "wm: fps=%d < %d @%u %dx%d", fps, WM_FPS_WARN_THRESHOLD, now, VGA_W, SCREEN_H);
}

void wm_perf_check_op(const char* op, uint32_t elapsed) {
    if (elapsed > WM_OP_WARN_THRESHOLD)
        syslog(SYSLOG_WARN, "wm: op [%s] took %u ms > %d", op, elapsed, WM_OP_WARN_THRESHOLD);
}

void wm_perf_check_scroll_dirty(int dx, int dy, int dw, int dh, uint32_t now) {
    if (dw <= 0 || dh <= 0) return;
    long dirty_area = (long)dw * dh;
    long screen_area = (long)VGA_W * SCREEN_H;
    if (screen_area <= 0) return;
    int pct = (int)(dirty_area * 100 / screen_area);
    if (pct >= WM_SCROLL_DIRTY_WARN_PCT)
        syslog(SYSLOG_WARN, "wm: scroll dirty %dx%d=%d%% >= %d @%u %dx%d",
               dw, dh, pct, WM_SCROLL_DIRTY_WARN_PCT, now, VGA_W, SCREEN_H);
    (void)dx; (void)dy;
}

void wm_demo_run(void) {
    (void)g_gfx_inited;

    // gui_framework Phase 2: 初始化运行时 Theme API (深色主题 + 分辨率自适应)
    theme_init(gfx_is_lfb(), gfx_font_scale());

    // gui_framework Phase 3: 初始化合成器与事件队列
    compositor_init(wm_draw_all);
    event_queue_init();
    wm_register_handlers();      // T3.2: 注册 6 档优先级事件处理器
    anim_init();
    settings_apply_preferences();
    taskbar_init();
    sidebar_init();

    // 每一次“进入桌面”都是一个新的 UI session：关闭残留窗口、清空焦点、重置布局。
    // 这样注销 -> 登录 -> 再进入桌面不会叠加上一会话的窗口。
    wm_session_reset();

    // T6: 装载启动窗口 (至多 1 个可见、非最小化, 播放打开动画)
    wm_startup_windows_load();

    mp_fsos_prefetch();

    mouse_state_t prev; mouse_get(&prev);
    int skip = 0;
    int s_first = 1;
    int s_tip   = -1;
    uint32_t s_tb = 0;
    // 浮层(开始菜单/工具箱)上一帧可见性: 动画结束帧无任何其它失效源,
    // 不显式失效旧区域会把"带浮层的最后一帧"永远留在屏幕上 (菜单关不上残留)。
    int s_start_vis = 0, s_toolbox_vis = 0;

    for (;;) {
        mouse_state_t m;
        mouse_get(&m);
        // 网络/蓝牙状态变化: 只失效真正展示这些状态的局部区域, 不要触发全屏重绘。
        // 旧实现 connectivity_tick() 返回 1 时直接 g_force_redraw=1 -> 结构性全屏重绘,
        // 在虚拟网卡状态抖动的环境里会每隔几秒整屏重绘一次, 而整屏重绘会重画 ring3
        // 终端窗口(直接读 ww->surf 且无同步), 偶发读到"已清未画"的中间帧 -> 应用界面
        // 每隔几秒闪烁一次。改为局部失效后, 只有顶栏 NET/BT 指示 / 设置-网络窗口 /
        // 侧边栏需要刷新, 全屏稳定不再闪。
        if(connectivity_tick()){
            compositor_invalidate(0, 0, VGA_W, desktop_topbar_h());
            if(g_app[3].open && !g_app[3].minimized) compositor_invalidate(g_app[3].x, g_app[3].y, g_app[3].w, g_app[3].h);
            if(sidebar_is_open()) compositor_invalidate(VGA_W - SIDEBAR_SPAN, 0, SIDEBAR_SPAN, SCREEN_H);
        }
        if (skip) { prev = m; event_queue_sync_mouse(); skip = 0; }

        int mx = m.x, my = m.y;

        // T3.2: 采集本帧边沿事件 (左键/右键/按键) 并按优先级分发
        // 优先级: 控制中心/上下文菜单 > 开始菜单 > 任务栏 > 窗口 > 桌面 > 键盘
#if LEGACY_EVENT_LOOP
        event_queue_poll_from_drivers();
        {
            gui_event_t ev;
            while (event_queue_pop(&ev)) {
                if (h_priority_top(&ev)) continue;
                if (h_start_menu(&ev))   continue;
                if (h_taskbar(&ev))      continue;
                if (h_window(&ev))       continue;
                if (h_desktop(&ev))      continue;
                h_keyboard(&ev);
            }
        }
#else
        event_queue_poll_from_drivers();
        event_queue_dispatch();
#endif
        if (g_ev_quit) break;
        wm_client_mouse_update(&m,&prev);
        if (g_ev_skip) { g_ev_skip = 0; skip = 1; }   // 桌面图标启动后跳过一帧

        // 滚轮：发送给“光标下最顶层、且能处理按键的窗口”，而非仅焦点窗口。
        // 这样把鼠标移到终端上滚动即可滚动，不必先点击获取焦点——否则终端未获得
        // 焦点时滚轮毫无反应，表现为“有时在终端里滚动没有用”。
        if (m.wheel != 0) {
            int dx,dy,dw,dh;taskbar_get_rect(&dx,&dy,&dw,&dh);
            if(taskbar_context_is_open()){
                int app=-1;taskbar_context_key(m.wheel>0?KEY_UP:KEY_DOWN,&app);g_force_redraw=1;
            }else if(mx>=dx&&mx<dx+dw&&my>=dy&&my<dy+dh){
                if(taskbar_scroll(m.wheel>0?-1:1))g_force_redraw=1;
            }else{
                int hit_idx = -1, bestz = -1;
                for (int i = 0; i < NAPP; i++) {
                    app_t* a = &g_app[i];
                    if (a->open && !a->minimized && a->on_key &&
                        mx >= a->x && mx < a->x + a->w &&
                        my >= a->y && my < a->y + a->h && a->z > bestz) {
                        bestz = a->z; hit_idx = i;
                    }
                }
                if (hit_idx >= 0) {
                    app_t* fa = &g_app[hit_idx];
                    int n = m.wheel > 4 ? 4 : (m.wheel < -4 ? -4 : m.wheel);
                    if (n == 0) n = (m.wheel > 0) ? 1 : -1;
                    if (safe_callback_on_wheel(fa, n)) {
                        int dx, dy, dw, dh;
                        if (safe_callback_take_dirty(fa, &dx, &dy, &dw, &dh)) {
                            compositor_invalidate(dx, dy, dw, dh);
                            wm_perf_check_scroll_dirty(dx, dy, dw, dh, get_ticks());
                        } else
                            compositor_invalidate(fa->x - 2, fa->y - 2, fa->w + 4, fa->h + 4);
                    } else {
                        int wk = (m.wheel > 0) ? KEY_WHEEL_UP : KEY_WHEEL_DOWN;
                        int count = n > 0 ? n : -n;
                        for (int wi = 0; wi < count; ++wi) safe_callback_on_key(fa, wk);
                        compositor_invalidate(fa->x - 2, fa->y - 2, fa->w + 4, fa->h + 4);
                    }
                }
            }
        }

        // 右键事件已由事件队列 PRIO_CTX_MENU 处理器 (h_priority_top) 处理

        // 新手提示超时自动消失。"尚未到期" 判定写成 (int32_t)(now - until) < 0,
        // 即下面的 >= 0 表示已到期: 无符号相减后按有符号比较, 在 ±2^31 ms
        // (约 24 天) 的回绕范围内都正确, 不要改写成 now >= g_tip_until。
        // 该行同时驱动 tip_changed -> 结构性全屏重绘, 提示消失后不会残留像素。
        if (g_tip_visible && (int32_t)(get_ticks() - g_tip_until) >= 0) g_tip_visible = 0;

        // ---- 拖动中 ----
        // 快速拖动时 press..release 可能被 vmmouse 一次批量排空 (合成输入/卡顿后爆发),
        // 中间"按住移动"帧被跳过; 松手分支同样应用最终指针位置, 保证窗口落在落点。
        if (g_drag >= 0) {
            if (!m.left) {
                { app_t* a = &g_app[g_drag];
                  if (g_resize_edges) { wm_resize(a,g_resize_edges,mx,my);g_force_redraw=1; }
                  else if (!a->maximized) {
                      if (a->snap_region != SNAP_NONE) { win_snap_restore(a); g_snap_region = SNAP_NONE; }
                      a->x = mx - g_dox; a->y = my - g_doy;
                      if (a->x < 0) a->x = 0;
                      if (a->y < 2) a->y = 2;
                      wm_constrain(a);
                      g_snap_region = win_snap_on_drag(a, mx, my);
                      g_force_redraw=1;
                  } }
                // Phase 4: 松手时若有 Snap 区域则提交
                if (g_snap_region != SNAP_NONE && g_drag >= 0 && g_drag < NAPP) {
                    win_snap_commit(&g_app[g_drag], g_snap_region);
                    g_snap_region = SNAP_NONE;
                }
                wm_set_drag(-1);
            } else {
                app_t* a = &g_app[g_drag];
                if (g_resize_edges) { wm_resize(a,g_resize_edges,mx,my);g_force_redraw=1; }
                else if (!a->maximized) {
                    // Phase 4: Snap 状态拖动先还原原几何
                    if (a->snap_region != SNAP_NONE) {
                        win_snap_restore(a);
                        g_snap_region = SNAP_NONE;
                    }
                    a->x = mx - g_dox; a->y = my - g_doy;
                    if (a->x < 0) a->x = 0;
                    if (a->y < 2) a->y = 2;
                    wm_constrain(a);
                    // Phase 4: 检测 Snap 触发并绘制预览
                    g_snap_region = win_snap_on_drag(a, mx, my);
                    g_force_redraw=1;
                }
            }
        }
        // 点击事件已由事件队列按优先级分发:
        //   PRIO_CTX_MENU(h_priority_top) > PRIO_START_MENU > PRIO_TASKBAR > PRIO_WINDOW > PRIO_DESKTOP

        // ---- 键盘已由事件队列 PRIO_KEYBOARD 处理器处理 (h_keyboard) ----
        // 全局快捷键 > 焦点窗口 on_key > GUI_KEY_CLOSE 关闭窗口 / ESC 退出桌面
        if (g_wm_skip) { skip = 1; g_wm_skip = 0; }
        if (g_wm_quit) break;

        // ---- 脏帧判定 + 局部重绘: 结构性变化全屏重绘, 纯鼠标移动仅失效热区 ----
        int structural_was_active = anim_structural_active();
        int anim_active = anim_tick();
        wm_window_anim_tick();
        for(int i=0;i<NAPP;i++)if(g_closing[i]&&!wm_window_anim_active(&g_app[i]))destroy_app(i);
        taskbar_update(mx,my);
        {
            int dx,dy,dw,dh;
            if(taskbar_take_dirty(&dx,&dy,&dw,&dh))compositor_invalidate(dx,dy,dw,dh);
        }
        // 浮层可见性跳变 (打开/关闭动画的开始与结束帧): 显式失效其整个区域。
        // 关闭动画结束的那一帧 anim_active 仍为真但 anim_structural_active() 已为假,
        // 且鼠标未动 -> 局部合成没有任何失效区域 -> 浮层最后一帧残留在屏幕上。
        {
            int sv = startmenu_is_visible();
            if (sv != s_start_vis) {
                compositor_invalidate(startmenu_x0() - 4, startmenu_y0() - 6,
                                      startmenu_width() + 8, startmenu_height() + 12);
                s_start_vis = sv;
            }
            int tv = toolbox_is_visible();
            if (tv != s_toolbox_vis) {
                int tx, ty, tw, th; toolbox_rect(&tx, &ty, &tw, &th);
                compositor_invalidate(tx, ty, tw, th);
                s_toolbox_vis = tv;
            }
        }
        int btn_changed = (m.left != prev.left) || (m.right != prev.right);
        int moved       = (m.x != prev.x) || (m.y != prev.y);
        // 光标形态: 每帧根据鼠标位置刷新 (边缘悬停显示缩放光标); 形态变化时才强制重绘
        wm_cursor_update(m.x, m.y);
        if (wm_cursor_get() != g_last_cursor) { g_last_cursor = wm_cursor_get(); g_force_redraw = 1; }
        int tip_changed = (g_tip_visible != s_tip);
        int k_dirty     = g_ev_key_dirty; g_ev_key_dirty = 0;
        int on_tick_dirty = (g_focus >= 0 && g_focus < NAPP && g_app[g_focus].open
                             && !g_app[g_focus].minimized && g_app[g_focus].on_tick
                             && safe_callback_on_tick(&g_app[g_focus]));
        s_tip   = g_tip_visible;

        // RTC 每帧只读一次 (这里是全工程唯一调用点): shell.c 的顶栏时钟与 wm.c 的
        // "时钟" 窗口都只消费 rtc_* 数值, 不再各自去扫 CMOS; 下面的 rtc_dirty 判定
        // 也依赖本次刷新。空闲帧同样要走这一步, 否则没有重绘请求时时钟会停摆。
        // (任务栏/Dock 本身不显示时间, 见 taskbar.c。)
        rtc_update();
        int rtc_dirty = 0;
        if (rtc_ok) {
            uint32_t tb = (uint32_t)(rtc_h * 3600 + rtc_m * 60);
            if (g_app[2].open) tb = tb * 60 + (uint32_t)rtc_s;   // 时钟窗口打开时按秒刷新
            if (tb != s_tb) { s_tb = tb; rtc_dirty = 1; }
        } else {
            uint32_t tb = get_ticks() / 1000u;
            if (tb != s_tb) { s_tb = tb; rtc_dirty = 1; }
        }

        // ---- 看门狗: 桌面主循环即系统心跳 (稳定性支柱) ----
        static int wd_id = -1; static uint32_t wd_last = 0;
        if (wd_id < 0) wd_id = watchdog_register("desktop");
        watchdog_feed(wd_id);
        { uint32_t wd_now = get_ticks();
          if (wd_now - wd_last >= 1000) { wd_last = wd_now; watchdog_monitor(); sysgui_tick_all();
            // A static desktop intentionally paints few frames. Treating that
            // as low FPS produced a warning and disk flush every idle second.
            compositor_tick_fps();
            if(compositor_was_busy())wm_perf_check_fps(compositor_get_fps(), wd_now); } }

        // ring3 窗口几何变化 (最大化/贴靠/还原/拖拽缩放结束) -> 通知客户端重分配表面,
        // 实现终端等应用随窗口自适应。拖动缩放期间 (g_drag>=0) 不通知, 避免每帧重分配
        // 表面; 松手后一次性通知最终尺寸 (期间旧表面会被合成器缩放填充, 视觉无碍)。
        for (int i = 0; i < SYSGUI_MAX_WINDOWS; i++) {
            int idx = SYSGUI_FIRST_APP + i;
            app_t* sa = &g_app[idx];
            if (!sa->open) { s_sysgui_lw[i] = 0; s_sysgui_lh[i] = 0; continue; }
            int cw = sa->w - 20, ch = sa->h - WM_TITLE_H - 16;
            if (cw < 1) cw = 1; if (ch < 1) ch = 1;
            // 拖动缩放中 (g_drag>=0) 或开窗/关窗/最大化动画中: 不通知也不更新记忆,
            // 待动作"落定"后一次性通知最终几何, 避免动画期间每帧重分配表面造成卡顿
            if (g_drag < 0 && !wm_window_anim_active(sa)) {
                if (!sa->minimized && (s_sysgui_lw[i] != cw || s_sysgui_lh[i] != ch)) {
                    // P1B.4 (A08): 通知失败则不提交记忆值, 下次 tick 重试
                    if (sysgui_notify_resize(i, cw, ch) != 0) continue;
                }
                s_sysgui_lw[i] = cw; s_sysgui_lh[i] = ch;
            }
            // 拖动缩放中: 不更新 last, 松手后由上面分支统一通知最终几何
        }

        sysgui_flush_commits();
        int dirty = compositor_has_dirty() || s_first || anim_active || moved || btn_changed || k_dirty
                 || tip_changed || on_tick_dirty || g_force_redraw || rtc_dirty;

        if (dirty) {
            s_draw_mx = mx; s_draw_my = my;
            int structural = s_first || structural_was_active || anim_structural_active() || btn_changed
                           || tip_changed || g_force_redraw;
            if (structural) {
                compositor_invalidate_all();
                wm_cursor_reset();
            } else {
                if (k_dirty || on_tick_dirty) {
                    if (wm_has_focus_window()) wm_inval_focus_regions();
                    else compositor_invalidate_all();
                }
                if (moved) wm_inval_motion(prev.x, prev.y, m.x, m.y);
                if (rtc_dirty) {
                    compositor_invalidate(0, 0, VGA_W, desktop_topbar_h());
                    if (g_app[2].open) compositor_invalidate(g_app[2].x, g_app[2].y, g_app[2].w, g_app[2].h);
                }
            }
            wm_expand_blur_damage();
            compositor_compose();
            compositor_flip();
        }
        s_first=0;g_force_redraw=0;
        prev = m;
        __asm__ volatile("hlt");
    }

    // T5: 注销/退出桌面前回收所有 ring3 外部窗口槽位, 避免下一会话残留
    wm_ring3_reclaim_all();

    gfx_clear_idx(COL_WALL_F);
    gfx_flip();
    extern void vga_init(void);
    vga_init();
}
