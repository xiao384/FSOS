// filemgr.c - FSOS 文件管理器 (现代化 UI: 侧边栏 + 工具栏 + 双视图 + 搜索 + 复制移动)
//
// 功能: 浏览磁盘文件与文件夹、侧边栏导航、面包屑路径、列表/图标双视图、搜索过滤、
//       打开/新建/删除/改名/复制/移动/粘贴、右键上下文菜单、状态栏提示。
// 与 wm 的 app_t 回调契约一致 (draw/key/on_mouse 签名同其它窗口应用)。
// 设计依据: .codeartsdoer/specs/filemgr_modern_ui/spec.md / design.md / tasks.md
#include "filemgr.h"
#include "gfx.h"
#include "vga.h"
#include "cjk.h"
#include "kb.h"
#include "filesys.h"
#include "editor.h"
#include "wm.h"
#include "ata.h"
#include "layout.h"
#include "theme.h"
#include "control.h"
#include "idt.h"
#include "theme_api.h"
#include "shell.h"
#include <stdint.h>

// ---- 视觉常量 (经主题令牌查询) ----
#define FM_HDR_H          theme_get_metric(METRIC_TITLE_HEIGHT)
#define FM_ROW_H          theme_get_metric(METRIC_ROW_HEIGHT)
#define FM_FOOT_H         theme_get_metric(METRIC_ROW_HEIGHT)
#define FM_ICON_SIZE      theme_get_metric(METRIC_ICON_SIZE)
#define FM_ICON_GAP       theme_get_padding(PADDING_MD)
#define FM_SIDEBAR_THRESHOLD 480
#define FM_DOUBLE_CLICK_MS 400
#define FM_MAX_DEPTH 8
#define FM_CRUMB_SEP 16

// ---- 绘图助手 ----
static void txt(int x,int y,const char*s,uint8_t f,uint8_t b){cjk_ui_text(x,y,s,f,b);}
static void txt_ellipsis(int x,int y,const char*s,int w,uint8_t f,uint8_t b){cjk_ui_text_ellipsis(x,y,s,w,f,b);}
static void fill_round(int x0,int y0,int x1,int y1,int r,uint8_t c){uint8_t R,G,B;gfx_idx_rgb(c,&R,&G,&B);if(gfx_is_lfb())gfx_fill_round_rgb_aa(x0,y0,x1,y1,r,R,G,B);else gfx_fill_round_idx(x0,y0,x1,y1,r,c);}
static void rect_round(int x0,int y0,int x1,int y1,int r,uint8_t c){uint8_t R,G,B;gfx_idx_rgb(c,&R,&G,&B);if(gfx_is_lfb())gfx_round_rect_rgb_aa(x0,y0,x1,y1,r,R,G,B);else gfx_round_rect_idx(x0,y0,x1,y1,r,c);}

// ---- 静态全局状态: 文件列表 ----
static char g_fm_names[FS_MAX_FILES][FS_NAME_SZ];
static int  g_fm_size[FS_MAX_FILES];
static uint8_t g_fm_type[FS_MAX_FILES];
static int  g_fm_n = 0;
static int  g_fm_sel = 0;
static int  g_fm_top = 0;
static char g_fm_msg[40];
static int  g_fm_mode = 0;        // 0 常规, 1 输入(改名/新建文件/新建文件夹)
static int  g_fm_op   = 0;        // 输入模式: 0 改名, 1 新建文件, 2 新建文件夹
static char g_fm_input[FS_NAME_SZ];
static int  g_fm_confirm = 0;     // 删除二次确认
static int  g_fm_delidx = -1;

// ---- 静态全局状态: 布局缓存 ----
static int  g_fm_x = 0, g_fm_y = 0, g_fm_w = 0, g_fm_h = 0;
static int  g_fm_list0 = 0, g_fm_listH = 0, g_fm_listX = 0, g_fm_listW = 0;

// ---- 静态全局状态: 视图模式 + 搜索 ----
static int  g_fm_view = 0;                          // 0=列表视图, 1=图标视图
static char g_fm_search[FS_NAME_SZ];                // 搜索关键字
static int  g_fm_visible[FS_MAX_FILES];             // 显示索引→真实索引映射
static int  g_fm_visible_n = 0;                     // 过滤后可见项数
static int  g_fm_search_focused = 0;                // 搜索框聚焦态

// ---- 静态全局状态: 剪贴板 ----
static uint32_t g_fm_clip_dir = 0;                  // 剪贴板源目录 LBA
static char     g_fm_clip_name[FS_NAME_SZ];          // 剪贴板源文件名
static int      g_fm_clip_is_move = 0;               // 0=复制 1=移动
static int      g_fm_clip_valid = 0;                 // 剪贴板是否有数据

// ---- 静态全局状态: 导航 ----
static uint32_t g_fm_dir = LBA_FS_DIR;              // 当前目录块 LBA
static uint32_t g_fm_stack[8];                      // 祖先目录 LBA 栈
static char     g_fm_path[8][FS_NAME_SZ];           // 祖先目录名栈 (面包屑)
static int      g_fm_depth = 0;                     // 当前层级深度
static int      g_fm_crumb_omit[9];                 // 面包屑各级省略标记
static int      g_crumb_x[9], g_crumb_w[9];

// ---- 静态全局状态: 双击检测 ----
static int      g_last_row = -1;
static uint32_t g_last_row_time = 0;

// ---- 静态全局状态: 右键上下文菜单 ----
static int   g_fm_ctx = 0;            // 菜单是否打开
static int   g_fm_ctx_x = 0, g_fm_ctx_y = 0;
static int   g_fm_ctx_n = 0;
static int   g_fm_ctx_act[12];        // 1打开 2改名 3删除 4新建文件 5刷新 6新建文件夹 7上级 8复制 9移动 10粘贴
static int   g_fm_ctx_file = -1;

// ---- 静态全局状态: 工具栏热区缓存 ----
static int g_fm_back_x, g_fm_back_w;             // 后退按钮
static int g_fm_view_x, g_fm_view_w;             // 视图切换区
static int g_fm_search_x, g_fm_search_w;         // 搜索框区

// ---- 侧边栏入口表 ----
typedef struct { const char* label; uint32_t dir_lba; int is_device; int valid; } fm_sidebar_entry_t;
static fm_sidebar_entry_t g_fm_sidebar_entries[5];
static int g_fm_sidebar_n = 0;
static int g_fm_sidebar_entry_y[5];  // 各入口 Y 坐标 (hit test 用)
static int g_fm_sidebar_entry_h = 28;

// ---- 极小字符串助手 (内核 -ffreestanding, 无 libc) ----
static int fm_strlen(const char* s){ int n=0; while(s&&s[n]) n++; return n; }
static void set_msg(const char* s){ char* p=g_fm_msg; while(*s)*p++=*s++; *p=0; }
static char* app_str(char* p, const char* s){ while(*s)*p++=*s++; return p; }
static char* app_uint(char* p, unsigned u){
    if(u==0){ *p++='0'; return p; }
    char t[16]; int i=0;
    while(u){ t[i++]=(char)('0'+(u%10)); u/=10; }
    while(i) *p++=t[--i];
    return p;
}
static char* app_gb(char* p, uint64_t tot){
    uint64_t bytes = tot * 512u;
    uint64_t gx = bytes * 100u / 1000000000u;
    p = app_uint(p, (unsigned)(gx/100));
    *p++='.';
    unsigned d = (unsigned)(gx%100);
    if(d<10) *p++='0';
    p = app_uint(p, d);
    p = app_str(p, "GB");
    return p;
}
static int fm_tolower(int c){ if(c>='A'&&c<='Z') return c+'a'-'A'; return c; }

static int fm_isdir(int idx){ return (idx>=0 && idx<g_fm_n && g_fm_type[idx]==FS_TYPE_DIR && !(g_fm_names[idx][0]=='.'&&g_fm_names[idx][1]=='.')); }
static int fm_isup(int idx){  return (idx>=0 && idx<g_fm_n && g_fm_names[idx][0]=='.'&&g_fm_names[idx][1]=='.'); }

// ==================== 模块 2: 布局 ====================
static int fm_sidebar_w(int w){
    if(w < FM_SIDEBAR_THRESHOLD) return 0;
    int p = theme_get_padding(PADDING_PANEL);
    if(p < 8) p = 8;
    return p * 14;  // ~112px when p=8
}

// ==================== 模块 7: 搜索过滤 ====================
static int fm_search_match(const char* name, const char* keyword){
    if(!keyword[0]) return 1;
    int nl = fm_strlen(name), kl = fm_strlen(keyword);
    for(int i=0; i<=nl-kl; i++){
        int match = 1;
        for(int j=0; j<kl; j++){
            if(fm_tolower(name[i+j]) != fm_tolower(keyword[j])){ match=0; break; }
        }
        if(match) return 1;
    }
    return 0;
}

static void fm_search_filter(void){
    g_fm_visible_n = 0;
    if(!g_fm_search[0]){
        for(int i=0; i<g_fm_n; i++) g_fm_visible[i] = i;
        g_fm_visible_n = g_fm_n;
    } else {
        for(int i=0; i<g_fm_n; i++){
            if(fm_search_match(g_fm_names[i], g_fm_search))
                g_fm_visible[g_fm_visible_n++] = i;
        }
    }
    if(g_fm_sel >= g_fm_visible_n) g_fm_sel = g_fm_visible_n - 1;
    if(g_fm_sel < 0) g_fm_sel = 0;
    g_fm_top = 0;
}

static void fm_search_update(const char* keyword){
    int i=0;
    while(keyword[i] && i<FS_NAME_SZ-1){ g_fm_search[i]=keyword[i]; i++; }
    g_fm_search[i]=0;
    fm_search_filter();
}

// ==================== 模块 3: 导航状态机 ====================
static void fm_refresh(void);

static void fm_nav_enter(const char* name){
    if(g_fm_depth >= FM_MAX_DEPTH){ set_msg("目录层级过深"); return; }
    uint32_t sub = fs_subdir_lba(g_fm_dir, name);
    if(sub == 0) return;
    g_fm_stack[g_fm_depth] = g_fm_dir;
    int i=0; while(name[i] && i<FS_NAME_SZ-1){ g_fm_path[g_fm_depth][i]=name[i]; i++; }
    g_fm_path[g_fm_depth][i]=0;
    g_fm_depth++;
    g_fm_dir = sub;
    g_fm_sel = 0; g_fm_top = 0;
    fm_refresh();
}

static void fm_nav_up(void){
    if(g_fm_depth <= 0){ set_msg("已在根目录"); return; }
    g_fm_depth--;
    g_fm_dir = g_fm_stack[g_fm_depth];
    g_fm_sel = 0; g_fm_top = 0;
    fm_refresh();
}

static void fm_nav_goto(int depth){
    if(depth < 0 || depth > g_fm_depth) return;
    while(g_fm_depth > depth) fm_nav_up();
}

static void fm_nav_goto_lba(uint32_t lba, const char* path_label){
    if(lba == 0) return;
    g_fm_dir = lba;
    g_fm_depth = 0;
    int i=0;
    if(path_label){
        while(path_label[i] && i<FS_NAME_SZ-1){ g_fm_path[0][i]=path_label[i]; i++; }
    }
    g_fm_path[0][i]=0;
    g_fm_sel = 0; g_fm_top = 0;
    g_fm_search[0]=0;
    g_fm_search_focused=0;
    fm_refresh();
}

static void fm_refresh(void){
    g_fm_n = 0;
    if(g_fm_depth > 0){
        g_fm_names[0][0]='.'; g_fm_names[0][1]='.'; g_fm_names[0][2]=0;
        g_fm_type[0] = FS_TYPE_DIR; g_fm_size[0] = 0;
        g_fm_n = 1;
    }
    int m = fs_list_in(g_fm_dir, g_fm_names + g_fm_n, g_fm_type + g_fm_n, FS_MAX_FILES - g_fm_n);
    g_fm_n += m;
    for(int i=0;i<g_fm_n;i++){
        if(fm_isdir(i)) g_fm_size[i] = 0;
        else if(!fm_isup(i)) g_fm_size[i] = fs_size_in(g_fm_dir, g_fm_names[i]);
    }
    if(g_fm_sel>=g_fm_n) g_fm_sel=g_fm_n-1;
    if(g_fm_sel<0) g_fm_sel=0;
    g_fm_confirm=0; g_fm_delidx=-1;
    g_fm_ctx=0;
    fm_search_filter();
}

// ==================== 模块 11: 剪贴板 ====================
static void fm_clip_set(uint32_t src_dir, const char* src_name, int is_move){
    g_fm_clip_dir = src_dir;
    int i=0; while(src_name[i] && i<FS_NAME_SZ-1){ g_fm_clip_name[i]=src_name[i]; i++; }
    g_fm_clip_name[i]=0;
    g_fm_clip_is_move = is_move;
    g_fm_clip_valid = 1;
}
static void fm_clip_clear(void){
    g_fm_clip_valid = 0;
    g_fm_clip_dir = 0;
    g_fm_clip_name[0] = 0;
    g_fm_clip_is_move = 0;
}
static int fm_clip_has_data(void){ return g_fm_clip_valid; }

// ==================== 模块 12: 文件操作 ====================
static int fm_op_rename(uint32_t dir, const char* old, const char* new_name){
    if(!new_name[0]){ set_msg("名称不能为空"); return -1; }
    int rc = fs_rename_in(dir, old, new_name);
    if(rc < 0){ set_msg("改名失败"); return -1; }
    set_msg("已改名");
    fm_refresh();
    return 0;
}

static int fm_op_delete(uint32_t dir, const char* name, int is_dir){
    int rc;
    if(is_dir){ rc = fs_rmdir(dir, name); set_msg(rc==0?"已删除":(rc==-2?"文件夹非空":"删除失败")); }
    else { rc = fs_remove_in(dir, name); set_msg(rc==0?"已删除":"删除失败"); }
    if(rc==0) fm_refresh();
    return rc;
}

static int fm_op_newfile(uint32_t dir, const char* name){
    if(!name[0]){ set_msg("名称不能为空"); return -1; }
    if(fs_size_in(dir, name)>=0){ set_msg("文件已存在"); return -1; }
    if(fs_write_in(dir, name, "")<0){ set_msg("创建失败"); return -1; }
    fm_refresh();
    wm_launch_app(5); editor_open_file_in(name, dir);
    return 0;
}

static int fm_op_newdir(uint32_t dir, const char* name){
    if(!name[0]){ set_msg("名称不能为空"); return -1; }
    int rc = fs_mkdir(dir, name);
    set_msg(rc==0?"已新建文件夹":(rc==-1?"重名":"数据区满"));
    if(rc==0) fm_refresh();
    return rc;
}

static char g_fm_paste_buf[FS_MAX_FILES * 512];
static int fm_op_paste(uint32_t target_dir){
    if(!g_fm_clip_valid){ set_msg("剪贴板为空"); return -1; }
    if(fs_size_in(g_fm_clip_dir, g_fm_clip_name) < 0){
        set_msg("源文件不存在");
        fm_clip_clear();
        return -1;
    }
    if(fs_size_in(target_dir, g_fm_clip_name) >= 0){
        set_msg("目标已存在同名文件");
        return -1;
    }
    int sz = fs_read_in(g_fm_clip_dir, g_fm_clip_name, g_fm_paste_buf, sizeof(g_fm_paste_buf));
    if(sz < 0){ set_msg("读取源文件失败"); return -1; }
    if(sz >= (int)sizeof(g_fm_paste_buf)) sz = (int)sizeof(g_fm_paste_buf)-1;
    g_fm_paste_buf[sz] = 0;
    if(fs_write_in(target_dir, g_fm_clip_name, g_fm_paste_buf) < 0){
        set_msg("目标目录已满");
        return -1;
    }
    if(g_fm_clip_is_move){
        fs_remove_in(g_fm_clip_dir, g_fm_clip_name);
        fm_clip_clear();
        set_msg("已移动");
    } else {
        set_msg("已粘贴");
    }
    fm_refresh();
    return 0;
}

// ==================== 模块 4: 侧边栏 ====================
static void fm_sidebar_init(void){
    g_fm_sidebar_n = 0;
    // 收藏位置分组
    g_fm_sidebar_entries[g_fm_sidebar_n].label = "桌面"; g_fm_sidebar_entries[g_fm_sidebar_n].is_device = 0; g_fm_sidebar_entries[g_fm_sidebar_n].valid = 1; g_fm_sidebar_n++;
    g_fm_sidebar_entries[g_fm_sidebar_n].label = "文档"; g_fm_sidebar_entries[g_fm_sidebar_n].is_device = 0; g_fm_sidebar_entries[g_fm_sidebar_n].valid = 1; g_fm_sidebar_n++;
    g_fm_sidebar_entries[g_fm_sidebar_n].label = "下载"; g_fm_sidebar_entries[g_fm_sidebar_n].is_device = 0; g_fm_sidebar_entries[g_fm_sidebar_n].valid = 1; g_fm_sidebar_n++;
    g_fm_sidebar_entries[g_fm_sidebar_n].label = "根目录"; g_fm_sidebar_entries[g_fm_sidebar_n].dir_lba = LBA_FS_DIR; g_fm_sidebar_entries[g_fm_sidebar_n].is_device = 0; g_fm_sidebar_entries[g_fm_sidebar_n].valid = 1; g_fm_sidebar_n++;
    // 设备分组
    g_fm_sidebar_entries[g_fm_sidebar_n].label = "系统磁盘"; g_fm_sidebar_entries[g_fm_sidebar_n].dir_lba = LBA_FS_DIR; g_fm_sidebar_entries[g_fm_sidebar_n].is_device = 1; g_fm_sidebar_entries[g_fm_sidebar_n].valid = 1; g_fm_sidebar_n++;
}

static void fm_sidebar_resolve(void){
    // 定位收藏目录 LBA
    const char* fav_names[] = {"桌面", "文档", "下载"};
    for(int i=0; i<3; i++){
        uint32_t lba = fs_subdir_lba(LBA_FS_DIR, fav_names[i]);
        if(lba == 0){ g_fm_sidebar_entries[i].valid = 0; g_fm_sidebar_entries[i].dir_lba = 0; }
        else { g_fm_sidebar_entries[i].valid = 1; g_fm_sidebar_entries[i].dir_lba = lba; }
    }
}

static void fm_sidebar_draw(int x, int y, int w, int h){
    if(w <= 0) return;
    uint8_t title=theme_get_color_idx(COLOR_BG_TITLE), panel=theme_get_color_idx(COLOR_BG_PANEL);
    uint8_t fg=theme_get_color_idx(COLOR_FG), soft=theme_get_color_idx(COLOR_FG_SOFT);
    uint8_t hover=theme_get_color_idx(COLOR_ACCENT_SOFT), disabled=theme_get_color_idx(COLOR_DISABLED);
    int fh=theme_get_font_h(FONT_TOKEN_BODY);

    gfx_fill_idx(x, y, x+w-1, y+h-1, title);

    int yy = y + 12;
    cjk_ui_text(x+10, yy, "收藏位置", soft, title);
    yy += 24;

    int fav_count = 4;  // 桌面/文档/下载/根目录
    for(int i=0; i<fav_count && i<g_fm_sidebar_n; i++){
        fm_sidebar_entry_t* e = &g_fm_sidebar_entries[i];
        g_fm_sidebar_entry_y[i] = yy;
        uint8_t bg = title;
        int is_current = (e->valid && e->dir_lba == g_fm_dir);
        if(is_current){ bg = hover; fill_round(x+4, yy-2, x+w-5, yy+g_fm_sidebar_entry_h-3, 4, bg); }
        uint8_t col = e->valid ? fg : disabled;
        cjk_ui_text_ellipsis(x+16, yy+(g_fm_sidebar_entry_h-fh)/2, e->label, w-24, col, bg);
        yy += g_fm_sidebar_entry_h;
    }

    yy += 8;
    cjk_ui_text(x+10, yy, "设备", soft, title);
    yy += 24;

    for(int i=fav_count; i<g_fm_sidebar_n; i++){
        fm_sidebar_entry_t* e = &g_fm_sidebar_entries[i];
        g_fm_sidebar_entry_y[i] = yy;
        uint8_t bg = title;
        int is_current = (e->valid && e->dir_lba == g_fm_dir);
        if(is_current){ bg = hover; fill_round(x+4, yy-2, x+w-5, yy+g_fm_sidebar_entry_h-3, 4, bg); }
        cjk_ui_text_ellipsis(x+16, yy+(g_fm_sidebar_entry_h-fh)/2, e->label, w-24, fg, bg);
        // 容量标签
        char cap[32]; char* sp=cap; sp=app_gb(sp, ata_total_sectors()); *sp=0;
        cjk_ui_text_ellipsis(x+w-fm_strlen(cap)*8-8, yy+(g_fm_sidebar_entry_h-fh)/2, cap, w-20, soft, bg);
        yy += g_fm_sidebar_entry_h;
    }
}

static int fm_sidebar_hit(int mx, int my){
    int side = fm_sidebar_w(g_fm_w);
    if(side <= 0) return 0;
    if(mx < g_fm_x || mx >= g_fm_x + side) return 0;
    if(my < g_fm_y + FM_HDR_H || my >= g_fm_y + g_fm_h - FM_FOOT_H) return 0;
    for(int i=0; i<g_fm_sidebar_n; i++){
        fm_sidebar_entry_t* e = &g_fm_sidebar_entries[i];
        if(!e->valid) continue;
        if(my >= g_fm_sidebar_entry_y[i]-2 && my < g_fm_sidebar_entry_y[i]+g_fm_sidebar_entry_h-2){
            fm_nav_goto_lba(e->dir_lba, e->label);
            return 1;
        }
    }
    return 0;
}

// ==================== 模块 5: 工具栏 ====================
static void fm_crumb_layout(int x, int w_avail){
    int fh=theme_get_font_h(FONT_TOKEN_BODY);
    int cx = x;
    int total_w = 0;
    int widths[9];
    for(int i=0; i<=g_fm_depth; i++){
        const char* label = i ? g_fm_path[i-1] : "FSOS";
        widths[i] = cjk_ui_text_w(label);
        total_w += widths[i] + FM_CRUMB_SEP;
    }
    int can_fit = (total_w <= w_avail);
    for(int i=0; i<=g_fm_depth; i++){
        g_fm_crumb_omit[i] = 0;
        if(!can_fit && i > 0 && i < g_fm_depth){
            g_fm_crumb_omit[i] = 1;
        }
        g_crumb_x[i] = cx;
        int tw = g_fm_crumb_omit[i] ? cjk_ui_text_w("…") : widths[i];
        g_crumb_w[i] = tw;
        cx += tw + FM_CRUMB_SEP;
    }
}

static void fm_toolbar_draw(int x, int y, int w){
    uint8_t title=theme_get_color_idx(COLOR_BG_TITLE), field=theme_get_color_idx(COLOR_FIELD);
    uint8_t fg=theme_get_color_idx(COLOR_FG), soft=theme_get_color_idx(COLOR_FG_SOFT);
    uint8_t hover=theme_get_color_idx(COLOR_ACCENT_SOFT), disabled=theme_get_color_idx(COLOR_DISABLED);
    uint8_t accent=theme_get_color_idx(COLOR_ACCENT);
    int fh=theme_get_font_h(FONT_TOKEN_BODY);

    gfx_fill_idx(x, y, x+w-1, y+FM_HDR_H-1, title);

    // 后退按钮
    int back_w = 60;
    g_fm_back_x = x + 8;
    g_fm_back_w = back_w;
    int back_y = y + (FM_HDR_H - 24) / 2;
    if(g_fm_depth > 0){
        control_t c; control_init(&c, CTRL_BUTTON, 0, g_fm_back_x, back_y, back_w, 24, "后退"); control_draw(&c);
    } else {
        control_t c; control_init(&c, CTRL_BUTTON, 0, g_fm_back_x, back_y, back_w, 24, "后退"); control_set_enabled(&c, 0); control_draw(&c);
    }

    // 面包屑区
    int crumb_x = g_fm_back_x + back_w + 12;
    int crumb_w = w - back_w - 12 - 140 - 120 - 24;  // 减去后退/视图切换/搜索框/边距
    if(crumb_w < 80) crumb_w = 80;
    fm_crumb_layout(crumb_x, crumb_w);
    for(int i=0; i<=g_fm_depth; i++){
        const char* label = i ? g_fm_path[i-1] : "FSOS";
        if(g_fm_crumb_omit[i]){
            cjk_ui_text_ellipsis(g_crumb_x[i], y+(FM_HDR_H-fh)/2, "…", g_crumb_w[i], soft, title);
        } else {
            cjk_ui_text_ellipsis(g_crumb_x[i], y+(FM_HDR_H-fh)/2, label, g_crumb_w[i], fg, title);
        }
    }

    // 视图切换区
    int view_w = 120;
    g_fm_view_x = x + w - 140 - view_w - 12;
    g_fm_view_w = view_w;
    int view_y = y + (FM_HDR_H - 24) / 2;
    int btn_w = (view_w - 4) / 2;
    {
        control_t c; control_init(&c, CTRL_BUTTON, 0, g_fm_view_x, view_y, btn_w, 24, "列表");
        if(g_fm_view == 0) control_set_state(&c, CTRL_STATE_FOCUSED);
        control_draw(&c);
    }
    {
        control_t c; control_init(&c, CTRL_BUTTON, 1, g_fm_view_x+btn_w+4, view_y, btn_w, 24, "图标");
        if(g_fm_view == 1) control_set_state(&c, CTRL_STATE_FOCUSED);
        control_draw(&c);
    }

    // 搜索框
    int search_w = 140;
    g_fm_search_x = x + w - search_w - 8;
    g_fm_search_w = search_w;
    int search_y = y + (FM_HDR_H - 24) / 2;
    uint8_t search_bg = g_fm_search_focused ? theme_get_color_idx(COLOR_FIELD_FOCUS) : field;
    fill_round(g_fm_search_x, search_y, g_fm_search_x+search_w-1, search_y+23, 4, search_bg);
    if(g_fm_search[0]){
        cjk_ui_text_ellipsis(g_fm_search_x+8, search_y+(24-fh)/2, g_fm_search, search_w-16, fg, search_bg);
    } else if(!g_fm_search_focused){
        cjk_ui_text_ellipsis(g_fm_search_x+8, search_y+(24-fh)/2, "搜索…", search_w-16, soft, search_bg);
    }
    if(g_fm_search_focused){
        int text_w = cjk_ui_text_w(g_fm_search);
        int cx = g_fm_search_x + 8 + text_w;
        int cy = search_y + 4;
        gfx_fill_idx(cx, cy, cx+1, cy+15, fg);
    }
}

static int fm_toolbar_hit(int mx, int my, int ldown){
    if(my < g_fm_y || my >= g_fm_y + FM_HDR_H) return 0;
    if(ldown != 1) return 1;

    // 后退按钮
    if(mx >= g_fm_back_x && mx < g_fm_back_x + g_fm_back_w){
        if(g_fm_depth > 0) fm_nav_up();
        return 1;
    }
    // 面包屑
    for(int i=0; i<=g_fm_depth; i++){
        if(!g_fm_crumb_omit[i] && mx >= g_crumb_x[i] && mx < g_crumb_x[i]+g_crumb_w[i]){
            fm_nav_goto(i);
            return 1;
        }
    }
    // 视图切换
    if(mx >= g_fm_view_x && mx < g_fm_view_x + g_fm_view_w){
        int btn_w = (g_fm_view_w - 4) / 2;
        if(mx < g_fm_view_x + btn_w) g_fm_view = 0;
        else g_fm_view = 1;
        return 1;
    }
    // 搜索框
    if(mx >= g_fm_search_x && mx < g_fm_search_x + g_fm_search_w){
        g_fm_search_focused = 1;
        return 1;
    }
    // 点击工具栏空白处取消搜索聚焦
    g_fm_search_focused = 0;
    return 1;
}

// ==================== 模块 8: 列表视图 ====================
static void fm_listview_draw(int x, int y, int w, int h){
    uint8_t panel=theme_get_color_idx(COLOR_BG_PANEL), field=theme_get_color_idx(COLOR_FIELD);
    uint8_t fg=theme_get_color_idx(COLOR_FG), soft=theme_get_color_idx(COLOR_FG_SOFT);
    uint8_t hover=theme_get_color_idx(COLOR_ACCENT_SOFT);
    int fh=theme_get_font_h(FONT_TOKEN_BODY);

    // 列头
    gfx_fill_idx(x, y, x+w-1, y+27, field);
    cjk_ui_text(x+6, y+(28-fh)/2, "名称", soft, field);
    if(w >= 220) cjk_ui_text(x+w-88, y+(28-fh)/2, "大小 / 类型", soft, field);
    // 列头分隔线
    uint8_t border=theme_get_color_idx(COLOR_BORDER);
    gfx_fill_idx(x, y+27, x+w-1, y+27, border);

    g_fm_list0 = y + 32;
    g_fm_listH = h - 32;
    g_fm_listX = x;
    g_fm_listW = w;
    if(g_fm_listH < 0) g_fm_listH = 0;

    int rows = g_fm_listH / FM_ROW_H;
    if(g_fm_sel < g_fm_top) g_fm_top = g_fm_sel;
    if(rows > 0 && g_fm_sel >= g_fm_top + rows) g_fm_top = g_fm_sel - rows + 1;
    if(g_fm_top < 0) g_fm_top = 0;

    for(int r=0; r<rows; r++){
        int vi = g_fm_top + r;
        if(vi >= g_fm_visible_n) break;
        int idx = g_fm_visible[vi];
        if(idx >= g_fm_n) break;
        int yy = g_fm_list0 + r * FM_ROW_H;
        uint8_t rb = (vi == g_fm_sel) ? hover : panel;
        if(vi == g_fm_sel) fill_round(x, yy, x+w-1, yy+FM_ROW_H-2, 4, rb);
        draw_icon_big(fm_isdir(idx)?10:6, x+4, yy+4, 18);
        cjk_ui_text_ellipsis(x+28, yy+(FM_ROW_H-fh)/2, g_fm_names[idx], w-(w>=220?124:32), fg, rb);
        if(w >= 220){
            char size[24]; char* sp=size;
            if(fm_isdir(idx)) sp=app_str(sp,"文件夹");
            else if(fm_isup(idx)) sp=app_str(sp,"上级");
            else { sp=app_uint(sp, g_fm_size[idx]>0?(unsigned)g_fm_size[idx]:0); sp=app_str(sp," B"); }
            *sp=0;
            cjk_ui_text_ellipsis(x+w-88, yy+(FM_ROW_H-fh)/2, size, 84, soft, rb);
        }
    }

    if(!g_fm_visible_n && rows){
        const char* msg = g_fm_search[0] ? "无匹配结果" : "文件夹为空";
        cjk_ui_text(x+8, g_fm_list0+8, msg, soft, panel);
    }
}

// ==================== 模块 9: 图标视图 ====================
static void fm_iconview_draw(int x, int y, int w, int h){
    uint8_t panel=theme_get_color_idx(COLOR_BG_PANEL);
    uint8_t fg=theme_get_color_idx(COLOR_FG), soft=theme_get_color_idx(COLOR_FG_SOFT);
    uint8_t hover=theme_get_color_idx(COLOR_ACCENT_SOFT);
    int fh=theme_get_font_h(FONT_TOKEN_BODY);

    g_fm_listX = x;
    g_fm_listW = w;
    g_fm_list0 = y;
    g_fm_listH = h;

    int icon_sz = FM_ICON_SIZE;
    int gap = FM_ICON_GAP;
    if(icon_sz < 32) icon_sz = 32;
    if(gap < 8) gap = 8;
    int cell_w = icon_sz + gap;
    int cell_h = icon_sz + gap + 20;  // 图标 + 标签
    int cols = (w + gap) / cell_w;
    if(cols < 1) cols = 1;
    int rows_per_screen = h / cell_h;
    if(rows_per_screen < 1) rows_per_screen = 1;

    // 滚动校正 (g_fm_top 为首可见行)
    int sel_row = g_fm_sel / cols;
    if(sel_row < g_fm_top) g_fm_top = sel_row;
    if(sel_row >= g_fm_top + rows_per_screen) g_fm_top = sel_row - rows_per_screen + 1;
    if(g_fm_top < 0) g_fm_top = 0;

    for(int r=0; r<rows_per_screen; r++){
        for(int c=0; c<cols; c++){
            int vi = (g_fm_top + r) * cols + c;
            if(vi >= g_fm_visible_n) break;
            int idx = g_fm_visible[vi];
            if(idx >= g_fm_n) break;
            int ix = x + c * cell_w + gap/2;
            int iy = y + r * cell_h + gap/2;
            if(vi == g_fm_sel){
                fill_round(ix-2, iy-2, ix+icon_sz+1, iy+icon_sz+20, 4, hover);
            }
            draw_icon_big(fm_isdir(idx)?10:6, ix, iy, icon_sz);
            cjk_ui_text_ellipsis(ix-4, iy+icon_sz+2, g_fm_names[idx], cell_w-4, fg, panel);
        }
    }

    if(!g_fm_visible_n){
        const char* msg = g_fm_search[0] ? "无匹配结果" : "文件夹为空";
        cjk_ui_text(x+8, y+8, msg, soft, panel);
    }
}

// ==================== 模块 10: 主内容区分发 ====================
static void fm_content_draw(int x, int y, int w, int h){
    uint8_t panel=theme_get_color_idx(COLOR_BG_PANEL);
    gfx_fill_idx(x, y, x+w-1, y+h-1, panel);
    if(g_fm_view == 0) fm_listview_draw(x, y, w, h);
    else fm_iconview_draw(x, y, w, h);
}

static int fm_content_hit(int mx, int my, int ldown){
    if(mx < g_fm_listX || mx >= g_fm_listX + g_fm_listW) return 0;
    if(my < g_fm_list0 || my >= g_fm_list0 + g_fm_listH) return 0;

    uint32_t now = get_ticks();

    if(g_fm_view == 0){
        // 列表视图命中
        int row = (my - g_fm_list0) / FM_ROW_H + g_fm_top;
        if(row < 0 || row >= g_fm_visible_n) return 0;
        int real_idx = g_fm_visible[row];
        if(row == g_last_row && now - g_last_row_time < FM_DOUBLE_CLICK_MS){
            g_last_row = -1;
            if(fm_isup(real_idx)) fm_nav_up();
            else if(fm_isdir(real_idx)) fm_nav_enter(g_fm_names[real_idx]);
            else { wm_launch_app(5); editor_open_file_in(g_fm_names[real_idx], g_fm_dir); }
        } else {
            g_fm_sel = row; g_fm_confirm=0; g_last_row=row; g_last_row_time=now;
        }
        return 1;
    } else {
        // 图标视图命中
        int icon_sz = FM_ICON_SIZE; if(icon_sz < 32) icon_sz = 32;
        int gap = FM_ICON_GAP; if(gap < 8) gap = 8;
        int cell_w = icon_sz + gap;
        int cell_h = icon_sz + gap + 20;
        int cols = (g_fm_listW + gap) / cell_w; if(cols < 1) cols = 1;
        int c = (mx - g_fm_listX) / cell_w;
        int r = (my - g_fm_list0) / cell_h;
        int vi = (g_fm_top + r) * cols + c;
        if(vi < 0 || vi >= g_fm_visible_n) return 0;
        int real_idx = g_fm_visible[vi];
        if(vi == g_last_row && now - g_last_row_time < FM_DOUBLE_CLICK_MS){
            g_last_row = -1;
            if(fm_isup(real_idx)) fm_nav_up();
            else if(fm_isdir(real_idx)) fm_nav_enter(g_fm_names[real_idx]);
            else { wm_launch_app(5); editor_open_file_in(g_fm_names[real_idx], g_fm_dir); }
        } else {
            g_fm_sel = vi; g_fm_confirm=0; g_last_row=vi; g_last_row_time=now;
        }
        return 1;
    }
}

// ==================== 模块 14: 状态栏 ====================
static void fm_statusbar_draw(int x, int y, int w){
    uint8_t title=theme_get_color_idx(COLOR_BG_TITLE), soft=theme_get_color_idx(COLOR_FG_SOFT);
    int fh=theme_get_font_h(FONT_TOKEN_BODY);
    gfx_fill_idx(x, y, x+w-1, y+FM_FOOT_H-1, title);
    char status[80]; char* sp=status;
    sp=app_uint(sp, (unsigned)g_fm_visible_n);
    sp=app_str(sp, " 项 · Enter 打开 · F2 改名 · Del 删除 · F5 刷新");
    *sp=0;
    cjk_ui_text_ellipsis(x+8, y+(FM_FOOT_H-fh)/2, g_fm_msg[0]?g_fm_msg:status, w-16, soft, title);
}

// ==================== 模块 13: 右键菜单 ====================
static void fm_ctxmenu_build(int mx, int my){
    g_fm_ctx_n = 0;
    g_fm_ctx_file = -1;

    int row = -1;
    if(g_fm_view == 0){
        row = (my - g_fm_list0) / FM_ROW_H + g_fm_top;
    } else {
        int icon_sz = FM_ICON_SIZE; if(icon_sz < 32) icon_sz = 32;
        int gap = FM_ICON_GAP; if(gap < 8) gap = 8;
        int cell_w = icon_sz + gap;
        int cell_h = icon_sz + gap + 20;
        int cols = (g_fm_listW + gap) / cell_w; if(cols < 1) cols = 1;
        int c = (mx - g_fm_listX) / cell_w;
        int r = (my - g_fm_list0) / cell_h;
        row = (g_fm_top + r) * cols + c;
    }

    int on_file = (mx >= g_fm_listX && mx < g_fm_listX + g_fm_listW &&
                   my >= g_fm_list0 && my < g_fm_list0 + g_fm_listH &&
                   row >= 0 && row < g_fm_visible_n);

    if(on_file){
        int real_idx = g_fm_visible[row];
        g_fm_sel = row;
        g_fm_ctx_file = real_idx;
        if(fm_isup(real_idx)){
            g_fm_ctx_act[g_fm_ctx_n++] = 1;  // 进入上级
        } else if(fm_isdir(real_idx)){
            g_fm_ctx_act[g_fm_ctx_n++] = 1;  // 进入
            g_fm_ctx_act[g_fm_ctx_n++] = 2;  // 改名
            g_fm_ctx_act[g_fm_ctx_n++] = 3;  // 删除
            g_fm_ctx_act[g_fm_ctx_n++] = 8;  // 复制
            g_fm_ctx_act[g_fm_ctx_n++] = 9;  // 移动
            g_fm_ctx_act[g_fm_ctx_n++] = 6;  // 新建文件夹
        } else {
            g_fm_ctx_act[g_fm_ctx_n++] = 1;  // 打开
            g_fm_ctx_act[g_fm_ctx_n++] = 2;  // 改名
            g_fm_ctx_act[g_fm_ctx_n++] = 3;  // 删除
            g_fm_ctx_act[g_fm_ctx_n++] = 8;  // 复制
            g_fm_ctx_act[g_fm_ctx_n++] = 9;  // 移动
            g_fm_ctx_act[g_fm_ctx_n++] = 4;  // 新建文件
        }
        g_fm_ctx_act[g_fm_ctx_n++] = 5;  // 刷新
    } else {
        if(g_fm_depth > 0) g_fm_ctx_act[g_fm_ctx_n++] = 7;  // 上级
        g_fm_ctx_act[g_fm_ctx_n++] = 4;  // 新建文件
        g_fm_ctx_act[g_fm_ctx_n++] = 6;  // 新建文件夹
        if(fm_clip_has_data()) g_fm_ctx_act[g_fm_ctx_n++] = 10;  // 粘贴
        g_fm_ctx_act[g_fm_ctx_n++] = 5;  // 刷新
    }
    g_fm_ctx_x = mx; g_fm_ctx_y = my; g_fm_ctx = 1;
}

static void fm_ctxmenu_rect(int*x,int*y,int*w,int*h){
    *w=160; if(*w>g_fm_w) *w=g_fm_w; *h=g_fm_ctx_n*24+8;
    *x=g_fm_ctx_x; *y=g_fm_ctx_y;
    if(*x+*w>g_fm_x+g_fm_w) *x=g_fm_x+g_fm_w-*w;
    if(*y+*h>g_fm_y+g_fm_h) *y=g_fm_y+g_fm_h-*h;
    if(*x<g_fm_x) *x=g_fm_x; if(*y<g_fm_y) *y=g_fm_y;
}

static void fm_ctxmenu_draw(void){
    if(!g_fm_ctx) return;
    uint8_t title=theme_get_color_idx(COLOR_BG_TITLE), fg=theme_get_color_idx(COLOR_FG);
    int fh=theme_get_font_h(FONT_TOKEN_BODY);
    int px,py,mw,mh; fm_ctxmenu_rect(&px,&py,&mw,&mh);
    fill_round(px,py,px+mw-1,py+mh-1,6,title);
    const char*labels[]={"","打开","重命名","删除","新建文件","刷新","新建文件夹","上级目录","复制","移动","粘贴"};
    for(int i=0;i<g_fm_ctx_n;i++)
        cjk_ui_text_ellipsis(px+10,py+4+i*24+(24-fh)/2,labels[g_fm_ctx_act[i]],mw-20,fg,title);
}

static void fm_ctxmenu_exec(int act){
    int real_idx = (g_fm_sel >= 0 && g_fm_sel < g_fm_visible_n) ? g_fm_visible[g_fm_sel] : -1;
    switch(act){
        case 1:  // 打开/进入
            if(real_idx >= 0 && real_idx < g_fm_n){
                if(fm_isup(real_idx)) fm_nav_up();
                else if(fm_isdir(real_idx)) fm_nav_enter(g_fm_names[real_idx]);
                else { wm_launch_app(5); editor_open_file_in(g_fm_names[real_idx], g_fm_dir); }
            }
            break;
        case 2:  // 改名
            if(real_idx >= 0 && real_idx < g_fm_n && !fm_isup(real_idx)){
                g_fm_mode=1; g_fm_op=0;
                int i=0; while(g_fm_names[real_idx][i] && i<FS_NAME_SZ-1){ g_fm_input[i]=g_fm_names[real_idx][i]; i++; }
                g_fm_input[i]=0;
            }
            break;
        case 3:  // 删除
            if(real_idx >= 0 && real_idx < g_fm_n && !fm_isup(real_idx)){
                fm_op_delete(g_fm_dir, g_fm_names[real_idx], fm_isdir(real_idx));
            }
            break;
        case 4:  // 新建文件
            g_fm_mode=1; g_fm_op=1; g_fm_input[0]=0;
            break;
        case 5:  // 刷新
            fm_refresh(); g_fm_msg[0]=0;
            break;
        case 6:  // 新建文件夹
            g_fm_mode=1; g_fm_op=2; g_fm_input[0]=0;
            break;
        case 7:  // 上级
            fm_nav_up();
            break;
        case 8:  // 复制
            if(real_idx >= 0 && real_idx < g_fm_n && !fm_isup(real_idx)){
                fm_clip_set(g_fm_dir, g_fm_names[real_idx], 0);
                set_msg("已复制");
            }
            break;
        case 9:  // 移动
            if(real_idx >= 0 && real_idx < g_fm_n && !fm_isup(real_idx)){
                fm_clip_set(g_fm_dir, g_fm_names[real_idx], 1);
                set_msg("已剪切");
            }
            break;
        case 10: // 粘贴
            fm_op_paste(g_fm_dir);
            break;
    }
    g_fm_ctx = 0;
}

// ==================== 公共 API ====================
void filemgr_open(void){
    g_fm_dir = LBA_FS_DIR; g_fm_depth = 0;
    g_fm_msg[0]=0; g_fm_mode=0; g_fm_sel=0; g_fm_top=0;
    g_fm_view = 0;
    g_fm_search[0]=0; g_fm_search_focused=0;
    g_fm_visible_n=0;
    fm_clip_clear();
    fm_sidebar_init();
    fm_sidebar_resolve();
    fm_refresh();
}

void filemgr_draw(int x,int y,int w,int h){
    g_fm_x=x; g_fm_y=y; g_fm_w=w; g_fm_h=h;
    uint8_t panel=theme_get_color_idx(COLOR_BG_PANEL), fg=theme_get_color_idx(COLOR_FG);
    int fh=theme_get_font_h(FONT_TOKEN_BODY);
    int side = fm_sidebar_w(w);

    // 主背景
    gfx_fill_idx(x, y, x+w-1, y+h-1, panel);

    // 工具栏
    fm_toolbar_draw(x, y, w);

    // 侧边栏
    int side_y = y + FM_HDR_H;
    int side_h = h - FM_HDR_H - FM_FOOT_H;
    fm_sidebar_draw(x, side_y, side, side_h);

    // 主内容区
    int cx = x + side;
    int cy = y + FM_HDR_H;
    int cw = w - side;
    int ch = h - FM_HDR_H - FM_FOOT_H;
    fm_content_draw(cx, cy, cw, ch);

    // 状态栏
    fm_statusbar_draw(x, y+h-FM_FOOT_H, w);

    // 模态输入框叠加层
    if(g_fm_mode){
        int dw=w-24, dh=100, bx=x+12, by=y+(h-dh)/2;
        control_t dialog; control_init(&dialog, CTRL_DIALOG, 0, bx, by, dw, dh, 0); control_draw(&dialog);
        cjk_ui_text(bx+12, by+8, g_fm_op==0?"重命名":g_fm_op==1?"新建文件":"新建文件夹", fg, panel);
        control_t input; control_init(&input, CTRL_TEXTBOX, 1, bx+12, by+32, dw-24, 28, g_fm_input); control_set_state(&input, CTRL_STATE_FOCUSED); control_draw(&input);
        cjk_ui_text_ellipsis(bx+12, by+70, "Enter 确定 · Esc 取消", dw-24, theme_get_color_idx(COLOR_FG_SOFT), panel);
    }

    // 右键菜单叠加层
    fm_ctxmenu_draw();
}

int filemgr_key(int k){
    // 模态输入模式
    if(g_fm_mode==1){
        if(k==27){ g_fm_mode=0; g_fm_msg[0]=0; return 1; }
        if(k=='\r'){
            g_fm_input[FS_NAME_SZ-1]=0;
            if(g_fm_input[0]){
                if(g_fm_op==0){
                    int real_idx = (g_fm_sel>=0 && g_fm_sel<g_fm_visible_n) ? g_fm_visible[g_fm_sel] : -1;
                    if(real_idx >= 0) fm_op_rename(g_fm_dir, g_fm_names[real_idx], g_fm_input);
                } else if(g_fm_op==1){
                    fm_op_newfile(g_fm_dir, g_fm_input);
                } else {
                    fm_op_newdir(g_fm_dir, g_fm_input);
                }
            }
            g_fm_mode=0; return 1;
        }
        if(k=='\b'){ int l=fm_strlen(g_fm_input); if(l>0) g_fm_input[l-1]=0; return 1; }
        if(k>=32 && k<=126 && fm_strlen(g_fm_input)<FS_NAME_SZ-1){
            int l=fm_strlen(g_fm_input); g_fm_input[l]=(char)k; g_fm_input[l+1]=0; return 1;
        }
        return 1;
    }

    // 搜索框聚焦态: 键盘事件路由到搜索框
    if(g_fm_search_focused){
        if(k==27){ g_fm_search[0]=0; g_fm_search_focused=0; fm_search_filter(); return 1; }
        if(k=='\r'){ g_fm_search_focused=0; return 1; }
        if(k=='\b'){ int l=fm_strlen(g_fm_search); if(l>0){ g_fm_search[l-1]=0; fm_search_filter(); } return 1; }
        if(k>=32 && k<=126 && fm_strlen(g_fm_search)<FS_NAME_SZ-1){
            int l=fm_strlen(g_fm_search); g_fm_search[l]=(char)k; g_fm_search[l+1]=0; fm_search_filter(); return 1;
        }
        if(k==KEY_UP || k==KEY_DOWN || k==KEY_HOME || k==KEY_END) g_fm_search_focused=0;
        else return 1;
    }

    // 常规模式快捷键
    if(k=='u'||k=='U'){ g_fm_confirm=0; fm_nav_up(); return 1; }
    if(k==KEY_WHEEL_UP || k==KEY_UP || k=='w'||k=='W'){ g_fm_confirm=0; if(g_fm_sel>0)g_fm_sel--; }
    else if(k==KEY_WHEEL_DOWN || k==KEY_DOWN || k=='s'||k=='S'){ g_fm_confirm=0; if(g_fm_sel<g_fm_visible_n-1)g_fm_sel++; }
    else if(k==KEY_HOME){ g_fm_confirm=0; g_fm_sel=0; }
    else if(k==KEY_END){ g_fm_confirm=0; g_fm_sel=g_fm_visible_n-1; }
    else if(k=='\b'){ g_fm_confirm=0; fm_nav_up(); }
    else if(k=='\r' || k=='o'||k=='O'){
        if(g_fm_visible_n>0 && g_fm_sel>=0 && g_fm_sel<g_fm_visible_n){
            int real_idx = g_fm_visible[g_fm_sel];
            if(fm_isup(real_idx)) fm_nav_up();
            else if(fm_isdir(real_idx)) fm_nav_enter(g_fm_names[real_idx]);
            else { wm_launch_app(5); editor_open_file_in(g_fm_names[real_idx], g_fm_dir); }
        }
    }
    else if(k==KEY_DEL || k=='d'||k=='D'){
        if(g_fm_visible_n>0 && g_fm_sel>=0 && g_fm_sel<g_fm_visible_n){
            int real_idx = g_fm_visible[g_fm_sel];
            if(!fm_isup(real_idx)){
                if(!g_fm_confirm){ g_fm_confirm=1; g_fm_delidx=g_fm_sel; set_msg("再次按 Del 删除"); }
                else if(g_fm_sel==g_fm_delidx){
                    fm_op_delete(g_fm_dir, g_fm_names[real_idx], fm_isdir(real_idx));
                } else { g_fm_confirm=0; }
            }
        }
    }
    else if(k=='n'||k=='N'){ g_fm_mode=1; g_fm_op=1; g_fm_input[0]=0; }
    else if(k=='b'||k=='B'){ g_fm_mode=1; g_fm_op=2; g_fm_input[0]=0; }
    else if(k==KEY_F2 || k=='m'||k=='M'){
        if(g_fm_visible_n>0 && g_fm_sel>=0 && g_fm_sel<g_fm_visible_n){
            int real_idx = g_fm_visible[g_fm_sel];
            if(!fm_isup(real_idx)){
                g_fm_mode=1; g_fm_op=0;
                int i=0; while(g_fm_names[real_idx][i] && i<FS_NAME_SZ-1){ g_fm_input[i]=g_fm_names[real_idx][i]; i++; }
                g_fm_input[i]=0;
            }
        }
    }
    else if(k=='r'||k=='R'||k==KEY_F5 || k=='f'||k=='F'){ fm_refresh(); g_fm_msg[0]=0; }
    else if((k=='c'||k=='C') && (kb_mods()&KB_MOD_CTRL)){
        if(g_fm_visible_n>0 && g_fm_sel>=0 && g_fm_sel<g_fm_visible_n){
            int real_idx = g_fm_visible[g_fm_sel];
            if(!fm_isup(real_idx)){ fm_clip_set(g_fm_dir, g_fm_names[real_idx], 0); set_msg("已复制"); }
        }
    }
    else if((k=='x'||k=='X') && (kb_mods()&KB_MOD_CTRL)){
        if(g_fm_visible_n>0 && g_fm_sel>=0 && g_fm_sel<g_fm_visible_n){
            int real_idx = g_fm_visible[g_fm_sel];
            if(!fm_isup(real_idx)){ fm_clip_set(g_fm_dir, g_fm_names[real_idx], 1); set_msg("已剪切"); }
        }
    }
    else if((k=='v'||k=='V') && (kb_mods()&KB_MOD_CTRL)){
        fm_op_paste(g_fm_dir);
    }
    else if(k=='v'||k=='V'){ g_fm_view ^= 1; }
    return 1;
}

void filemgr_close_ctx(void){ g_fm_ctx=0; }

int filemgr_on_rmouse(int mx,int my){
    fm_ctxmenu_build(mx, my);
    return 1;
}

int filemgr_on_mouse(int mx,int my,int ldown){
    if(g_fm_mode) return 1;
    if(g_fm_ctx){
        int mx0,my0,mw,mh; fm_ctxmenu_rect(&mx0,&my0,&mw,&mh);
        if(mx>=mx0&&mx<mx0+mw&&my>=my0+4&&my<my0+mh-4){
            int it=(my-my0-4)/24;
            if(it>=0&&it<g_fm_ctx_n){ fm_ctxmenu_exec(g_fm_ctx_act[it]); return 1; }
        }
        g_fm_ctx=0; return 1;
    }
    if(ldown!=1) return 0;

    // 工具栏命中
    if(fm_toolbar_hit(mx, my, ldown)) return 1;
    // 侧边栏命中
    if(fm_sidebar_hit(mx, my)) return 1;
    // 主内容区命中
    if(fm_content_hit(mx, my, ldown)) return 1;

    // 点击空白处取消搜索聚焦
    g_fm_search_focused = 0;
    return 0;
}
