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
#include "vscode.h"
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

// ---- Windows/macOS 观感助手: 混色 (LFB 真彩; 8bpp 回退到给定调色板索引) ----
static void mix_rgb(int base_tok,int over_tok,int pct,uint8_t* R,uint8_t* G,uint8_t* B){
    uint8_t br,bg,bb,or_,og,ob;
    gfx_idx_rgb(theme_get_color_idx((color_token_t)base_tok),&br,&bg,&bb);
    gfx_idx_rgb(theme_get_color_idx((color_token_t)over_tok),&or_,&og,&ob);
    *R=(uint8_t)((br*(100-pct)+or_*pct)/100);
    *G=(uint8_t)((bg*(100-pct)+og*pct)/100);
    *B=(uint8_t)((bb*(100-pct)+ob*pct)/100);
}
// 斑马纹/悬停底色: 面板色与前景色按 pct 混合, 得到极轻的层次而不换主题
static void fill_tone(int x0,int y0,int x1,int y1,int base_tok,int over_tok,int pct,uint8_t fb){
    if(x1<x0||y1<y0) return;
    if(gfx_is_lfb()){ uint8_t R,G,B; mix_rgb(base_tok,over_tok,pct,&R,&G,&B); gfx_fill_rgb(x0,y0,x1,y1,R,G,B); }
    else gfx_fill_idx(x0,y0,x1,y1,fb);
}
static void fill_round_tone(int x0,int y0,int x1,int y1,int rad,int base_tok,int over_tok,int pct,uint8_t fb){
    if(x1<x0||y1<y0) return;
    if(gfx_is_lfb()){ uint8_t R,G,B; mix_rgb(base_tok,over_tok,pct,&R,&G,&B); gfx_fill_round_rgb_aa(x0,y0,x1,y1,rad,R,G,B); }
    else gfx_fill_round_idx(x0,y0,x1,y1,rad,fb);
}
static void line_rgb(int x0,int y0,int x1,int y1,uint8_t c){
    uint8_t R,G,B; gfx_idx_rgb(c,&R,&G,&B);
    gfx_line_aa(x0,y0,x1,y1,R,G,B);
}
// macOS 风格细箭头 (返回/前进/展开)
static void chevron(int cx,int cy,int s,int dir,uint8_t c){
    if(dir<0){ line_rgb(cx+s,cy-s,cx-s,cy,c); line_rgb(cx-s,cy,cx+s,cy+s,c); }
    else if(dir>0){ line_rgb(cx-s,cy-s,cx+s,cy,c); line_rgb(cx+s,cy,cx-s,cy+s,c); }
    else { line_rgb(cx-s,cy-s,cx,cy+s,c); line_rgb(cx,cy+s,cx+s,cy-s,c); }
}
// 单色扁平文件夹 / 磁盘字形 (侧栏与列表共用, 不依赖图标资源)
static void glyph_folder(int x,int y,int s,uint8_t c){
    if(s<6) s=6;
    fill_round(x,y+s/5,x+s/2,y+s/3,2,c);            // 背板页签
    fill_round(x,y+s/4,x+s-1,y+s-1,2,c);            // 主体
}
static void glyph_disk(int x,int y,int s,uint8_t c,uint8_t bg){
    if(s<6) s=6;
    fill_round(x,y,x+s-1,y+s-1,3,c);
    fill_round(x+s/2-2,y+s/4,x+s/2+2,y+s/2,1,bg);   // 主轴
    fill_round(x+s/4,y+s/4*3,x+s-1-s/4,y+s/4*3+1,1,bg); // 读头
}
// 圆弧刷新字形 (8 段折线近似, 留右上缺口更像"刷新")
static void glyph_refresh(int cx,int cy,int r,uint8_t c){
    static const signed char p[9][2]={{0,-4},{3,-3},{4,0},{3,3},{0,4},{-3,3},{-4,0},{-3,-3},{0,-4}};
    for(int i=1;i<8;i++){
        int x0=cx+p[i][0]*r/4,   y0=cy+p[i][1]*r/4;
        int x1=cx+p[i+1][0]*r/4, y1=cy+p[i+1][1]*r/4;
        line_rgb(x0,y0,x1,y1,c);
    }
    line_rgb(cx+p[1][0]*r/4, cy+p[1][1]*r/4, cx+r, cy-r/2, c);   // 缺口处箭头
    line_rgb(cx+r, cy-r/2, cx+r/2, cy-r, c);
}
// 列表 / 网格 视图切换字形
static void glyph_list(int cx,int cy,int s,uint8_t c){
    for(int i=-1;i<=1;i++) fill_round(cx-s/2, cy+i*s/3, cx+s/2, cy+i*s/3+1, 0, c);
}
static void glyph_grid(int cx,int cy,int s,uint8_t c){
    int q=s/3;
    fill_round(cx-s/2, cy-s/2, cx-s/2+q, cy-s/2+q, 1, c);
    fill_round(cx+s/2-q, cy-s/2, cx+s/2, cy-s/2+q, 1, c);
    fill_round(cx-s/2, cy+s/2-q, cx-s/2+q, cy+s/2, 1, c);
    fill_round(cx+s/2-q, cy+s/2-q, cx+s/2, cy+s/2, 1, c);
}
// 放大镜字形 (搜索框)
static void glyph_search(int cx,int cy,int r,uint8_t c){
    // 用 8 段折线画圆环 + 右下把手
    static const signed char p[9][2]={{0,-4},{3,-3},{4,0},{3,3},{0,4},{-3,3},{-4,0},{-3,-3},{0,-4}};
    for(int i=0;i<8;i++){
        int x0=cx+p[i][0]*r/4,   y0=cy+p[i][1]*r/4;
        int x1=cx+p[i+1][0]*r/4, y1=cy+p[i+1][1]*r/4;
        line_rgb(x0,y0,x1,y1,c);
    }
    line_rgb(cx+r/2+r/3, cy+r/2+r/3, cx+r, cy+r, c);
}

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
static int g_fm_ref_x,  g_fm_ref_w;              // 刷新按钮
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
    int s = p * 14;              // 基准: p=8 时约 112px
    int maxs = w / 4;            // 上限: 不超过窗口 1/4 (资源管理器/访达的导航窗格比例)
    if(maxs < 140) maxs = 140;
    if(s > maxs) s = maxs;
    if(s > w - 260) s = w - 260; // 内容区保底 260px, 否则名称/大小/类型列会被挤掉
    if(s < 120) s = 120;
    return s;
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
    if(m < 0){ set_msg("读取目录失败"); m = 0; }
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
    wm_launch_app(5); vscode_open_file_in(name, dir);
    return 0;
}

static int fm_op_newdir(uint32_t dir, const char* name){
    if(!name[0]){ set_msg("名称不能为空"); return -1; }
    int rc = fs_mkdir(dir, name);
    set_msg(rc==0?"已新建文件夹":(rc==-1?"重名":"数据区满"));
    if(rc==0) fm_refresh();
    return rc;
}

static int fm_op_paste(uint32_t target_dir){
    if(!g_fm_clip_valid){ set_msg("剪贴板为空"); return -1; }
    int rc = fs_copy_in(g_fm_clip_dir, g_fm_clip_name, target_dir, g_fm_clip_name);
    if(rc < 0){
        set_msg(rc == -1 ? "源文件不存在或不是文件" :
                rc == -3 ? "目标已存在或目录已满" :
                rc == -4 ? "数据区已满" : "复制失败，源文件已保留");
        return rc;
    }
    if(g_fm_clip_is_move){
        if(fs_remove_in(g_fm_clip_dir, g_fm_clip_name) != 0){
            set_msg("已复制，但删除源文件失败");
            fm_refresh();
            return -1;
        }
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
    uint8_t panel=theme_get_color_idx(COLOR_BG_PANEL);
    uint8_t fg=theme_get_color_idx(COLOR_FG), soft=theme_get_color_idx(COLOR_FG_SOFT);
    uint8_t accent=theme_get_color_idx(COLOR_ACCENT), border=theme_get_color_idx(COLOR_BORDER);
    uint8_t field=theme_get_color_idx(COLOR_FIELD), disabled=theme_get_color_idx(COLOR_DISABLED);
    uint8_t hover=theme_get_color_idx(COLOR_HOVER);
    int fh=theme_get_font_h(FONT_TOKEN_BODY);
    int rad=theme_get_radius(RADIUS_CTRL_T);
    int pad=theme_get_padding(PADDING_MD); if(pad<8) pad=8;

    // 侧栏底色: 相对内容区轻微分层 (Finder/Explorer 均有侧栏层次), 文字用 over 版不铺底
    fill_tone(x, y, x+w-1, y+h-1, COLOR_BG_PANEL, COLOR_FG, 7, field);
    fill_tone(x+w-1, y, x+w-1, y+h-1, COLOR_BG_PANEL, COLOR_FG, 20, border);   // 右侧分隔线

    int row_h = FM_ROW_H; if(row_h < 22) row_h = 22;
    g_fm_sidebar_entry_h = row_h;
    int gx = x + pad + 2;                 // 字形列
    int tx = gx + 12 + 8;                 // 文本列
    int yy = y + pad;

    // ---- 分组标题 ----
    cjk_ui_text_over(x + pad, yy, "收藏位置", soft);
    yy += fh + 8;

    int fav_count = 4;  // 桌面/文档/下载/根目录
    for(int i=0; i<fav_count && i<g_fm_sidebar_n; i++){
        fm_sidebar_entry_t* e = &g_fm_sidebar_entries[i];
        g_fm_sidebar_entry_y[i] = yy;
        int is_cur = (e->valid && e->dir_lba == g_fm_dir);
        uint8_t col = e->valid ? (is_cur ? accent : fg) : disabled;
        if(is_cur){
            fill_round_tone(x+4, yy, x+w-5, yy+row_h-1, rad, COLOR_BG_PANEL, COLOR_ACCENT, 26, hover);
            fill_round(x+4, yy+row_h/4, x+5, yy+row_h-1-row_h/4, 1, accent);   // 左侧强调条
        }
        glyph_folder(gx, yy+(row_h-12)/2, 12, col);
        cjk_ui_text_ellipsis_over(tx, yy+(row_h-fh)/2, e->label, x+w-6-tx, col);
        yy += row_h;
    }

    yy += pad;
    cjk_ui_text_over(x + pad, yy, "此电脑", soft);
    yy += fh + 8;

    for(int i=fav_count; i<g_fm_sidebar_n; i++){
        fm_sidebar_entry_t* e = &g_fm_sidebar_entries[i];
        g_fm_sidebar_entry_y[i] = yy;
        int is_cur = (e->valid && e->dir_lba == g_fm_dir);
        if(is_cur){
            fill_round_tone(x+4, yy, x+w-5, yy+row_h-1, rad, COLOR_BG_PANEL, COLOR_ACCENT, 26, hover);
            fill_round(x+4, yy+row_h/4, x+5, yy+row_h-1-row_h/4, 1, accent);
        }
        glyph_disk(gx, yy+(row_h-12)/2, 12, soft, field);
        // 容量标签: 用真实字宽定位并给主名预留空间 (旧代码按 8px/字符估算 -> 高清下被截断)
        char cap[32]; char* sp=cap; sp=app_gb(sp, ata_total_sectors()); *sp=0;
        int capw = cjk_ui_text_w(cap);
        int namew = x + w - 8 - capw - 8 - tx;
        if(namew < 24) namew = 24;
        cjk_ui_text_ellipsis_over(tx, yy+(row_h-fh)/2, e->label, namew, fg);
        cjk_ui_text_ellipsis_over(x + w - 8 - capw, yy+(row_h-fh)/2, cap, capw, soft);
        yy += row_h;
    }
    (void)panel;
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
        // 注意: "…" 在内置字体中无字形 (非 CJK 且 >=128 -> 渲染为 '?'), 统一用 ".."
        int tw = g_fm_crumb_omit[i] ? cjk_ui_text_w("..") : widths[i];
        g_crumb_w[i] = tw;
        cx += tw + FM_CRUMB_SEP;
    }
}

static void fm_toolbar_draw(int x, int y, int w){
    uint8_t title=theme_get_color_idx(COLOR_BG_TITLE), field=theme_get_color_idx(COLOR_FIELD);
    uint8_t fg=theme_get_color_idx(COLOR_FG), soft=theme_get_color_idx(COLOR_FG_SOFT);
    uint8_t border=theme_get_color_idx(COLOR_BORDER), disabled=theme_get_color_idx(COLOR_DISABLED);
    uint8_t accent=theme_get_color_idx(COLOR_ACCENT);
    int fh=theme_get_font_h(FONT_TOKEN_BODY);
    int rad=theme_get_radius(RADIUS_CTRL_T);

    gfx_fill_idx(x, y, x+w-1, y+FM_HDR_H-1, title);

    // 方形图标按钮尺寸 (跟随标题高, 并夹在合理范围)
    int bs = FM_HDR_H - 14; if(bs<20) bs=20; if(bs>30) bs=30;
    int by = y + (FM_HDR_H - bs)/2;

    // ---- 左簇: 后退 / 刷新 图标按钮 (macOS 风格: 无边框 + 悬停底色) ----
    g_fm_back_x = x + 8;               g_fm_back_w = bs;
    g_fm_ref_x  = g_fm_back_x + bs + 4; g_fm_ref_w  = bs;
    chevron(g_fm_back_x + bs/2, by + bs/2, bs/4, -1, g_fm_depth>0 ? fg : disabled);
    glyph_refresh(g_fm_ref_x + bs/2, by + bs/2, bs/3, soft);

    // ---- 右簇: 视图切换 (分段控件) + 搜索框 ----
    int search_w = (w >= 620) ? 170 : 120;
    int view_w   = bs * 2;
    g_fm_search_w = search_w;
    g_fm_search_x = x + w - search_w - 10;
    g_fm_view_w = view_w;
    g_fm_view_x = g_fm_search_x - view_w - 8;
    if(g_fm_view_x < g_fm_back_x + bs*2 + 16) g_fm_view_x = g_fm_back_x + bs*2 + 16;

    // ---- 中: 地址栏 (圆角 field + 面包屑 + ">" 分隔) ----
    int addr_x = g_fm_back_x + bs*2 + 4 + 10;
    int addr_w = g_fm_view_x - addr_x - 10;
    if(addr_w < 90) addr_w = 90;
    fill_round(addr_x, by, addr_x+addr_w-1, by+bs-1, rad, field);
    rect_round(addr_x, by, addr_x+addr_w-1, by+bs-1, rad, border);   // 地址栏描边 (资源管理器观感)
    glyph_folder(addr_x+7, by+(bs-11)/2, 12, accent);
    {
        int tx = addr_x + 7 + 12 + 7;
        int tw = addr_x + addr_w - 8 - tx;
        if(tw < 24) tw = 24;
        fm_crumb_layout(tx, tw);
        int ty = y + (FM_HDR_H - fh)/2;
        for(int i=0; i<=g_fm_depth; i++){
            int last = (i == g_fm_depth);
            const char* label = i ? g_fm_path[i-1] : "FSOS";
            if(g_fm_crumb_omit[i]){
                cjk_ui_text_ellipsis(g_crumb_x[i], ty, "..", g_crumb_w[i], soft, field);
            } else {
                // 末级目录用主前景色, 祖先用柔和色 (Windows 11 地址栏层次)
                cjk_ui_text_ellipsis(g_crumb_x[i], ty, label, g_crumb_w[i], last?fg:soft, field);
            }
            if(!last){
                int sx = g_crumb_x[i] + g_crumb_w[i] + FM_CRUMB_SEP/2 - 3;
                chevron(sx, ty + fh/2, 4, 1, soft);
            }
        }
    }

    // ---- 视图切换: 分段控件, 选中半段用强调柔色填充 ----
    {
        int vy = by, vh = bs;
        fill_round(g_fm_view_x, vy, g_fm_view_x+view_w-1, vy+vh-1, rad, field);
        int half = (view_w - 4) / 2;
        if(g_fm_view == 0) fill_round_tone(g_fm_view_x+2, vy+2, g_fm_view_x+2+half-1, vy+vh-3, rad, COLOR_FIELD, COLOR_ACCENT, 45, accent);
        else               fill_round_tone(g_fm_view_x+view_w-2-half, vy+2, g_fm_view_x+view_w-3, vy+vh-3, rad, COLOR_FIELD, COLOR_ACCENT, 45, accent);
        glyph_list(g_fm_view_x+2+half/2, vy+vh/2, 10, g_fm_view==0 ? fg : soft);
        glyph_grid(g_fm_view_x+view_w-2-half/2, vy+vh/2, 11, g_fm_view==1 ? fg : soft);
    }

    // ---- 搜索框 (放大镜 + 占位文本) ----
    {
        uint8_t search_bg = g_fm_search_focused ? theme_get_color_idx(COLOR_FIELD_FOCUS) : field;
        fill_round(g_fm_search_x, by, g_fm_search_x+g_fm_search_w-1, by+bs-1, rad, search_bg);
        glyph_search(g_fm_search_x+8+5, by+bs/2, 8, soft);
        int tx = g_fm_search_x + 8 + 12 + 6;
        int tw = g_fm_search_x + g_fm_search_w - 8 - tx;
        if(tw < 20) tw = 20;
        int ty = y + (FM_HDR_H - fh)/2;
        if(g_fm_search[0]) cjk_ui_text_ellipsis(tx, ty, g_fm_search, tw, fg, search_bg);
        else if(!g_fm_search_focused) cjk_ui_text_ellipsis(tx, ty, "搜索", tw, soft, search_bg);
        if(g_fm_search_focused){
            int cx = tx + cjk_ui_text_w(g_fm_search);
            gfx_fill_idx(cx, by+5, cx+1, by+bs-6, fg);
        }
    }

    // ---- 工具栏底部分隔线 (与内容区拉开层次) ----
    fill_tone(x, y+FM_HDR_H-1, x+w-1, y+FM_HDR_H-1, COLOR_BG_TITLE, COLOR_FG, 14, border);
}

static int fm_toolbar_hit(int mx, int my, int ldown){
    if(my < g_fm_y || my >= g_fm_y + FM_HDR_H) return 0;
    if(ldown != 1) return 1;

    // 后退按钮
    if(mx >= g_fm_back_x && mx < g_fm_back_x + g_fm_back_w){
        if(g_fm_depth > 0) fm_nav_up();
        return 1;
    }
    // 刷新按钮
    if(mx >= g_fm_ref_x && mx < g_fm_ref_x + g_fm_ref_w){
        fm_refresh();
        set_msg("已刷新");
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
    uint8_t accent=theme_get_color_idx(COLOR_ACCENT), border=theme_get_color_idx(COLOR_BORDER);
    int fh=theme_get_font_h(FONT_TOKEN_BODY);
    (void)panel; (void)hover;

    // ---- 列布局 (Windows 资源管理器详情视图: 名称 | 大小 | 类型) ----
    int hdr_h = fh + 12; if(hdr_h < 26) hdr_h = 26;
    int col_type_w = (w >= 340) ? 96 : 0;
    int col_size_w = (w >= 240) ? 92 : 0;
    int sb_w = 0;   // 滚动条占位 (需要时才保留)
    long total_h = (long)g_fm_visible_n * FM_ROW_H;
    if(total_h > (long)(h - hdr_h - 4)) sb_w = 8;
    int area_r = x + w - 4 - sb_w;
    int size_r  = area_r - col_type_w - 8;
    int name_x  = x + 4 + 20 + 6;
    int name_w  = size_r - col_size_w - 8 - name_x;
    if(name_w < 30) name_w = 30;

    // 列头: 淡底 + 列分隔 + 底边线
    fill_tone(x, y, x+w-1, y+hdr_h-1, COLOR_BG_PANEL, COLOR_FG, 6, field);
    cjk_ui_text_over(x+4+20+6, y+(hdr_h-fh)/2, "名称", soft);
    if(col_size_w){
        cjk_ui_text_ellipsis_over(size_r - col_size_w, y+(hdr_h-fh)/2, "大小", col_size_w, soft);
        fill_tone(size_r - col_size_w - 6, y+4, size_r - col_size_w - 6, y+hdr_h-5, COLOR_BG_PANEL, COLOR_FG, 16, border);
    }
    if(col_type_w){
        cjk_ui_text_over(size_r + 6, y+(hdr_h-fh)/2, "类型", soft);
        fill_tone(size_r - 2, y+4, size_r - 2, y+hdr_h-5, COLOR_BG_PANEL, COLOR_FG, 16, border);
    }
    fill_tone(x, y+hdr_h-1, x+w-1, y+hdr_h-1, COLOR_BG_PANEL, COLOR_FG, 20, border);

    g_fm_list0 = y + hdr_h;
    g_fm_listH = h - hdr_h;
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
        int sel = (vi == g_fm_sel);
        // 斑马纹 (隔行极轻底色) + 选中强调 (Windows 11: 淡强调底 + 左侧色条)
        if(sel){
            fill_tone(x+2, yy, x+w-3, yy+FM_ROW_H-1, COLOR_BG_PANEL, COLOR_ACCENT, 30, hover);
            fill_round(x+2, yy+2, x+4, yy+FM_ROW_H-3, 1, accent);
        } else if(vi & 1){
            fill_tone(x+2, yy, x+w-3, yy+FM_ROW_H-1, COLOR_BG_PANEL, COLOR_FG, 4, field);
        }
        int isz = FM_ROW_H - 12; if(isz < 14) isz = 14; if(isz > 20) isz = 20;
        draw_icon_big(fm_isdir(idx)?10:6, x+6, yy+(FM_ROW_H-isz)/2, isz);
        cjk_ui_text_ellipsis_over(name_x, yy+(FM_ROW_H-fh)/2, g_fm_names[idx], name_w, sel?fg:fg);
        // 大小列 (右对齐) + 类型列
        char size[24]; char typ[20]; char* sp;
        if(fm_isup(idx)){ sp=size; sp=app_str(sp,"-"); *sp=0; sp=typ; sp=app_str(sp,"上级目录"); *sp=0; }
        else if(fm_isdir(idx)){ sp=size; sp=app_str(sp,"-"); *sp=0; sp=typ; sp=app_str(sp,"文件夹"); *sp=0; }
        else {
            sp=size; sp=app_uint(sp, g_fm_size[idx]>0?(unsigned)g_fm_size[idx]:0); sp=app_str(sp," B"); *sp=0;
            const char* dot=0; const char* nm=g_fm_names[idx];
            for(const char* q=nm;*q;q++) if(*q=='.') dot=q;
            sp=typ;
            if(dot&&dot[1]){ const char* q=dot+1; int n=0; while(*q&&n<8){ *sp++=*q++; n++; } }
            else sp=app_str(sp,"文件");
            *sp=0;
        }
        if(col_size_w){
            int vw=cjk_ui_text_w(size);
            int vx=size_r-4-vw; if(vx<size_r-col_size_w) vx=size_r-col_size_w;
            cjk_ui_text_ellipsis_over(vx, yy+(FM_ROW_H-fh)/2, size, size_r-4-vx, soft);
        }
        if(col_type_w) cjk_ui_text_ellipsis_over(size_r+6, yy+(FM_ROW_H-fh)/2, typ, col_type_w-6, soft);
    }

    // ---- 滚动条 (仅有溢出时) ----
    if(sb_w){
        int track_x = x + w - 6, track_y = g_fm_list0 + 2, track_h = g_fm_listH - 4;
        if(track_h > 8){
            fill_tone(track_x, track_y, track_x+3, track_y+track_h-1, COLOR_BG_PANEL, COLOR_FG, 8, field);
            int thumb_h = (int)((long)track_h * (long)g_fm_listH / (total_h ? total_h : 1));
            if(thumb_h < 20) thumb_h = 20;
            if(thumb_h > track_h) thumb_h = track_h;
            int max_top = g_fm_visible_n - rows; if(max_top < 1) max_top = 1;
            int off = (int)((long)(track_h - thumb_h) * (g_fm_top < 0 ? 0 : g_fm_top) / max_top);
            fill_round(track_x, track_y+off, track_x+3, track_y+off+thumb_h-1, 1,
                       theme_get_color_idx(COLOR_FG_SOFT));
        }
    }

    if(!g_fm_visible_n && rows){
        const char* msg = g_fm_search[0] ? "无匹配结果" : "此文件夹为空";
        cjk_ui_text_over(x+10, g_fm_list0+10, msg, soft);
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
                // 与列表视图一致的选中强调 (淡强调底 + 圆角), 不用实心块以免像文本反白
                fill_round_tone(ix-4, iy-4, ix+icon_sz+3, iy+icon_sz+22, 6, COLOR_BG_PANEL, COLOR_ACCENT, 30, hover);
            }
            draw_icon_big(fm_isdir(idx)?10:6, ix, iy, icon_sz);
            cjk_ui_text_ellipsis_over(ix-4, iy+icon_sz+4, g_fm_names[idx], cell_w-4, fg);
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
            else { wm_launch_app(5); vscode_open_file_in(g_fm_names[real_idx], g_fm_dir); }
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
            else { wm_launch_app(5); vscode_open_file_in(g_fm_names[real_idx], g_fm_dir); }
        } else {
            g_fm_sel = vi; g_fm_confirm=0; g_last_row=vi; g_last_row_time=now;
        }
        return 1;
    }
}

// ==================== 模块 14: 状态栏 ====================
static void fm_statusbar_draw(int x, int y, int w){
    uint8_t title=theme_get_color_idx(COLOR_BG_TITLE), soft=theme_get_color_idx(COLOR_FG_SOFT);
    uint8_t fg=theme_get_color_idx(COLOR_FG), border=theme_get_color_idx(COLOR_BORDER);
    int fh=theme_get_font_h(FONT_TOKEN_BODY);
    int ty=y+(FM_FOOT_H-fh)/2;
    gfx_fill_idx(x, y, x+w-1, y+FM_FOOT_H-1, title);
    fill_tone(x, y, x+w-1, y, COLOR_BG_TITLE, COLOR_FG, 22, border);   // 上边线, 与内容区分层

    // 左: 项目数 (资源管理器风格)
    char left[48]; char* sp=left;
    sp=app_uint(sp,(unsigned)g_fm_visible_n);
    sp=app_str(sp, " 个项目");
    *sp=0;

    // 右: 选中项信息; 无选中时显示快捷键提示
    char right[144]; char* rp=right;
    int svi = g_fm_sel;
    if(g_fm_msg[0]) rp=app_str(rp, g_fm_msg);
    else if(svi>=0 && svi<g_fm_visible_n){
        int idx=g_fm_visible[svi];
        rp=app_str(rp,"已选 ");
        const char* nm=g_fm_names[idx];
        for(int i=0;i<30&&nm[i];i++) *rp++=nm[i];
        if(fm_isdir(idx)||fm_isup(idx)) rp=app_str(rp,"  文件夹");
        else { rp=app_str(rp,"  "); rp=app_uint(rp,(unsigned)(g_fm_size[idx]>0?g_fm_size[idx]:0)); rp=app_str(rp," B"); }
    } else {
        rp=app_str(rp,"Enter 打开  F2 改名  Del 删除  F5 刷新");
    }
    *rp=0;

    int lmax = w/2 - 14; if(lmax < 20) lmax = 20;
    cjk_ui_text_ellipsis(x+10, ty, left, lmax, soft, title);
    int rw=cjk_ui_text_w(right);
    int rx=x+w-10-rw;
    if(rx < x+w/2) rx=x+w/2;
    int rmax=x+w-10-rx; if(rmax < 20) { rx = x+w-30; rmax = 20; }
    cjk_ui_text_ellipsis(x+rx, ty, right, rmax, g_fm_msg[0]?fg:soft, title);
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
                else { wm_launch_app(5); vscode_open_file_in(g_fm_names[real_idx], g_fm_dir); }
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
            else { wm_launch_app(5); vscode_open_file_in(g_fm_names[real_idx], g_fm_dir); }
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
