// shell.c - FSOS 现代桌面外壳
// 第一性原则：Shell 只负责桌面级空间与交互，不再把 320x200 当成 GUI 的设计基准。
#include "shell.h"
#include "gfx.h"
#include "vga.h"
#include "cjk.h"
#include "icon.h"
#include "theme.h"
#include "theme_api.h"
#include "taskbar.h"
#include "wm.h"
#include "io.h"
#include "aurora_wallpaper_full.h"
#include "power.h"
#include "net.h"
#include "bt.h"

static uint32_t g_star_seed = 0x13579BDFu;

static void txt(int x,int y,const char* s,uint8_t f,uint8_t b){ cjk_ui_text(x,y,s,f,b); }
static void txt_ellipsis(int x,int y,const char* s,int w,uint8_t f,uint8_t b){ cjk_ui_text_ellipsis(x,y,s,w,f,b); }
static void txt_ellipsis_over(int x,int y,const char* s,int w,uint8_t f){ cjk_ui_text_ellipsis_over(x,y,s,w,f); }
static void fill_round(int x0,int y0,int x1,int y1,int r,uint8_t c){
    uint8_t cr,cg,cb; gfx_idx_rgb(c,&cr,&cg,&cb);
    if(gfx_is_lfb()) gfx_fill_round_rgb_aa(x0,y0,x1,y1,r,cr,cg,cb);
    else gfx_fill_round_idx(x0,y0,x1,y1,r,c);
}
static void rect_round(int x0,int y0,int x1,int y1,int r,uint8_t c){
    uint8_t cr,cg,cb; gfx_idx_rgb(c,&cr,&cg,&cb);
    if(gfx_is_lfb()) gfx_round_rect_rgb_aa(x0,y0,x1,y1,r,cr,cg,cb);
    else gfx_round_rect_idx(x0,y0,x1,y1,r,c);
}

static uint32_t rnd(void){
    g_star_seed ^= g_star_seed << 13; g_star_seed ^= g_star_seed >> 17; g_star_seed ^= g_star_seed << 5; return g_star_seed;
}

// ==================== 壁纸 ====================
void desktop_draw_wallpaper(void){
    int W=VGA_W, H=SCREEN_H;
    if(gfx_is_lfb()) {
        // 缩放(cover) + 上/下遮罩只算一次并缓存, 之后每帧仅内存拷贝。
        // (原本每帧重跑 30 万像素缩放且逐像素含 64 位除法, 是帧率低的主因。)
        int th = (H>120)?58:0, bh = (H>120)?30:0;
        if(!gfx_desktop_wallpaper_present(aurora_wallpaper_full,AURORA_FULL_W,AURORA_FULL_H,
                                          th,bh,84,104, 4,8,18)) {
            // 非 32bpp LFB: 退回旧的直接 blit 路径
            gfx_blit_rgb565_cover(aurora_wallpaper_full,AURORA_FULL_W,AURORA_FULL_H,W,H);
        }
    } else {
        // 兼容 8bpp：继续使用轻量程序化背景。
        uint8_t ctop=COL_WALL_F, cb=COL_WALL_D;
        gfx_gradient_v_idx(0,0,W-1,H*58/100,ctop,COL_WALL_B);
        gfx_gradient_v_idx(0,H*58/100,W-1,H-1,COL_WALL_C,cb);
    }
}

/* macOS-style top menu bar: semi-transparent acrylic + left menu + right clock. */
int desktop_topbar_h(void){return theme_get_metric(METRIC_TOPBAR_HEIGHT);}
int desktop_topbar_cluster_x(void){return VGA_W-theme_get_metric(METRIC_TOPBAR_PADDING_X)-cjk_ui_text_w("NETBT00:00")-2*theme_get_metric(METRIC_TOPBAR_ITEM_SPACING);}
/* 顶栏三个下拉菜单的标签 (与下方面板条目一致) */
static const char* TB_LABELS[3] = {"文件","编辑","视图"};
// 计算第 idx 个菜单标签的矩形 (与 desktop_draw_topbar 的绘制位置严格一致)
static void topbar_item_rects(int idx,int*x,int*w){
    int px=theme_get_metric(METRIC_TOPBAR_PADDING_X);
    int sp=theme_get_metric(METRIC_TOPBAR_ITEM_SPACING);
    int fw=cjk_ui_text_w("FSOS");
    int sx[3]={cjk_ui_text_w(TB_LABELS[0]),cjk_ui_text_w(TB_LABELS[1]),cjk_ui_text_w(TB_LABELS[2])};
    int base=px+fw+sp, off=0;
    for(int i=0;i<idx;i++) off+=sx[i]+sp;
    *x=base+off; *w=sx[idx];
}

void desktop_draw_topbar(int mx, int my){
    int th=desktop_topbar_h();
    uint8_t bg=theme_get_color_idx(COLOR_BG_TASKBAR),fg=theme_get_color_idx(COLOR_FG),soft=theme_get_color_idx(COLOR_FG_SOFT);
    uint8_t r,g,b;gfx_idx_rgb(bg,&r,&g,&b);
    if(gfx_is_lfb())gfx_fill_round_rgb_alpha(0,0,VGA_W-1,th-1,0,r,g,b,theme_get_surface_alpha());
    else gfx_fill_idx(0,0,VGA_W-1,th-1,bg);
    int px=theme_get_metric(METRIC_TOPBAR_PADDING_X);
    int fh=theme_get_font_h(FONT_TOKEN_BODY);
    int cy=(th-fh)/2;
    int sp=theme_get_metric(METRIC_TOPBAR_ITEM_SPACING);
    int fw=cjk_ui_text_w("FSOS");
    cjk_ui_text_over(px,cy,"FSOS",fg);
    if(VGA_W>=480){
        uint8_t hover=theme_get_color_idx(COLOR_HOVER), hot_fg=theme_get_color_idx(COLOR_FG);
        for(int i=0;i<3;i++){
            int x,w;topbar_item_rects(i,&x,&w);
            int hot=(my>=0&&my<th&&mx>=x&&mx<x+w)||(desktop_topbar_menu_get()==i);
            if(hot)gfx_fill_round_idx(x-4,4,x+w+3,th-5,4,hover);
            cjk_ui_text_over(x,cy,TB_LABELS[i],hot?hot_fg:soft);
        }
    }
    // RTC 每帧只读一次: rtc_update() 由 WM 主循环在合成前统一调用, 这里只消费 rtc_h/rtc_m/rtc_ok。
    char clock[6]="--:--";
    if(rtc_ok){clock[0]='0'+rtc_h/10;clock[1]='0'+rtc_h%10;clock[3]='0'+rtc_m/10;clock[4]='0'+rtc_m%10;}
    int cw=cjk_ui_text_w(clock);
    // 网络/蓝牙状态来自后端；获得地址不代表已验证互联网可达。
    int sx=VGA_W-cw-px;
    if(VGA_W>=480){
        int sp2=theme_get_metric(METRIC_TOPBAR_ITEM_SPACING);
        net_status_t ns;bt_status_t bs;net_get_status(&ns);bt_get_status(&bs);
        uint8_t active=theme_get_color_idx(COLOR_SUCCESS);
        sx-=sp2+cjk_ui_text_w("BT");cjk_ui_text_over(sx,cy,"BT",bs.powered?active:soft);
        sx-=sp2+cjk_ui_text_w("NET");cjk_ui_text_over(sx,cy,"NET",ns.enabled&&ns.link_up&&(ns.ip[0]|ns.ip[1]|ns.ip[2]|ns.ip[3])?active:soft);
    }
    cjk_ui_text_over(VGA_W-cw-px,cy,clock,fg);
}

// ==================== 顶栏下拉菜单 (macOS 风格) ====================
typedef struct { const char* label; int act; } tb_item_t;
static const tb_item_t TB_FILE[] = { {"文件管理器",6},{"Visual Studio Code",5},{"终端",-2},{"磁盘工具",7} };
static const tb_item_t TB_EDIT[] = { {"Visual Studio Code",5},{"设置",3},{"安全中心",11} };
static const tb_item_t TB_VIEW[] = { {"任务管理器",9},{"系统日志",12},{"刷新桌面",-99},{"关于本机",0} };
static const tb_item_t* TB_MENUS[3] = { TB_FILE, TB_EDIT, TB_VIEW };
static const int TB_COUNT[3] = { 4, 3, 4 };
static int g_tb_menu = -1;   // 当前展开的下拉索引 (-1=无)
static int g_tb_menu_x = 0;  // 下拉面板左边界

void desktop_topbar_menu_open(int idx){ int tw; topbar_item_rects(idx,&g_tb_menu_x,&tw); g_tb_menu=idx; g_force_redraw=1; }
void desktop_topbar_menu_close(void){ if(g_tb_menu>=0){g_tb_menu=-1;g_force_redraw=1;} }
int  desktop_topbar_menu_get(void){ return g_tb_menu; }
int  desktop_topbar_item_hit(int mx,int my){
    if(my<0||my>=desktop_topbar_h()) return -1;
    for(int i=0;i<3;i++){ int x,w; topbar_item_rects(i,&x,&w); if(mx>=x&&mx<x+w) return i; }
    return -1;
}
int desktop_topbar_menu_hit(int mx,int my){
    int idx=g_tb_menu; if(idx<0) return -1;
    int w=210, row=theme_get_metric(METRIC_ROW_HEIGHT), n=TB_COUNT[idx];
    int x=g_tb_menu_x; if(x+w>VGA_W-8)x=VGA_W-8-w; if(x<8)x=8;
    int y=desktop_topbar_h(), h=n*row+8;
    if(mx<x||mx>=x+w||my<y||my>=y+h) return -1;
    int it=(my-y-4)/row; if(it<0||it>=n) return -1;
    return TB_MENUS[idx][it].act;
}
void desktop_topbar_menu_rect(int*x,int*y,int*w,int*h){
    int idx=g_tb_menu; if(idx<0){*w=0;*h=0;return;}
    *w=210; int n=TB_COUNT[idx]; *h=n*theme_get_metric(METRIC_ROW_HEIGHT)+8;
    *x=g_tb_menu_x; if(*x+*w>VGA_W-8)*x=VGA_W-8-*w; if(*x<8)*x=8;
    *y=desktop_topbar_h();
}
void desktop_topbar_menu_draw(int mx,int my){
    int idx=g_tb_menu; if(idx<0) return;
    int w=210, row=theme_get_metric(METRIC_ROW_HEIGHT), n=TB_COUNT[idx], th=desktop_topbar_h();
    int x=g_tb_menu_x; if(x+w>VGA_W-8)x=VGA_W-8-w; if(x<8)x=8;
    int y=th, h=n*row+8;
    uint8_t panel=theme_get_color_idx(COLOR_BG_PANEL), border=theme_get_color_idx(COLOR_BORDER);
    uint8_t hover=theme_get_color_idx(COLOR_HOVER), fg=theme_get_color_idx(COLOR_FG), soft=theme_get_color_idx(COLOR_FG_SOFT);
    uint8_t r,g,b;gfx_idx_rgb(panel,&r,&g,&b);
    if(gfx_is_lfb())gfx_fill_round_rgb_alpha(x,y,x+w-1,y+h-1,10,r,g,b,theme_get_surface_alpha());
    else gfx_fill_idx(x,y,x+w-1,y+h-1,panel);
    gfx_rect_idx(x,y,x+w-1,y+h-1,border);
    int fh=theme_get_font_h(FONT_TOKEN_BODY);
    for(int i=0;i<n;i++){
        int iy=y+4+i*row;
        int hot=(mx>=x&&mx<x+w&&my>=iy&&my<iy+row);
        if(hot)gfx_fill_round_idx(x+3,iy+2,x+w-4,iy+row-3,5,hover);
        cjk_ui_text_over(x+10, iy+(row-fh)/2, TB_MENUS[idx][i].label, hot?fg:soft);
    }
}

// ==================== 桌面图标 ====================
void desktop_icon_rect(int i,int*x,int*y,int*w,int*h){
    int cellw=96,cellh=SCREEN_H<300?72:90;
    int topbar_h=desktop_topbar_h();
    int rows=(WM_TASKBAR_Y-topbar_h-16)/cellh;if(rows<1)rows=1;
    int right_margin=8,top_margin=8;
    int start_x=VGA_W-right_margin-cellw;
    int start_y=topbar_h+top_margin;
    int col=i/rows;
    *x=start_x-col*cellw;*y=start_y+(i%rows)*cellh;*w=cellw-4;*h=cellh-4;
}
void desktop_draw_icons(int mx,int my){
    uint8_t fg=theme_get_color_idx(COLOR_FG),accent=theme_get_color_idx(COLOR_ACCENT);
    for(int i=0;i<g_nicon;i++){
        int x,y,w,h;desktop_icon_rect(i,&x,&y,&w,&h);
        int hover=mx>=x&&mx<x+w&&my>=y&&my<y+h,sel=i==g_sel_icon;
        if(hover||sel)fill_round(x,y,x+w-1,y+h-1,theme_get_radius(RADIUS_CTRL_T),theme_get_color_idx(sel?COLOR_ACCENT_SOFT:COLOR_HOVER));
        if(sel)rect_round(x,y,x+w-1,y+h-1,theme_get_radius(RADIUS_CTRL_T),accent);
        int size=theme_get_metric(METRIC_ICON_SIZE),ix=x+(w-size)/2;
        draw_icon_big(g_icons[i].kind,ix,y+6,size);
        int tw=cjk_ui_text_w(g_icons[i].label);if(tw>w-4)tw=w-4;
        icon_label_pos_t lp=icon_label_layout(ix,y+6,size,tw);
        int label_x=x+(w-tw)/2,label_y=y+h-theme_get_font_h(FONT_TOKEN_BODY)-4;
        // Wallpaper labels need their own contrast, independent of panel text.
        // Selected/hovered labels sit on a theme surface and use its foreground.
        if(!hover&&!sel)txt_ellipsis_over(label_x+1,label_y+1,g_icons[i].label,w-5,COL_BLACK);
        txt_ellipsis_over(label_x,label_y,g_icons[i].label,w-4,hover||sel?fg:COL_WHITE);
        (void)lp;
    }
}
int desktop_icon_hit(int mx,int my){
    for(int i=0;i<g_nicon;i++){int x,y,w,h;desktop_icon_rect(i,&x,&y,&w,&h);
        if(mx>=x&&mx<x+w&&my>=y&&my<y+h)return i;}
    return -1;
}

// ==================== 新手提示 ====================
void desktop_draw_tip(void){
    if(!g_tip_visible||SCREEN_H<420)return;
    int w=(VGA_W>=1200)?470:400; int h=62; int x=(VGA_W-w)/2; int y=62;
    uint8_t field=theme_get_color_idx(COLOR_BG_MENU),fg=theme_get_color_idx(COLOR_FG),soft=theme_get_color_idx(COLOR_FG_SOFT),border=theme_get_color_idx(COLOR_BORDER);
    fill_round(x,y,x+w,y+h,16,field); rect_round(x,y,x+w,y+h,16,border);
    fill_round(x+16,y+14,x+48,y+46,12,theme_get_color_idx(COLOR_ACCENT_SOFT));
    txt(x+26,y+20,"FS",fg,theme_get_color_idx(COLOR_ACCENT_SOFT));
    txt(x+64,y+10,"欢迎使用 FSOS！",fg,field);
    txt_ellipsis(x+64,y+33,"你可以在开始菜单中找到更多应用程序。",w-86,soft,field);
}

// ==================== 帮助 ====================
void desktop_draw_help_overlay(void){
    int w=680,h=520; if(w>VGA_W-64)w=VGA_W-64; if(h>WM_TASKBAR_Y-64)h=WM_TASKBAR_Y-64; int x=(VGA_W-w)/2,y=(WM_TASKBAR_Y-h)/2;
    uint8_t panel=theme_get_color_idx(COLOR_BG_MENU),fg=theme_get_color_idx(COLOR_FG),soft=theme_get_color_idx(COLOR_FG_SOFT),border=theme_get_color_idx(COLOR_BORDER);
    fill_round(x,y,x+w,y+h,24,panel); rect_round(x,y,x+w,y+h,24,border);
    txt(x+28,y+24,"键盘与操作",fg,panel); txt(x+28,y+58,"FSOS Desktop",soft,panel);
    int colw=(w-80)/2, rows=(g_nhk+1)/2;
    for(int i=0;i<g_nhk;i++){int col=i/rows,row=i%rows;txt_ellipsis(x+28+col*colw,y+96+row*38,g_hotkeys[i].label,colw-20,fg,panel);}    
    txt(x+28,y+h-42,"F1 关闭此面板",soft,panel);
}

// ==================== 电源 ====================
void desktop_poweroff(void){
    // 优先走 ACPI FADT/_S5_ 真正关机；失败时返回到桌面，而不是把 CPU 停住。
    (void)poweroff_system();
}
void desktop_reboot(void){
    // 优先 ACPI reset；无 ACPI 时再用 8042 reset。
    if (reboot_system() != 0) {
        outb(0x64,0xFE);
    }
}


// ==================== 右键菜单 ====================
// P1B.5 (A10): 单一几何来源 — wm 脏区必须复用本函数, 禁止另写一份尺寸。
void desktop_ctx_rect(int*x,int*y,int*w,int*h,int*row){
    *row=theme_get_metric(METRIC_ROW_HEIGHT);if(*row*g_nctx+8>WM_TASKBAR_Y)*row=(WM_TASKBAR_Y-8)/g_nctx;
    *w=220;if(*w>VGA_W)*w=VGA_W;*h=g_nctx*(*row)+8;*x=g_ctx_x;*y=g_ctx_y;
    if(*x+*w>VGA_W)*x=VGA_W-*w;if(*y+*h>WM_TASKBAR_Y)*y=WM_TASKBAR_Y-*h;
    if(*x<0)*x=0;if(*y<0)*y=0;
}
int desktop_ctx_hit(int mx,int my){
    int x,y,w,h,row;desktop_ctx_rect(&x,&y,&w,&h,&row);
    if(mx<x||mx>=x+w||my<y+4||my>=y+h-4)return -1;
    return (my-y-4)/row;
}
void desktop_ctx_execute(int idx){
    if(idx<0||idx>=g_nctx)return;
    int act=g_ctx[idx].act;g_ctx_open=0;g_force_redraw=1;
    if(act==-99||act==-96)return; /* Icons always use the automatic grid. */
    if(act==-98){desktop_poweroff();return;}if(act==-97){desktop_reboot();return;}wm_launch_app(act);
}
void desktop_draw_context_menu(int mx,int my){
    int x,y,w,h,row;desktop_ctx_rect(&x,&y,&w,&h,&row);
    uint8_t panel=theme_get_color_idx(COLOR_BG_MENU),hover=theme_get_color_idx(COLOR_HOVER),fg=theme_get_color_idx(COLOR_FG);
    fill_round(x,y,x+w-1,y+h-1,6,panel);rect_round(x,y,x+w-1,y+h-1,6,theme_get_color_idx(COLOR_BORDER));
    int hit=desktop_ctx_hit(mx,my);
    for(int i=0;i<g_nctx;i++){
        int iy=y+4+i*row;if(hit==i)fill_round(x+4,iy,x+w-5,iy+row-1,4,hover);
        txt_ellipsis(x+12,iy+(row-theme_get_font_h(FONT_TOKEN_BODY))/2,g_ctx[i].label,w-24,fg,hit==i?hover:panel);
    }
}
