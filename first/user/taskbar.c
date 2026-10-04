// FSOS macOS-style Dock. Centered floating, semi-transparent acrylic + magnify.
#include "taskbar.h"
#include "gfx.h"
#include "cjk.h"
#include "theme_api.h"
#include "shell.h"
#include "icon.h"
static anim_id_t hover_anim=ANIM_INVALID,press_anim=ANIM_INVALID;
static int hovered=-1000,pressed=-1000;
void taskbar_feedback(int action){pressed=action;anim_cancel(press_anim);press_anim=anim_create(ANIM_BUTTON_PRESS,100);}
static const int pinned[]={6,5,8,4,3};
static int kind(int app){static const int k[NAPP]={15,1,13,14,9,ICON_KIND_EDITOR,10,11,4,3};return app>=0&&app<NAPP?k[app]:16;}
static int items(int* out){
    int n=0;out[n++]=ACT_START;out[n++]=ACT_SEARCH;
    for(int i=0;i<5;i++)out[n++]=pinned[i];
    for(int i=0;i<NAPP;i++)if(g_app[i].open){int found=0;for(int j=2;j<n;j++)if(out[j]==i)found=1;if(!found)out[n++]=i;}
    return n;
}
static void geometry(int n,int*x,int*tile){
    int spacing=theme_get_metric(METRIC_DOCK_ICON_SPACING);
    int base_size=theme_get_metric(METRIC_DOCK_ICON_SIZE);
    int total_w=n*(base_size+spacing)+spacing;
    if(total_w>VGA_W*90/100){
        int avail=VGA_W*90/100-spacing;
        tile[0]=avail/n-spacing; if(tile[0]<16)tile[0]=16;
    } else tile[0]=base_size;
    *x=(VGA_W-n*(tile[0]+spacing)-spacing)/2+spacing/2;
    if(*x<0)*x=0;
}
static int dock_y(void){return SCREEN_H-theme_get_metric(METRIC_DOCK_HEIGHT)-theme_get_metric(METRIC_DOCK_MARGIN_BOTTOM);}
static int dock_w(int n,int tile){
    int spacing=theme_get_metric(METRIC_DOCK_ICON_SPACING);
    return n*(tile+spacing)+spacing;
}
static int dock_magnify(int hovered_idx,int base_size,int dist){
    if(hovered_idx<0||!anim_is_active(hover_anim))return base_size;
    int factor=theme_get_metric(METRIC_DOCK_MAGNIFY_FACTOR);
    int prog=anim_get_progress(hover_anim);
    // Phase 7: 相邻图标连带放大 (decay=0.5, 按距离衰减)
    int decayed_factor=factor;
    if(dist>0){
        // decay^dist ≈ 1/(2^dist), 简化为整数运算
        int scale=1;
        for(int d=0;d<dist;d++)scale*=2;
        decayed_factor=100+(factor-100)/scale;
    }
    return base_size+(base_size*decayed_factor/100-base_size)*prog/1000;
}
void taskbar_init(void){}
void taskbar_get_rect(int*x,int*y,int*w,int*h){
    int list[NAPP+2],n=items(list),tile;geometry(n,x,&tile);
    int spacing=theme_get_metric(METRIC_DOCK_ICON_SPACING);
    *w=dock_w(n,tile);*y=dock_y();*h=theme_get_metric(METRIC_DOCK_HEIGHT);
    *x=(VGA_W-*w)/2;
}
void taskbar_draw(int mx,int my){
    int list[NAPP+2],n=items(list),x,tile;geometry(n,&x,&tile);
    int hit=taskbar_hit_action(mx,my);if(hit!=hovered){hovered=hit;anim_cancel(hover_anim);hover_anim=anim_create(ANIM_HOVER,120);}
    int spacing=theme_get_metric(METRIC_DOCK_ICON_SPACING);
    int dw=dock_w(n,tile),dx=(VGA_W-dw)/2,dy=dock_y(),dh=theme_get_metric(METRIC_DOCK_HEIGHT);
    uint8_t bg=theme_get_color_idx(COLOR_BG_TASKBAR),fg=theme_get_color_idx(COLOR_FG),accent=theme_get_color_idx(COLOR_ACCENT);
    uint8_t r,g,b;gfx_idx_rgb(bg,&r,&g,&b);
    int rad=theme_get_radius(RADIUS_PANEL_T);
    if(gfx_is_lfb())gfx_fill_round_rgb_alpha(dx,dy,dx+dw-1,dy+dh-1,rad,r,g,b,theme_get_surface_alpha());
    else gfx_fill_round_idx(dx,dy,dx+dw-1,dy+dh-1,rad,bg);
    uint8_t sr,sg,sb;gfx_idx_rgb(theme_get_color_idx(COLOR_SHADOW),&sr,&sg,&sb);
    if(gfx_is_lfb())gfx_fill_round_rgb_alpha(dx+2,dy+4,dx+dw-1,dy+dh+2,rad,sr,sg,sb,80);
    // Phase 7: 找到悬停图标索引用于相邻放大
    int hover_idx=-1;
    if(hovered>=0){
        for(int i=0;i<n;i++)if(list[i]==hovered){hover_idx=i;break;}
    }
    for(int i=0;i<n;i++){
        int xx=dx+spacing/2+i*(tile+spacing),act=list[i];
        int active=act==ACT_START?g_start_open:act>=0&&wm_get_focus()==act&&!g_app[act].minimized;
        int hover=mx>=xx&&mx<xx+tile&&my>=dy&&my<dy+dh;
        int size=tile;
        // Phase 7: 悬停图标及相邻图标连带放大
        if(hover_idx>=0){
            int dist=i-hover_idx;if(dist<0)dist=-dist;
            if(dist<=2)size=dock_magnify(act,tile,dist);
        }
        if(act==pressed&&anim_is_active(press_anim))size-=2;
        if(size<10)size=10;
        int ix=xx+(tile-size)/2,iy=dy+(dh-size)/2;
        if(active||hover){
            uint8_t hl=theme_get_color_idx(active?COLOR_ACCENT_SOFT:COLOR_HOVER);
            uint8_t hr,hg,hb;gfx_idx_rgb(hl,&hr,&hg,&hb);
            if(gfx_is_lfb())gfx_fill_round_rgb_alpha(xx,dy+2,xx+tile-1,dy+dh-3,6,hr,hg,hb,active?200:120);
            else gfx_fill_round_idx(xx,dy+2,xx+tile-1,dy+dh-3,6,hl);
        }
        if(act==ACT_START)draw_icon_big(16,ix,iy,size);
        else if(act==ACT_SEARCH)draw_icon_big(ICON_KIND_SEARCH,ix,iy,size);
        else draw_icon_big(kind(act),ix,iy,size);
        if(act>=0&&g_app[act].open){
            int dot_x=xx+tile/2,dot_y=dy+dh-4;
            gfx_fill_round_idx(dot_x-2,dot_y-1,dot_x+2,dot_y+1,1,active?accent:fg);
        }
    }
}
int taskbar_hit_action(int mx,int my){
    int list[NAPP+2],n=items(list),x,tile;geometry(n,&x,&tile);
    int spacing=theme_get_metric(METRIC_DOCK_ICON_SPACING);
    int dw=dock_w(n,tile),dx=(VGA_W-dw)/2,dy=dock_y(),dh=theme_get_metric(METRIC_DOCK_HEIGHT);
    if(my<dy||my>=dy+dh||mx<dx||mx>=dx+dw)return -1;
    for(int i=0;i<n;i++){
        int xx=dx+spacing/2+i*(tile+spacing);
        if(mx>=xx&&mx<xx+tile)return list[i];
    }
    return -1;
}
