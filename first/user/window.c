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
    if (a->snap_region != SNAP_NONE) return;  // Phase 4: Snap 几何已合法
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
    if(a->maximized)return;
    int r=a->x+a->w,b=a->y+a->h, minw=VGA_W<240?VGA_W:240,minh=WM_TASKBAR_Y<160?WM_TASKBAR_Y:160;
    if(x<0)x=0;if(x>VGA_W)x=VGA_W;if(y<0)y=0;if(y>WM_TASKBAR_Y)y=WM_TASKBAR_Y;
    if(edges&HT_RESIZE_LEFT){if(x>r-minw)x=r-minw;a->x=x;a->w=r-x;}
    if(edges&HT_RESIZE_RIGHT){a->w=x-a->x;if(a->w<minw)a->w=minw;}
    if(edges&HT_RESIZE_TOP){if(y>b-minh)y=b-minh;a->y=y;a->h=b-y;}
    if(edges&HT_RESIZE_BOTTOM){a->h=y-a->y;if(a->h<minh)a->h=minh;}
    wm_constrain(a);
}
void wm_toggle_maximize(app_t*a){
    int topbar_h=desktop_topbar_h();
    if(a->maximized){a->x=a->ox;a->y=a->oy;a->w=a->ow;a->h=a->oh;a->maximized=0;}
    else{a->ox=a->x;a->oy=a->y;a->ow=a->w;a->oh=a->h;a->x=0;a->y=topbar_h;a->w=VGA_W;a->h=WM_TASKBAR_Y-topbar_h;a->maximized=1;}
    wm_constrain(a);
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
        gfx_set_clip(l,t,rr,bb);
        safe_callback_draw(a,x+10,y+th+8,w-20,h-th-16);
        if(on)gfx_set_clip(cx0,cy0,cx1,cy1);else gfx_reset_clip();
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
