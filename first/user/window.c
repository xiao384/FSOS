// window.c - FSOS modern native-resolution window chrome
#include "window.h"
#include "gfx.h"
#include "cjk.h"
#include "theme_api.h"
#include "vga.h"
#include "safe_callback.h"   // T3.3: 应用回调异常隔离
#include "shell.h"           // desktop_topbar_h() for maximize/constrain

static int g_maxz=1,g_focus=0,g_drag=-1,g_dox=0,g_doy=0;
int wm_get_focus(void){return g_focus;} void wm_set_focus(int i){g_focus=i;}
int wm_get_maxz(void){return g_maxz;} void wm_set_maxz(int z){g_maxz=z;} int wm_next_z(void){return ++g_maxz;}
int wm_get_drag(void){return g_drag;} void wm_set_drag(int i){g_drag=i;}
int wm_get_dox(void){return g_dox;} int wm_get_doy(void){return g_doy;} void wm_set_drag_offset(int x,int y){g_dox=x;g_doy=y;}

// ---- T3.4: 窗口动画状态机 ----
typedef enum { WM_ANIM_NONE=0, WM_ANIM_MINIMIZE } wm_anim_pending_t;
typedef struct {
    anim_id_t  id;
    int fx,fy,fw,fh, tx,ty,tw,th;
    wm_anim_pending_t pending;
} wm_anim_t;
static wm_anim_t g_wma[NAPP];

static void fill_round(int x0,int y0,int x1,int y1,int r,uint8_t c){uint8_t R,G,B;gfx_idx_rgb(c,&R,&G,&B);if(gfx_is_lfb())gfx_fill_round_rgb_aa(x0,y0,x1,y1,r,R,G,B);else gfx_fill_round_idx(x0,y0,x1,y1,r,c);}
static void rect_round(int x0,int y0,int x1,int y1,int r,uint8_t c){uint8_t R,G,B;gfx_idx_rgb(c,&R,&G,&B);if(gfx_is_lfb())gfx_round_rect_rgb_aa(x0,y0,x1,y1,r,R,G,B);else gfx_round_rect_idx(x0,y0,x1,y1,r,c);}
static void txt(int x,int y,const char*s,uint8_t f,uint8_t b){cjk_ui_text(x,y,s,f,b);}
static int win_btn_offset(int btn){
    int rad=theme_get_metric(METRIC_WIN_CONTROL_RADIUS);
    int sp=theme_get_metric(METRIC_WIN_CONTROL_SPACING);
    int ml=theme_get_metric(METRIC_WIN_CONTROL_MARGIN_LEFT);
    return ml+btn*(2*rad+sp);
}
int wm_win_btn_x(app_t*a,int btn){return a->x+win_btn_offset(btn);}
static void control_box(int l,int t,int r,int b,uint8_t ink){
    gfx_fill_idx(l,t,r,t,ink);gfx_fill_idx(l,b,r,b,ink);
    gfx_fill_idx(l,t,l,b,ink);gfx_fill_idx(r,t,r,b,ink);
}
static void draw_control_symbol(int button,int cx,int cy,int radius,int maximized,uint8_t bg){
    uint8_t ink=theme_get_color_idx(COLOR_ON_STATUS);
    int q=radius-3;
    if(q<2)q=2;
    if(button==0){
        for(int d=-q;d<=q;d++){
            gfx_pixel_idx(cx+d,cy+d,ink);
            gfx_pixel_idx(cx+d,cy-d,ink);
        }
    }else if(button==1){
        gfx_fill_idx(cx-q,cy,cx+q,cy,ink);
    }else if(maximized){
        control_box(cx-q+2,cy-q,cx+q,cy+q-2,ink);
        gfx_fill_idx(cx-q,cy-q+2,cx+q-2,cy+q,bg);
        control_box(cx-q,cy-q+2,cx+q-2,cy+q,ink);
    }else{
        control_box(cx-q,cy-q,cx+q,cy+q,ink);
    }
}
void wm_focus_top(void){
    int best=-1,z=-1;
    for(int i=0;i<NAPP;i++)if(g_app[i].open&&!g_app[i].minimized&&g_app[i].z>z){best=i;z=g_app[i].z;}
    wm_set_focus(best);
}
void wm_constrain(app_t*a){
    // 所有特殊状态的几何都由状态机精确计算, 不应再被普通窗口约束修改。
    if (a->geom_state != WM_GEOM_NORMAL) return;
    int topbar_h=desktop_topbar_h();
    int avail_h=WM_TASKBAR_Y-topbar_h;
    int minw=VGA_W<240?VGA_W:240, minh=avail_h<160?avail_h:160;
    if(a->w<minw)a->w=minw;if(a->h<minh)a->h=minh;
    if(a->w>VGA_W)a->w=VGA_W;if(a->h>avail_h)a->h=avail_h;
    if(a->x<0)a->x=0;if(a->y<topbar_h)a->y=topbar_h;
    if(a->x+a->w>VGA_W)a->x=VGA_W-a->w;
    if(a->y+a->h>WM_TASKBAR_Y)a->y=WM_TASKBAR_Y-a->h;
}
void wm_resize(app_t*a,int edges,int x,int y){
    if(a->maximized||!(edges&(HT_RESIZE_LEFT|HT_RESIZE_RIGHT|HT_RESIZE_TOP|HT_RESIZE_BOTTOM)))return;
    /* Manual sizing converts any special state to NORMAL, using the currently
     * visible rectangle as the new user geometry. This avoids restoring a stale
     * geometry and keeps geom_state/compat flags consistent. */
    a->geom_state=WM_GEOM_NORMAL;
    a->snap_region=SNAP_NONE;
    wm_sync_compat_flags(a);
    int top=desktop_topbar_h(),avail_h=WM_TASKBAR_Y-top;
    int r=a->x+a->w,b=a->y+a->h, minw=VGA_W<240?VGA_W:240,minh=avail_h<160?avail_h:160;
    if(x<0)x=0;if(x>VGA_W)x=VGA_W;if(y<top)y=top;if(y>WM_TASKBAR_Y)y=WM_TASKBAR_Y;
    if(edges&HT_RESIZE_LEFT){if(x>r-minw)x=r-minw;a->x=x;a->w=r-x;}
    if(edges&HT_RESIZE_RIGHT){a->w=x-a->x;if(a->w<minw)a->w=minw;}
    if(edges&HT_RESIZE_TOP){if(y>b-minh)y=b-minh;a->y=y;a->h=b-y;}
    if(edges&HT_RESIZE_BOTTOM){a->h=y-a->y;if(a->h<minh)a->h=minh;}
    wm_constrain(a);
}
// ---- 统一窗口几何状态机 ----
// 设计约束 (GUI_DESIGN_FOUNDATION.md:111):
//   1. 任一时刻 geom_state 唯一; maximized/fullscreen 兼容字段与它同步;
//   2. 吸附与原几何存 ox..oh; 最大化/全屏与原几何存 rx..rh, 互不覆盖;
//   3. 进入特殊状态前若处于另一特殊状态, 先还原出"普通几何"再保存, 从而
//      普通→吸附→最大化→还原可以完整回到最初的普通几何。
void wm_sync_compat_flags(app_t*a){
    a->maximized  = (a->geom_state==WM_GEOM_MAXIMIZED);
    a->fullscreen = (a->geom_state==WM_GEOM_FULLSCREEN);
}
wm_geom_state_t wm_window_state(const app_t*a){return a?a->geom_state:WM_GEOM_NORMAL;}

// 把窗口还原为普通几何 (不论当前处于 snap/max/full 哪一种), 保持状态一致。
void wm_restore_normal(app_t*a){
    if(!a||a->geom_state==WM_GEOM_NORMAL)return;
    if(a->geom_state==WM_GEOM_SNAP){
        a->x=a->ox;a->y=a->oy;a->w=a->ow;a->h=a->oh;
    }else{  // MAXIMIZED / FULLSCREEN
        a->x=a->rx;a->y=a->ry;a->w=a->rw;a->h=a->rh;
    }
    a->geom_state=WM_GEOM_NORMAL;
    a->snap_region=SNAP_NONE;
    wm_sync_compat_flags(a);
}

// 进入特殊状态: 先确保当前为普通几何, 再保存普通几何到对应槽。
static void enter_special(app_t*a,wm_geom_state_t state){
    if(!a)return;
    if(a->geom_state!=WM_GEOM_NORMAL)wm_restore_normal(a);
    a->rx=a->x;a->ry=a->y;a->rw=a->w;a->rh=a->h;
    a->geom_state=state;
    wm_sync_compat_flags(a);
}
void wm_toggle_maximize(app_t*a){
    if(!a)return;
    if(a->geom_state==WM_GEOM_MAXIMIZED){wm_restore_normal(a);}
    else{
        enter_special(a,WM_GEOM_MAXIMIZED);
        int topbar_h=desktop_topbar_h();
        a->x=0;a->y=topbar_h;a->w=VGA_W;a->h=WM_TASKBAR_Y-topbar_h;
    }
    wm_constrain(a);
}
void wm_toggle_fullscreen(app_t*a){
    if(!a)return;
    if(a->geom_state==WM_GEOM_FULLSCREEN){wm_restore_normal(a);}
    else{
        enter_special(a,WM_GEOM_FULLSCREEN);
        a->x=0;a->y=0;a->w=VGA_W;a->h=SCREEN_H;  // 真正的全屏: 覆盖顶栏与任务栏
    }
}
void wm_draw_window(app_t*a,int focused){
    int x,y,w,h;wm_window_anim_get_geom(a,&x,&y,&w,&h);
    int th=WM_TITLE_H,r=a->maximized?0:theme_get_radius(RADIUS_WINDOW_T);
    uint8_t panel=theme_get_color_idx(COLOR_BG_PANEL),title=theme_get_color_idx(COLOR_BG_TITLE);
    uint8_t fg=theme_get_color_idx(focused?COLOR_FG:COLOR_FG_SOFT);
    if(!a->maximized)fill_round(x+3,y+5,x+w+3,y+h+5,r,theme_get_color_idx(COLOR_SHADOW));
    fill_round(x,y,x+w-1,y+h-1,r,title);
    gfx_fill_idx(x+1,y+th,x+w-2,y+h-r-1,panel);
    fill_round(x+1,y+th,x+w-2,y+h-2,r,panel);
    {uint8_t tr,tg,tb;gfx_idx_rgb(title,&tr,&tg,&tb);
     if(gfx_is_lfb())gfx_fill_round_rgb_alpha(x,y,x+w-1,y+th-1,a->maximized?0:r,tr,tg,tb,theme_get_surface_alpha());
     else fill_round(x,y,x+w-1,y+th-1,a->maximized?0:r,title);}
    rect_round(x,y,x+w-1,y+h-1,r,theme_get_color_idx(focused?COLOR_BORDER_FOCUS:COLOR_BORDER));
    int rad=theme_get_metric(METRIC_WIN_CONTROL_RADIUS);
    int sp=theme_get_metric(METRIC_WIN_CONTROL_SPACING);
    int ml=theme_get_metric(METRIC_WIN_CONTROL_MARGIN_LEFT);
    int cy=y+th/2;
    static const color_token_t ctrl_col[3]={COLOR_DANGER,COLOR_WARNING,COLOR_SUCCESS};
    static const uint8_t ctrl_idx[3]={COL_LRED,COL_YELLOW,COL_LGREEN};
    for(int i=0;i<3;i++){
        int bx=x+win_btn_offset(i),cx=bx+rad;
        uint8_t bg=gfx_is_lfb()?theme_get_color_idx(ctrl_col[i]):ctrl_idx[i];
        uint8_t cr,cg,cb;gfx_idx_rgb(bg,&cr,&cg,&cb);
        if(gfx_is_lfb())gfx_fill_round_rgb_aa(cx-rad,cy-rad,cx+rad,cy+rad,rad,cr,cg,cb);
        else gfx_fill_round_idx(cx-rad,cy-rad,cx+rad,cy+rad,rad,ctrl_idx[i]);
        // Symbols stay visible without hovering, including on inactive windows.
        draw_control_symbol(i,cx,cy,rad,a->maximized,bg);
    }
    int ctrl_end=ml+3*(2*rad+sp);
    cjk_ui_text_ellipsis(x+ctrl_end+8,y+(th-theme_get_font_h(FONT_TOKEN_BODY))/2,a->name,w-ctrl_end-16,fg,title);
    if(a->draw&&w>20&&h>th+16){
        int on,cx0,cy0,cx1,cy1;gfx_get_clip(&on,&cx0,&cy0,&cx1,&cy1);
        int l=x+10,t=y+th+8,rr=x+w-11,bb=y+h-9;
        if(on){if(l<cx0)l=cx0;if(t<cy0)t=cy0;if(rr>cx1)rr=cx1;if(bb>cy1)bb=cy1;}
        /* A title-bar/cursor dirty rectangle need not repaint the application's
         * contents. Some draw callbacks also prepare sizeable text buffers. */
        if(l<=rr&&t<=bb){
            gfx_set_clip(l,t,rr,bb);
            safe_callback_draw(a,x+10,y+th+8,w-20,h-th-16);
            if(on)gfx_set_clip(cx0,cy0,cx1,cy1);else gfx_reset_clip();
        }
    }
}

int wm_round_rect_hit(int mx,int my,int x,int y,int w,int h,int r){
    if(mx<x||my<y||mx>=x+w||my>=y+h)return 0;if(r<=0)return 1;int m=w<h?w:h;if(r>m/4)r=m/4;
    int xr=x+r,yr=y+r;if(mx<xr&&my<yr){int dx=xr-mx,dy=yr-my;if(dx*dx+dy*dy>r*r)return 0;}
    int xr2=x+w-r,yr2=y+r;if(mx>=xr2&&my<yr2){int dx=mx-xr2+1,dy=yr2-my;if(dx*dx+dy*dy>r*r)return 0;}
    int xb=x+r,yb=y+h-r;if(mx<xb&&my>=yb){int dx=xb-mx,dy=my-yb+1;if(dx*dx+dy*dy>r*r)return 0;}
    int xb2=x+w-r,yb2=y+h-r;if(mx>=xb2&&my>=yb2){int dx=mx-xb2+1,dy=my-yb2+1;if(dx*dx+dy*dy>r*r)return 0;}
    return 1;
}
// 命中测试使用窗口的"最终"几何 (a->x/y/w/h), 而绘制使用 wm_window_anim_get_geom()
// 的插值几何 (见下方 T3.4)。这是有意选择而非疏漏: 动画只持续约 150ms, 若命中区随
// 动画缩放, 用户点击时目标会持续漂移, 反而更难命中; 用最终几何意味着"点向窗口要去的
// 位置"。如需改为命中可见几何, 必须同时把标题栏按钮位置 (wm_win_btn_x) 也改为插值,
// 否则按钮绘制位置与命中区会再次不一致。
int wm_hit_test(app_t*a,int mx,int my,int*what){
    *what=HT_NONE;
    if(mx<a->x||my<a->y||mx>=a->x+a->w||my>=a->y+a->h)return 0;
    if(!a->maximized){
        int edges=0;
        if(mx<a->x+5)edges|=HT_RESIZE_LEFT;else if(mx>=a->x+a->w-5)edges|=HT_RESIZE_RIGHT;
        if(my<a->y+5)edges|=HT_RESIZE_TOP;else if(my>=a->y+a->h-5)edges|=HT_RESIZE_BOTTOM;
        if(edges){*what=edges;return 1;}
    }
    if(my<a->y+WM_TITLE_H){
        int rad=theme_get_metric(METRIC_WIN_CONTROL_RADIUS);
        int cy=a->y+WM_TITLE_H/2;
        for(int i=0;i<3;i++)if(my>=cy-rad&&my<=cy+rad&&
            mx>=wm_win_btn_x(a,i)&&mx<=wm_win_btn_x(a,i)+2*rad){
            *what=i==0?HT_CLOSE:i==1?HT_MIN:HT_MAX;return 1;
        }
        *what=HT_TITLE;
    }else *what=HT_CLIENT;
    return 1;
}
// ==================== 缩放光标形态 (window_startup_fix T1) ====================
// 纯只读: 遍历可见窗口, 取"鼠标所在的最上层窗口"(最高 z)的命中结果; 仅当其命中可缩放
// 边缘时返回该窗口下标与 edges。被上层窗口客户区遮挡时不穿透到下层边缘。
// 说明: 关闭动画中的窗口由 wm.c 的 g_closing 保护缩放操作, 此处不需额外过滤。
int wm_hit_resize(int mx,int my,int*edges){
    if(!edges)return -1;
    *edges=0;
    int best=-1,bestz=-1,what=HT_NONE;
    for(int i=0;i<NAPP;i++){
        app_t*a=&g_app[i];
        if(!a->open||a->minimized)continue;
        int w=HT_NONE;
        if(!wm_hit_test(a,mx,my,&w))continue;   // 指针不在此窗口内
        if(a->z>bestz){bestz=a->z;best=i;what=w;}
    }
    if(best<0)return -1;
    if(what>=HT_RESIZE_LEFT){
        *edges=what&(HT_RESIZE_LEFT|HT_RESIZE_RIGHT|HT_RESIZE_TOP|HT_RESIZE_BOTTOM);
        return best;
    }
    return -1;
}
cursor_kind_t cursor_kind_for_edges(int edges){
    int lr=edges&(HT_RESIZE_LEFT|HT_RESIZE_RIGHT);
    int tb=edges&(HT_RESIZE_TOP|HT_RESIZE_BOTTOM);
    if(lr&&tb){
        if((edges&HT_RESIZE_LEFT&&edges&HT_RESIZE_TOP)||
           (edges&HT_RESIZE_RIGHT&&edges&HT_RESIZE_BOTTOM))
            return CURSOR_RESIZE_DIAG_NW_SE;   // 左上 / 右下
        return CURSOR_RESIZE_DIAG_NE_SW;        // 右上 / 左下
    }
    if(lr)return CURSOR_RESIZE_H;
    if(tb)return CURSOR_RESIZE_V;
    return CURSOR_ARROW;
}
static cursor_kind_t g_cursor_kind=CURSOR_ARROW;
void wm_cursor_set_kind(cursor_kind_t kind){
    if(kind<CURSOR_ARROW||kind>CURSOR_RESIZE_DIAG_NE_SW)kind=CURSOR_ARROW;
    g_cursor_kind=kind;
}
cursor_kind_t wm_cursor_get(void){return g_cursor_kind;}
void wm_cursor_reset(void){g_cursor_kind=CURSOR_ARROW;}
void wm_cursor_update(int mx,int my){
    int edges=0;int idx=wm_hit_resize(mx,my,&edges);
    wm_cursor_set_kind(idx>=0?cursor_kind_for_edges(edges):CURSOR_ARROW);
}
// ==================== 多形态缩放光标绘制 (window_startup_fix T2) ====================
// 逻辑坐标以热点为原点: 箭头热点在尖端(向右下延伸), 缩放形态热点在几何中心。
// sc 缩放系数与鼠标输入坐标 1:1, 保证热点命中一致; 黑描边 + 白色主体。
static void cursor_blk(int bx,int by,int sc,int lx,int ly,uint8_t c){
    int px=bx+lx*sc,py=by+ly*sc;
    if(px<0||py<0||px>=VGA_W||py>=SCREEN_H)return;
    int ex=px+sc-1,ey=py+sc-1;
    if(ex>=VGA_W)ex=VGA_W-1;
    if(ey>=SCREEN_H)ey=SCREEN_H-1;
    gfx_fill_idx(px,py,ex,ey,c);
}
static void draw_cursor_arrow(int x,int y,int sc){
    static const uint8_t outer[16]={2,3,4,5,6,7,8,9,10,11,12,13,11,9,8,7};
    static const uint8_t inner[16]={1,2,3,4,5,6,7,8,9,10,11,12,9,7,6,5};
    int maxx=VGA_W-1,maxy=SCREEN_H-1;
    for(int r=0;r<16;r++){
        int xo=x,yo=y+r*sc;
        int ow=outer[r]*sc,iw=inner[r]*sc;
        if(xo>maxx||yo>maxy)continue;
        int ox1=xo+ow-1;if(ox1>maxx)ox1=maxx;
        int oy1=yo+sc-1;if(oy1>maxy)oy1=maxy;
        gfx_fill_idx(xo,yo,ox1,oy1,COL_BLACK);
        if(iw>0){int ix1=xo+iw-1;if(ix1>maxx)ix1=maxx;gfx_fill_idx(xo,yo,ix1,oy1,COL_WHITE);}
    }
}
static void draw_cursor_h(int x,int y,int sc){
    for(int lx=-5;lx<=5;lx++){
        cursor_blk(x,y,sc,lx,-1,COL_BLACK);cursor_blk(x,y,sc,lx,0,COL_WHITE);cursor_blk(x,y,sc,lx,1,COL_BLACK);
    }
    for(int lx=-8;lx<=-5;lx++){int span=lx+8;for(int ly=-3;ly<=3;ly++)if(ly>=-span&&ly<=span){
        uint8_t c=(ly==-span||ly==span||lx==-8)?COL_BLACK:COL_WHITE;cursor_blk(x,y,sc,lx,ly,c);}}
    for(int lx=5;lx<=8;lx++){int span=8-lx;for(int ly=-3;ly<=3;ly++)if(ly>=-span&&ly<=span){
        uint8_t c=(ly==-span||ly==span||lx==8)?COL_BLACK:COL_WHITE;cursor_blk(x,y,sc,lx,ly,c);}}
}
static void draw_cursor_v(int x,int y,int sc){
    for(int ly=-5;ly<=5;ly++){
        cursor_blk(x,y,sc,-1,ly,COL_BLACK);cursor_blk(x,y,sc,0,ly,COL_WHITE);cursor_blk(x,y,sc,1,ly,COL_BLACK);
    }
    for(int ly=-8;ly<=-5;ly++){int span=ly+8;for(int lx=-3;lx<=3;lx++)if(lx>=-span&&lx<=span){
        uint8_t c=(lx==-span||lx==span||ly==-8)?COL_BLACK:COL_WHITE;cursor_blk(x,y,sc,lx,ly,c);}}
    for(int ly=5;ly<=8;ly++){int span=8-ly;for(int lx=-3;lx<=3;lx++)if(lx>=-span&&lx<=span){
        uint8_t c=(lx==-span||lx==span||ly==8)?COL_BLACK:COL_WHITE;cursor_blk(x,y,sc,lx,ly,c);}}
}
static void draw_cursor_diag(int x,int y,int sc,int nwse){
    for(int t=-5;t<=5;t++){int lx=t,ly=nwse?t:-t;
        cursor_blk(x,y,sc,lx,ly-1,COL_BLACK);cursor_blk(x,y,sc,lx,ly,COL_WHITE);cursor_blk(x,y,sc,lx-1,ly,COL_BLACK);}
    for(int i=0;i<=3;i++)for(int j=0;j<=3;j++)if(i+j<=3){
        uint8_t c=(i+j<=1)?COL_WHITE:COL_BLACK;
        if(nwse)cursor_blk(x,y,sc,-8+i,-8+j,c);else cursor_blk(x,y,sc,8-i,-8+j,c);
    }
    for(int i=0;i<=3;i++)for(int j=0;j<=3;j++)if(i+j<=3){
        uint8_t c=(i+j<=1)?COL_WHITE:COL_BLACK;
        if(nwse)cursor_blk(x,y,sc,8-i,8-j,c);else cursor_blk(x,y,sc,-8+i,8-j,c);
    }
}
void wm_cursor_draw(int x,int y,cursor_kind_t kind){
    int sc=(VGA_W>=1400)?2:1;
    switch(kind){
        case CURSOR_RESIZE_H:draw_cursor_h(x,y,sc);break;
        case CURSOR_RESIZE_V:draw_cursor_v(x,y,sc);break;
        case CURSOR_RESIZE_DIAG_NW_SE:draw_cursor_diag(x,y,sc,1);break;
        case CURSOR_RESIZE_DIAG_NE_SW:draw_cursor_diag(x,y,sc,0);break;
        default:draw_cursor_arrow(x,y,sc);break;
    }
}
// 光标外接框: 统一覆盖各形态最大值 (箭头向右下 13x16; 缩放态四向 ±8), 含 1px 描边留白。
void wm_cursor_bounds(int px,int py,int* x,int* y,int* w,int* h){
    int sc=(VGA_W>=1400)?2:1;
    int x0=px-8*sc-1, y0=py-8*sc-1;
    int x1=px+13*sc,  y1=py+16*sc;
    *x=x0;*y=y0;*w=x1-x0+1;*h=y1-y0+1;
}
// ==================== T3.4: 窗口动画状态机实现 ====================
static int wma_idx(app_t*a){for(int i=0;i<NAPP;i++)if(&g_app[i]==a)return i;return -1;}

anim_id_t wm_window_anim_begin(app_t*a,anim_type_t type,int to_x,int to_y,int to_w,int to_h){
    int idx=wma_idx(a); if(idx<0) return ANIM_INVALID;
    int dur=theme_get_anim_duration(ANIM_WINDOW_T); if(dur<=0) return ANIM_INVALID;
    if(g_wma[idx].id!=ANIM_INVALID){anim_cancel(g_wma[idx].id);g_wma[idx].pending=WM_ANIM_NONE;}
    anim_id_t id=anim_create(type,dur); if(id==ANIM_INVALID) return ANIM_INVALID;
    wm_anim_t*an=&g_wma[idx]; an->id=id; an->tx=to_x;an->ty=to_y;an->tw=to_w;an->th=to_h;
    an->pending=(type==ANIM_WINDOW_MINIMIZE)?WM_ANIM_MINIMIZE:WM_ANIM_NONE;
    if(type==ANIM_WINDOW_OPEN){int cx=to_x+to_w/2,cy=to_y+to_h/2;an->fw=to_w*9/10;an->fh=to_h*9/10;an->fx=cx-an->fw/2;an->fy=cy-an->fh/2;}
    else{an->fx=a->x;an->fy=a->y;an->fw=a->w;an->fh=a->h;}
    return id;
}

void wm_window_anim_get_geom(app_t*a,int*x,int*y,int*w,int*h){
    *x=a->x;*y=a->y;*w=a->w;*h=a->h;
    int idx=wma_idx(a); if(idx<0) return;
    if(g_wma[idx].id==ANIM_INVALID||!anim_is_active(g_wma[idx].id)) return;
    int p=anim_get_progress(g_wma[idx].id);
    wm_anim_t*an=&g_wma[idx];
    *x=an->fx+(an->tx-an->fx)*p/1000;
    *y=an->fy+(an->ty-an->fy)*p/1000;
    *w=an->fw+(an->tw-an->fw)*p/1000;
    *h=an->fh+(an->th-an->fh)*p/1000;
}

int wm_window_anim_active(app_t*a){
    int idx=wma_idx(a); if(idx<0) return 0;
    return g_wma[idx].id!=ANIM_INVALID && anim_is_active(g_wma[idx].id);
}

void wm_window_anim_tick(void){
    for(int i=0;i<NAPP;i++){
        if(g_wma[i].id==ANIM_INVALID) continue;
        if(anim_is_active(g_wma[i].id)) continue;
        g_wma[i].id=ANIM_INVALID;
        if(g_wma[i].pending==WM_ANIM_MINIMIZE){g_app[i].minimized=1;wm_focus_top();}
        g_wma[i].pending=WM_ANIM_NONE;
    }
}

void wm_window_anim_cancel(app_t*a){int idx=wma_idx(a);if(idx<0)return;anim_cancel(g_wma[idx].id);g_wma[idx].id=ANIM_INVALID;g_wma[idx].pending=WM_ANIM_NONE;}
