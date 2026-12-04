// FSOS macOS-style Dock. Centered floating, semi-transparent acrylic + magnify.
// T1 (dock_hover_magnify): 五阶段放大状态机替代 anim_is_active 耦合, 修复放大不持续与跳变.
#include "taskbar.h"
#include "gfx.h"
#include "cjk.h"
#include "theme_api.h"
#include "shell.h"
#include "icon.h"
#include "syslog.h"
#include "sysconf.h"
#include "kb.h"
#include "idt.h"    // get_ticks() for tip timer

// T1-S1: 放大状态机五阶段枚举
typedef enum {
    PHASE_BASE = 0,
    PHASE_RISING,
    PHASE_HELD,
    PHASE_TRANSITION,
    PHASE_FALLING
} dock_phase_t;

// T1-S1: 放大状态机单例
typedef struct {
    dock_phase_t phase;
    int hovered_idx;
    int prev_hovered_idx;
    anim_id_t magnify_anim;
} dock_magnify_state;

// dock_macos_enhance T1: 工具提示计时状态
typedef struct {
    int      target_idx;       /* 当前计时目标索引，-1 表示无目标 */
    uint32_t hover_start_tick; /* 悬停开始时间戳 (get_ticks() 返回值) */
    int      visible;          /* 提示是否已达到阈值并可见 */
} tip_state_t;

static dock_magnify_state g_dock_state = {PHASE_BASE, -1, -1, ANIM_INVALID};
static tip_state_t g_tip = {-1, 0, 0};
static anim_id_t press_anim=ANIM_INVALID;
static int pressed=-1000;
static uint8_t pinned[13]={6,5,8,3};
static int pin_count=4, page=0;
static int blend_from[NAPP+4], blend_to[NAPP+4], blend_valid;
static int menu_open, menu_action, menu_selected, menu_x, menu_y, menu_w, menu_h, menu_error;
static int menu_keyboard, menu_last_mx, menu_last_my;
static int layout_list[NAPP+4], layout_count=-1, layout_width, layout_height;
static int visual_state[5*(NAPP+4)+24], visual_count;
static int visual_x, visual_y, visual_w, visual_h;
static int dirty_valid, dirty_x, dirty_y, dirty_w, dirty_h;
static void menu_update_pointer(int mx,int my);

// T1-S2: 命中滞回半宽 (desktop_perf_fix T1: 移除相邻连带放大常量)
#define DOCK_HYSTERESIS_PX  2

// dock_macos_enhance T1: 工具提示/分隔线/菜单行数常量
#define DOCK_TIP_THRESHOLD_MS  500   /* 工具提示阈值 (Q2 默认 500ms, spec DFX 4.1-5 区间 300~800ms) */
#define DOCK_MENU_ROWS_APP     6     /* 显示、最小化、关闭、固定、左移、右移 */
#define DOCK_MENU_ROWS_SYS     1     /* 系统项右键菜单行数: 打开 */
#define DOCK_DIVIDER_W         1     /* 分隔线宽度 (像素) */
#define DOCK_DIVIDER_ALPHA     80    /* 分隔线半透明度 (LFB 模式) */

void taskbar_feedback(int action){pressed=action;anim_cancel(press_anim);press_anim=anim_create(ANIM_BUTTON_PRESS,100);}
static int kind(int app){static const int k[NAPP]={15,1,13,14,9,ICON_KIND_EDITOR,10,11,4,3,2,ICON_KIND_LOCK,14,4,4,4,4};return app>=0&&app<NAPP?k[app]:app==ACT_TERMINAL?4:16;}
static int pin_id(int action){return action==ACT_TERMINAL?8:(action==4?5:action);}
static int pin_index(int app){app=pin_id(app);for(int i=0;i<pin_count;i++)if(pinned[i]==app)return i;return -1;}
int taskbar_is_pinned(int app){return pin_index(app)>=0;}
static int all_items(int* out){
    int n=0;out[n++]=ACT_START;out[n++]=ACT_SEARCH;
    for(int i=0;i<pin_count;i++)out[n++]=pinned[i]==8?ACT_TERMINAL:pinned[i];
    for(int i=0;i<NAPP;i++)if(i!=4&&g_app[i].open){int found=0;for(int j=2;j<n;j++)if(out[j]==i)found=1;if(!found)out[n++]=i;}
    return n;
}
/* Below 24px per item, use pages with always reachable arrow buttons. */
static int page_capacity(void){int s=theme_get_metric(METRIC_DOCK_ICON_SPACING);int n=(VGA_W*90/100-s)/(24+s);return n<4?4:n;}
static int items(int* out){
    int full[NAPP+4],n=all_items(full),cap=page_capacity();
    if(n<=cap){page=0;for(int i=0;i<n;i++)out[i]=full[i];return n;}
    int span=cap-2,max_page=(n-1)/span;if(page>max_page)page=max_page;if(page<0)page=0;
    int count=0;out[count++]=ACT_DOCK_PREV;
    for(int i=page*span;i<n&&i<(page+1)*span;i++)out[count++]=full[i];
    out[count++]=ACT_DOCK_NEXT;return count;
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
// dock_macos_enhance T4: 计算分隔线 x 坐标; -1 = 无需绘制
static int dock_divider_x(int n,const int* list,int dx,int spacing,int tile){
    int fixed_end=-1,run_start=-1;
    for(int i=0;i<n;i++){
        int act=list[i];
        if(act==ACT_DOCK_PREV||act==ACT_DOCK_NEXT)continue;
        int is_sys=(act==ACT_START||act==ACT_SEARCH);
        /* Pin 8 is represented by ACT_TERMINAL; a legacy slot-8 window is
         * still a separate running item, not another fixed launcher. */
        int is_pinned=act!=8&&taskbar_is_pinned(act);
        if(is_pinned||is_sys) fixed_end=i;
        else if(act>=0&&act<NAPP&&g_app[act].open){ if(run_start<0)run_start=i; }
    }
    if(run_start<0||fixed_end<0||run_start!=fixed_end+1) return -1;
    return dx+run_start*(tile+spacing);
}
// dock_macos_enhance T4: 绘制固定区/运行区分隔线
static void dock_draw_divider(int dx,int dy,int dh,int n,const int* list){
    int spacing=theme_get_metric(METRIC_DOCK_ICON_SPACING);
    int tile,unused_x;geometry(n,&unused_x,&tile);
    int x=dock_divider_x(n,list,dx,spacing,tile);
    if(x<0) return;
    int y0=dy+dh/4,y1=dy+dh*3/4;
    if(gfx_is_lfb()){
        uint8_t br,bg,bb;gfx_idx_rgb(theme_get_color_idx(COLOR_BORDER),&br,&bg,&bb);
        gfx_fill_round_rgb_alpha(x,y0,x+DOCK_DIVIDER_W-1,y1,0,br,bg,bb,DOCK_DIVIDER_ALPHA);
    } else {
        gfx_fill_idx(x,y0,x+DOCK_DIVIDER_W-1,y1,theme_get_color_idx(COLOR_BORDER));
    }
}
static const char* action_name(int action){
    if(action==ACT_START)return "应用";
    if(action==ACT_SEARCH)return "搜索";
    if(action==ACT_TERMINAL)return "终端";
    if(action==ACT_DOCK_PREV)return "上一页";
    if(action==ACT_DOCK_NEXT)return "下一页";
    return action>=0&&action<NAPP&&g_app[action].name?g_app[action].name:"应用";
}
static int text_height(void){int h=theme_get_font_h(FONT_TOKEN_BODY);return h<16?16:h;}
static int tooltip_rect(int* x,int* y,int* w,int* h){
    if(!g_tip.visible||menu_open)return 0;
    int list[NAPP+4],n=items(list),i=g_dock_state.hovered_idx,tile,unused;
    if(i<0||i>=n)return 0;geometry(n,&unused,&tile);
    int spacing=theme_get_metric(METRIC_DOCK_ICON_SPACING),dw=dock_w(n,tile);
    *w=cjk_ui_text_w(action_name(list[i]))+20;if(*w>VGA_W-8)*w=VGA_W-8;
    *h=text_height()+12;
    *x=(VGA_W-dw)/2+spacing/2+i*(tile+spacing)+tile/2-*w/2;
    if(*x<4)*x=4;if(*x+*w>VGA_W-4)*x=VGA_W-4-*w;
    int factor=theme_get_metric(METRIC_DOCK_MAGNIFY_FACTOR);if(factor>200)factor=200;
    int lift=(tile*factor/100-theme_get_metric(METRIC_DOCK_HEIGHT))/2;if(lift<0)lift=0;
    *y=dock_y()-lift-*h-8;if(*y<0)*y=0;return 1;
}
static void rect_union(int*x,int*y,int*w,int*h,int bx,int by,int bw,int bh){
    int right=*x+*w,bottom=*y+*h;
    if(bx<*x)*x=bx;if(by<*y)*y=by;
    if(bx+bw>right)right=bx+bw;if(by+bh>bottom)bottom=by+bh;
    *w=right-*x;*h=bottom-*y;
}
static void dirty_add(int x,int y,int w,int h){
    if(w<=0||h<=0)return;
    if(!dirty_valid){dirty_x=x;dirty_y=y;dirty_w=w;dirty_h=h;dirty_valid=1;}
    else rect_union(&dirty_x,&dirty_y,&dirty_w,&dirty_h,x,y,w,h);
}
int taskbar_take_dirty(int*x,int*y,int*w,int*h){
    if(!dirty_valid)return 0;
    *x=dirty_x;*y=dirty_y;*w=dirty_w;*h=dirty_h;dirty_valid=0;return 1;
}

// T1-S2: 统一尺寸计算纯函数 (desktop_perf_fix T1: 严格仅悬停图标放大, 非悬停/非 prev 恒 base)
static int dock_size_for(int i,int hovered,int prev,dock_phase_t phase,int progress,int base,int factor){
    if(phase==PHASE_BASE) return base;
    int magnified=base*factor/100;
    int size=base;
    if(i==hovered){
        size=base+(magnified-base)*progress/1000;
    } else if(prev>=0 && i==prev && prev!=hovered){
        size=base+(magnified-base)*(1000-progress)/1000;
    }
    if(size!=base && i!=hovered && !(prev>=0&&i==prev))
        syslog(SYSLOG_WARN,"dock: crosstalk i=%d hovered=%d prev=%d size=%d base=%d",i,hovered,prev,size,base);
    if(size<base){syslog(SYSLOG_WARN,"dock: size clamp i=%d raw=%d base=%d",i,size,base);size=base;}
    if(size>base*2){syslog(SYSLOG_WARN,"dock: size clamp i=%d raw=%d base=%d",i,size,base);size=base*2;}
    return size;
}

static int dock_blend(int i){
    int p=g_dock_state.magnify_anim!=ANIM_INVALID?anim_get_progress(g_dock_state.magnify_anim):1000;
    return blend_from[i]+(blend_to[i]-blend_from[i])*p/1000;
}
static int dock_render_size(int i,int base,int factor){
    if(!blend_valid)return dock_size_for(i,g_dock_state.hovered_idx,g_dock_state.prev_hovered_idx,g_dock_state.phase,1000,base,factor);
    if(factor<100)factor=100;if(factor>200)factor=200;
    return base+(base*factor/100-base)*dock_blend(i)/1000;
}

// T1-S3: 命中变更驱动阶段流转
static void dock_state_on_hit_change(int new_hit_idx){
    if(new_hit_idx==g_dock_state.hovered_idx) return;
    /* Retarget from the current interpolated sizes, even mid-transition. */
    for(int i=0;i<NAPP+4;i++)blend_from[i]=blend_valid?dock_blend(i):0;
    for(int i=0;i<NAPP+4;i++)blend_to[i]=i==new_hit_idx?1000:0;
    blend_valid=1;
    dock_phase_t old_phase=g_dock_state.phase;
    if(g_dock_state.phase==PHASE_BASE){
        g_dock_state.prev_hovered_idx=-1;
        g_dock_state.hovered_idx=new_hit_idx;
        g_dock_state.phase=PHASE_RISING;
        g_dock_state.magnify_anim=anim_create(ANIM_HOVER,120);
    } else if(g_dock_state.phase==PHASE_RISING||g_dock_state.phase==PHASE_HELD){
        if(new_hit_idx>=0){
            g_dock_state.prev_hovered_idx=g_dock_state.hovered_idx;
            g_dock_state.hovered_idx=new_hit_idx;
            g_dock_state.phase=PHASE_TRANSITION;
            anim_cancel(g_dock_state.magnify_anim);
            g_dock_state.magnify_anim=anim_create(ANIM_HOVER,120);
        } else {
            g_dock_state.prev_hovered_idx=g_dock_state.hovered_idx;
            g_dock_state.hovered_idx=-1;
            g_dock_state.phase=PHASE_FALLING;
            anim_cancel(g_dock_state.magnify_anim);
            g_dock_state.magnify_anim=anim_create(ANIM_HOVER,120);
        }
    } else if(g_dock_state.phase==PHASE_TRANSITION){
        if(new_hit_idx>=0){
            g_dock_state.prev_hovered_idx=g_dock_state.hovered_idx;
            g_dock_state.hovered_idx=new_hit_idx;
            anim_cancel(g_dock_state.magnify_anim);
            g_dock_state.magnify_anim=anim_create(ANIM_HOVER,120);
        } else {
            g_dock_state.prev_hovered_idx=g_dock_state.hovered_idx;
            g_dock_state.hovered_idx=-1;
            g_dock_state.phase=PHASE_FALLING;
            anim_cancel(g_dock_state.magnify_anim);
            g_dock_state.magnify_anim=anim_create(ANIM_HOVER,120);
        }
    } else if(g_dock_state.phase==PHASE_FALLING){
        if(new_hit_idx>=0){
            g_dock_state.prev_hovered_idx=-1;
            g_dock_state.hovered_idx=new_hit_idx;
            g_dock_state.phase=PHASE_RISING;
            anim_cancel(g_dock_state.magnify_anim);
            g_dock_state.magnify_anim=anim_create(ANIM_HOVER,120);
        }
    }
    if(g_dock_state.phase!=old_phase)
        syslog(SYSLOG_DEBUG,"dock: phase %d->%d hovered=%d prev=%d",old_phase,g_dock_state.phase,g_dock_state.hovered_idx,g_dock_state.prev_hovered_idx);
}

// T1-S4: 每帧推进阶段
static void dock_state_tick(void){
    if(g_dock_state.phase==PHASE_BASE||g_dock_state.phase==PHASE_HELD) return;
    if(g_dock_state.magnify_anim!=ANIM_INVALID && anim_is_active(g_dock_state.magnify_anim)) return;
    if(g_dock_state.phase==PHASE_RISING){
        g_dock_state.phase=PHASE_HELD;
        g_dock_state.prev_hovered_idx=-1;
        g_dock_state.magnify_anim=ANIM_INVALID;
    } else if(g_dock_state.phase==PHASE_TRANSITION){
        g_dock_state.phase=PHASE_HELD;
        g_dock_state.prev_hovered_idx=-1;
        g_dock_state.magnify_anim=ANIM_INVALID;
    } else if(g_dock_state.phase==PHASE_FALLING){
        g_dock_state.phase=PHASE_BASE;
        g_dock_state.hovered_idx=-1;
        g_dock_state.prev_hovered_idx=-1;
        g_dock_state.magnify_anim=ANIM_INVALID;
    }
}

// dock_macos_enhance T2: 重置工具提示计时器至无目标状态
static void tip_reset(void){
    g_tip.target_idx=-1;
    g_tip.hover_start_tick=0;
    g_tip.visible=0;
}

// dock_macos_enhance T2: 工具提示计时器更新 (每帧由 taskbar_draw 调用)
static void tip_update(int hit_idx){
    if(hit_idx<0){
        if(g_tip.target_idx>=0){
            g_tip.target_idx=-1;
            g_tip.visible=0;
        }
        return;
    }
    if(hit_idx!=g_tip.target_idx){
        g_tip.target_idx=hit_idx;
        g_tip.hover_start_tick=get_ticks();
        g_tip.visible=0;
        syslog(SYSLOG_DEBUG,"dock: tip timer start idx=%d",hit_idx);
    } else if(!g_tip.visible){
        if(get_ticks()-g_tip.hover_start_tick>=DOCK_TIP_THRESHOLD_MS){
            g_tip.visible=1;
            syslog(SYSLOG_DEBUG,"dock: tip visible idx=%d",hit_idx);
        }
    }
}

// T2-S1: 判定鼠标是否在 hovered_idx 的滞回区内
static int taskbar_in_hysteresis(int mx,int my,int hovered_idx){
    if(hovered_idx<0) return 0;
    int list[NAPP+4],n=items(list),x,tile;geometry(n,&x,&tile);
    if(hovered_idx>=n)return 0;
    int spacing=theme_get_metric(METRIC_DOCK_ICON_SPACING);
    int dw=dock_w(n,tile),dx=(VGA_W-dw)/2,dy=dock_y(),dh=theme_get_metric(METRIC_DOCK_HEIGHT);
    int xx=dx+spacing/2+hovered_idx*(tile+spacing);
    int hx=xx-DOCK_HYSTERESIS_PX,hy=dy-DOCK_HYSTERESIS_PX;
    int hw=tile+2*DOCK_HYSTERESIS_PX,hh=dh+2*DOCK_HYSTERESIS_PX;
    return mx>=hx && mx<hx+hw && my>=hy && my<hy+hh;
}

// T2-S2: 滞回命中解析
static int dock_resolve_hit(int mx,int my){
    int list[NAPP+4],n=items(list),x,tile;geometry(n,&x,&tile);
    int spacing=theme_get_metric(METRIC_DOCK_ICON_SPACING);
    int dw=dock_w(n,tile),dx=(VGA_W-dw)/2,dy=dock_y(),dh=theme_get_metric(METRIC_DOCK_HEIGHT);
    int raw_hit=-1;
    if(!(my<dy||my>=dy+dh||mx<dx||mx>=dx+dw)){
        for(int i=0;i<n;i++){
            int xx=dx+spacing/2+i*(tile+spacing);
            if(mx>=xx&&mx<xx+tile){raw_hit=i;break;}
        }
    }
    if(raw_hit==g_dock_state.hovered_idx) return raw_hit;
    if(my<dy||my>=dy+dh){
        int i=g_dock_state.hovered_idx;
        if(i>=0&&i<n){
            int size=dock_render_size(i,tile,theme_get_metric(METRIC_DOCK_MAGNIFY_FACTOR));
            int ix=dx+spacing/2+i*(tile+spacing)+(tile-size)/2,iy=dy+(dh-size)/2;
            if(mx>=ix&&mx<ix+size&&my>=iy&&my<iy+size)return i;
        }
        return -1;
    }
    if(g_dock_state.hovered_idx>=0 && taskbar_in_hysteresis(mx,my,g_dock_state.hovered_idx)){
        /* Holding at an icon boundary is normal; logging each frame would
         * keep the log dirty and trigger disk writes while the pointer rests. */
        return g_dock_state.hovered_idx;
    }
    if(raw_hit>=0)
        syslog(SYSLOG_DEBUG,"dock: hit change %d->%d",g_dock_state.hovered_idx,raw_hit);
    return raw_hit;
}

void taskbar_init(void){
    static const uint8_t defaults[]={6,5,8,3};
    sysconf_t* c=sysconf();int valid=c&&c->dock_version==0xD1&&c->dock_count<=13;
    if(valid)for(int i=0;i<c->dock_count;i++){
        if(c->dock_apps[i]>=13)valid=0;
        for(int j=0;j<i;j++)if(c->dock_apps[j]==c->dock_apps[i])valid=0;
    }
    int count=valid?c->dock_count:4,migrated=0;
    pin_count=0;
    for(int i=0;i<count;i++){
        int old=valid?c->dock_apps[i]:defaults[i],app=pin_id(old),found=0;
        for(int j=0;j<pin_count;j++)if(pinned[j]==app)found=1;
        if(app!=old||found)migrated=1;
        if(!found)pinned[pin_count++]=(uint8_t)app;
    }
    // An old DevStudio pin becomes the single VS Code status entry. A failed
    // disk write does not bring the removed launcher back during this session.
    if(valid&&migrated&&sysconf_save_dock(pinned,pin_count)!=0)
        syslog(SYSLOG_WARN,"dock: migrated legacy development pins in memory; save failed");
    page=0;taskbar_session_reset();
}
void taskbar_session_reset(void){
    if(g_dock_state.magnify_anim!=ANIM_INVALID)
        anim_cancel(g_dock_state.magnify_anim);
    g_dock_state.phase=PHASE_BASE;
    g_dock_state.hovered_idx=-1;
    g_dock_state.prev_hovered_idx=-1;
    g_dock_state.magnify_anim=ANIM_INVALID;
    blend_valid=0;menu_open=0;menu_error=0;
    layout_count=-1;
    anim_cancel(press_anim);press_anim=ANIM_INVALID;pressed=-1000;
    tip_reset();
}
void taskbar_get_rect(int*x,int*y,int*w,int*h){
    int list[NAPP+4],n=items(list),tile;geometry(n,x,&tile);
    int spacing=theme_get_metric(METRIC_DOCK_ICON_SPACING);
    *w=dock_w(n,tile);*y=dock_y();*h=theme_get_metric(METRIC_DOCK_HEIGHT);
    *x=(VGA_W-*w)/2;
}
int taskbar_get_magnify_active(void){
    return g_dock_state.phase!=PHASE_BASE||menu_open;
}
void taskbar_get_magnify_rect(int*x,int*y,int*w,int*h){
    int list[NAPP+4],n=items(list),xx,tile;geometry(n,&xx,&tile);
    int spacing=theme_get_metric(METRIC_DOCK_ICON_SPACING);
    int dw=dock_w(n,tile),dx=(VGA_W-dw)/2,dy=dock_y(),dh=theme_get_metric(METRIC_DOCK_HEIGHT);
    int rx=dx,ry=dy,rw=dw,rh=dh+3; /* translucent shadow extends below panel */
    if(g_dock_state.phase!=PHASE_BASE){
        int factor=theme_get_metric(METRIC_DOCK_MAGNIFY_FACTOR);
        for(int i=0;i<n;i++){
            int size=dock_render_size(i,tile,factor);
            int ix=dx+spacing/2+i*(tile+spacing)+(tile-size)/2;
            int iy=dy+(dh-size)/2;
            int x1=ix+size,y1=iy+size;
            int rx1=rx+rw,ry1=ry+rh;
            if(ix<rx)rx=ix;
            if(iy<ry)ry=iy;
            if(x1>rx1)rx1=x1;
            if(y1>ry1)ry1=y1;
            rw=rx1-rx;rh=ry1-ry;
        }
    }
    int tx,ty,tw,th;if(tooltip_rect(&tx,&ty,&tw,&th))rect_union(&rx,&ry,&rw,&rh,tx,ty,tw,th);
    if(menu_open)rect_union(&rx,&ry,&rw,&rh,menu_x,menu_y,menu_w,menu_h);
    int div_x=dock_divider_x(n,list,dx,spacing,tile);
    if(div_x>=0) rect_union(&rx,&ry,&rw,&rh,div_x,dy+dh/4,DOCK_DIVIDER_W,dh/2);
    *x=rx;*y=ry;*w=rw;*h=rh;
}
int taskbar_update(int mx,int my){
    int list[NAPP+4],n=items(list),x,tile;geometry(n,&x,&tile);
    int changed=n!=layout_count||layout_width!=VGA_W||layout_height!=SCREEN_H;
    for(int i=0;!changed&&i<n;i++)if(list[i]!=layout_list[i])changed=1;
    if(changed){
        anim_cancel(g_dock_state.magnify_anim);
        g_dock_state.phase=PHASE_BASE;g_dock_state.hovered_idx=-1;
        g_dock_state.prev_hovered_idx=-1;g_dock_state.magnify_anim=ANIM_INVALID;
        blend_valid=0;tip_reset();
        int menu_visible=0;
        for(int i=0;i<n;i++){layout_list[i]=list[i];if(list[i]==menu_action)menu_visible=1;}
        if(menu_open&&!menu_visible)taskbar_context_close();
        layout_count=n;layout_width=VGA_W;layout_height=SCREEN_H;
    }
    int hit_idx=menu_open?g_dock_state.hovered_idx:dock_resolve_hit(mx,my);
    dock_state_tick();
    dock_state_on_hit_change(hit_idx);
    if(menu_open)tip_reset();else tip_update(hit_idx);
    menu_update_pointer(mx,my);
    int state[5*(NAPP+4)+24],count=0;
    int spacing=theme_get_metric(METRIC_DOCK_ICON_SPACING),dy=dock_y();
    int dh=theme_get_metric(METRIC_DOCK_HEIGHT),dx=(VGA_W-dock_w(n,tile))/2;
    int factor=theme_get_metric(METRIC_DOCK_MAGNIFY_FACTOR),focus=wm_get_focus();
    state[count++]=n;state[count++]=tile;state[count++]=spacing;
    state[count++]=g_tip.visible;state[count++]=g_tip.target_idx;
    state[count++]=menu_open;state[count++]=menu_action;
    state[count++]=menu_selected;state[count++]=menu_error;
    state[count++]=menu_x;state[count++]=menu_y;state[count++]=menu_w;state[count++]=menu_h;
    if(menu_open){
        int live=menu_action>=0&&menu_action<NAPP&&g_app[menu_action].open;
        state[count++]=live?1+g_app[menu_action].minimized:0;
        state[count++]=pin_index(menu_action);state[count++]=pin_count;
    }
    for(int i=0;i<n;i++){
        int act=list[i],xx=dx+spacing/2+i*(tile+spacing);
        int size=dock_render_size(i,tile,factor);
        if(act==pressed&&anim_is_active(press_anim))size-=2;
        state[count++]=act;state[count++]=size;
        state[count++]=act>=0&&act<NAPP&&g_app[act].open;
        state[count++]=act==ACT_START?g_start_open:act>=0&&act<NAPP&&g_app[act].open&&!g_app[act].minimized&&focus==act;
        state[count++]=mx>=xx&&mx<xx+tile&&my>=dy&&my<dy+dh;
    }
    int rx,ry,rw,rh;taskbar_get_magnify_rect(&rx,&ry,&rw,&rh);
    changed=count!=visual_count||rx!=visual_x||ry!=visual_y||rw!=visual_w||rh!=visual_h;
    for(int i=0;!changed&&i<count;i++)if(state[i]!=visual_state[i])changed=1;
    if(changed){
        if(visual_count)dirty_add(visual_x,visual_y,visual_w,visual_h);
        dirty_add(rx,ry,rw,rh);
        for(int i=0;i<count;i++)visual_state[i]=state[i];
        visual_count=count;visual_x=rx;visual_y=ry;visual_w=rw;visual_h=rh;
    }
    return changed;
}
void taskbar_draw(int mx,int my){
    taskbar_update(mx,my);
    int list[NAPP+4],n=items(list),x,tile;geometry(n,&x,&tile);
    int spacing=theme_get_metric(METRIC_DOCK_ICON_SPACING);
    int dw=dock_w(n,tile),dx=(VGA_W-dw)/2,dy=dock_y(),dh=theme_get_metric(METRIC_DOCK_HEIGHT);
    uint8_t bg=theme_get_color_idx(COLOR_BG_TASKBAR),fg=theme_get_color_idx(COLOR_FG),accent=theme_get_color_idx(COLOR_ACCENT);
    uint8_t r,g,b;gfx_idx_rgb(bg,&r,&g,&b);
    int rad=theme_get_radius(RADIUS_PANEL_T);
    if(gfx_is_lfb())gfx_fill_round_rgb_alpha(dx,dy,dx+dw-1,dy+dh-1,rad,r,g,b,theme_get_surface_alpha());
    else gfx_fill_round_idx(dx,dy,dx+dw-1,dy+dh-1,rad,bg);
    uint8_t sr,sg,sb;gfx_idx_rgb(theme_get_color_idx(COLOR_SHADOW),&sr,&sg,&sb);
    if(gfx_is_lfb())gfx_fill_round_rgb_alpha(dx+2,dy+4,dx+dw-1,dy+dh+2,rad,sr,sg,sb,80);
    int factor=theme_get_metric(METRIC_DOCK_MAGNIFY_FACTOR);
    for(int i=0;i<n;i++){
        int xx=dx+spacing/2+i*(tile+spacing),act=list[i];
        int active=act==ACT_START?g_start_open:act>=0&&act<NAPP&&g_app[act].open&&wm_get_focus()==act&&!g_app[act].minimized;
        int hover=mx>=xx&&mx<xx+tile&&my>=dy&&my<dy+dh;
        int size=dock_render_size(i,tile,factor);
        if(act==pressed&&anim_is_active(press_anim))size-=2;
        if(size<10)size=10;
        int ix=xx+(tile-size)/2,iy=dy+(dh-size)/2;
        if(active||hover){
            uint8_t hl=theme_get_color_idx(active?COLOR_ACCENT_SOFT:COLOR_HOVER);
            uint8_t hr,hg,hb;gfx_idx_rgb(hl,&hr,&hg,&hb);
            if(gfx_is_lfb())gfx_fill_round_rgb_alpha(xx,dy+2,xx+tile-1,dy+dh-3,6,hr,hg,hb,active?200:120);
            else gfx_fill_round_idx(xx,dy+2,xx+tile-1,dy+dh-3,6,hl);
        }
        if(act==ACT_DOCK_PREV||act==ACT_DOCK_NEXT){
            int cx=xx+tile/2,cy=dy+dh/2,d=act==ACT_DOCK_PREV?-1:1;
            for(int k=0;k<6;k++){gfx_fill_idx(cx+d*k,cy-5+k,cx+d*k+1,cy-5+k,fg);gfx_fill_idx(cx+d*k,cy+5-k,cx+d*k+1,cy+5-k,fg);}
        }
        else if(act==ACT_START)draw_icon_big(16,ix,iy,size);
        else if(act==ACT_SEARCH)draw_icon_big(ICON_KIND_SEARCH,ix,iy,size);
        else draw_icon_big(kind(act),ix,iy,size);
        if(act>=0&&g_app[act].open){
            int dot_x=xx+tile/2,dot_y=dy+dh-4;
            gfx_fill_round_idx(dot_x-2,dot_y-1,dot_x+2,dot_y+1,1,active?accent:fg);
        }
    }
    dock_draw_divider(dx,dy,dh,n,list);
    int tx,ty,tw,th;if(tooltip_rect(&tx,&ty,&tw,&th)){
        uint8_t tip=theme_get_color_idx(COLOR_BG_MENU);
        gfx_fill_round_idx(tx,ty,tx+tw-1,ty+th-1,6,tip);
        cjk_ui_text_ellipsis(tx+10,ty+6,action_name(list[g_dock_state.hovered_idx]),tw-20,fg,tip);
    }
}
int taskbar_hit_action(int mx,int my){
    int list[NAPP+4],n=items(list),x,tile;geometry(n,&x,&tile);
    int spacing=theme_get_metric(METRIC_DOCK_ICON_SPACING);
    int dw=dock_w(n,tile),dx=(VGA_W-dw)/2,dy=dock_y(),dh=theme_get_metric(METRIC_DOCK_HEIGHT);
    /* Keep neighboring launch targets stable while the hovered icon expands. */
    if(my>=dy&&my<dy+dh&&mx>=dx&&mx<dx+dw){
        for(int i=0;i<n;i++){
            int xx=dx+spacing/2+i*(tile+spacing);
            if(mx>=xx&&mx<xx+tile)return list[i];
        }
    }
    for(int i=n-1;i>=0;i--){
        int size=dock_render_size(i,tile,theme_get_metric(METRIC_DOCK_MAGNIFY_FACTOR));
        int ix=dx+spacing/2+i*(tile+spacing)+(tile-size)/2,iy=dy+(dh-size)/2;
        if(mx>=ix&&mx<ix+size&&my>=iy&&my<iy+size)return list[i];
    }
    return -1;
}

int taskbar_pin(int app,int on){
    app=pin_id(app);if(app<0||app>=13)return -1;
    int at=pin_index(app);if((at>=0)==!!on)return 0;
    uint8_t next[13];int count=0;
    for(int i=0;i<pin_count;i++)if(pinned[i]!=app)next[count++]=pinned[i];
    if(on){if(count>=13)return -1;next[count++]=(uint8_t)app;}
    if(sysconf_save_dock(next,count)!=0)return -1;
    pin_count=count;for(int i=0;i<count;i++)pinned[i]=next[i];
    taskbar_session_reset();return 0;
}
int taskbar_move(int app,int direction){
    int at=pin_index(app),to=at+(direction<0?-1:1);
    if(!direction||at<0||to<0||to>=pin_count)return -1;
    uint8_t next[13];for(int i=0;i<pin_count;i++)next[i]=pinned[i];
    uint8_t swap=next[at];next[at]=next[to];next[to]=swap;
    if(sysconf_save_dock(next,pin_count)!=0)return -1;
    for(int i=0;i<pin_count;i++)pinned[i]=next[i];
    taskbar_session_reset();return 0;
}
int taskbar_scroll(int direction){
    int list[NAPP+4],n=all_items(list),cap=page_capacity();
    if(n<=cap||!direction)return 0;
    int pages=(n+cap-3)/(cap-2);page=(page+(direction<0?-1:1)+pages)%pages;
    taskbar_session_reset();return 1;
}
int taskbar_item_rect(int action,int*x,int*y,int*w,int*h){
    int list[NAPP+4],n=items(list),tile,unused;geometry(n,&unused,&tile);
    int spacing=theme_get_metric(METRIC_DOCK_ICON_SPACING);
    for(int i=0;i<n;i++)if(list[i]==action){
        *x=(VGA_W-dock_w(n,tile))/2+spacing/2+i*(tile+spacing);
        *y=dock_y();*w=tile;*h=theme_get_metric(METRIC_DOCK_HEIGHT);return 1;
    }
    return 0;
}
// dock_macos_enhance T8: 查询指定 action 对应 Dock 图标的中心坐标
int taskbar_item_center(int action,int* cx,int* cy){
    int list[NAPP+4],n=items(list),tile,unused;geometry(n,&unused,&tile);
    int spacing=theme_get_metric(METRIC_DOCK_ICON_SPACING);
    int dw=dock_w(n,tile),dx=(VGA_W-dw)/2,dy=dock_y(),dh=theme_get_metric(METRIC_DOCK_HEIGHT);
    for(int i=0;i<n;i++)if(list[i]==action){
        *cx=dx+spacing/2+i*(tile+spacing)+tile/2;
        *cy=dy+dh/2;
        return 1;
    }
    return 0;
}
// dock_macos_enhance T8: Phase 2 预留空实现
void taskbar_autohide_set_enabled(int enabled){(void)enabled;}
int taskbar_autohide_get_enabled(void){return 0;}
int taskbar_autohide_is_hidden(void){return 0;}
void taskbar_autohide_tick(int mx,int my){(void)mx;(void)my;}
static int menu_row_h(void){
    int h=text_height()+12,limit=(SCREEN_H-16)/8;
    if(h>limit)h=limit;if(h<text_height())h=text_height();return h;
}
// dock_macos_enhance T5: 当前右键菜单条目行数
static int menu_row_count(void){
    if(menu_action==ACT_START||menu_action==ACT_SEARCH) return DOCK_MENU_ROWS_SYS;
    return DOCK_MENU_ROWS_APP;
}
static int menu_enabled(int row){
    int rows=menu_row_count();
    if(row<0||row>=rows) return 0;
    if(row==0) return 1;
    int live=menu_action>=0&&menu_action<NAPP&&g_app[menu_action].open;
    if(row==1)return live&&!g_app[menu_action].minimized;
    if(row==2)return live;
    if(row==3)return pin_id(menu_action)>=0&&pin_id(menu_action)<13;
    int at=pin_index(menu_action);
    if(row==4)return at>0;
    if(row==5)return at>=0&&at+1<pin_count;
    return 0;
}
static const char* menu_label(int row){
    int rows=menu_row_count();
    if(row<0||row>=rows) return "";
    if(row==0){
        if(menu_action==ACT_START||menu_action==ACT_SEARCH) return "打开";
        return menu_action>=0&&menu_action<NAPP&&g_app[menu_action].open?"显示窗口":"打开应用";
    }
    if(row==1)return "最小化";
    if(row==2)return "关闭窗口";
    if(row==3)return taskbar_is_pinned(menu_action)?"从 Dock 移除":"固定到 Dock";
    if(row==4)return "向左移动";
    return "向右移动";
}
int taskbar_context_open(int mx,int my){
    int action=taskbar_hit_action(mx,my);menu_open=0;
    if(action<0&&action!=ACT_TERMINAL&&action!=ACT_START&&action!=ACT_SEARCH)return 0;
    menu_action=action;menu_selected=0;menu_error=0;
    menu_keyboard=0;menu_last_mx=mx;menu_last_my=my;
    menu_w=cjk_ui_text_w("无法保存，请稍后重试")+24;if(menu_w<190)menu_w=190;
    if(menu_w>VGA_W-8)menu_w=VGA_W-8;
    menu_h=menu_row_h()*(menu_row_count()+2)+8;
    menu_x=mx-menu_w/2;if(menu_x<4)menu_x=4;
    if(menu_x+menu_w>VGA_W-4)menu_x=VGA_W-4-menu_w;
    menu_y=dock_y()-menu_h-8;if(menu_y<4)menu_y=4;
    menu_open=1;return 1;
}
int taskbar_context_is_open(void){return menu_open;}
void taskbar_context_close(void){menu_open=0;menu_error=0;}
static int menu_hit_row(int mx,int my){
    if(mx<menu_x+4||mx>=menu_x+menu_w-4)return -1;
    int top=menu_y+4+menu_row_h(),rows=menu_row_count();
    if(my<top||my>=top+rows*menu_row_h())return -1;
    return (my-top)/menu_row_h();
}
static void menu_update_pointer(int mx,int my){
    if(!menu_open)return;
    if(mx!=menu_last_mx||my!=menu_last_my){
        menu_keyboard=0;menu_last_mx=mx;menu_last_my=my;
        int hover=menu_hit_row(mx,my);if(hover>=0)menu_selected=hover;
    }
}
void taskbar_context_draw(int mx,int my){
    if(!menu_open)return;
    uint8_t bg=theme_get_color_idx(COLOR_BG_MENU),fg=theme_get_color_idx(COLOR_FG);
    gfx_fill_round_idx(menu_x,menu_y,menu_x+menu_w-1,menu_y+menu_h-1,8,bg);
    int row_h=menu_row_h(),hover=menu_hit_row(mx,my),pad=(row_h-text_height())/2;
    menu_update_pointer(mx,my);
    int selected_row=!menu_keyboard&&hover>=0?hover:menu_selected;
    cjk_ui_text_ellipsis(menu_x+12,menu_y+4+pad,action_name(menu_action),menu_w-24,fg,bg);
    int rows=menu_row_count();
    for(int row=0;row<rows;row++){
        int enabled=menu_enabled(row),selected=selected_row==row;
        int y=menu_y+4+(row+1)*row_h;
        uint8_t fill=enabled&&selected?theme_get_color_idx(COLOR_ACCENT_SOFT):bg;
        uint8_t ink=enabled?fg:theme_get_color_idx(COLOR_FG_SOFT);
        gfx_fill_round_idx(menu_x+4,y,menu_x+menu_w-5,y+row_h-1,4,fill);
        cjk_ui_text_ellipsis(menu_x+12,y+pad,menu_label(row),menu_w-24,ink,fill);
    }
    const char* hint=menu_error?"无法保存，请稍后重试":"方向键选择 · 回车确认";
    cjk_ui_text_ellipsis(menu_x+12,menu_y+4+(rows+1)*row_h+pad,hint,menu_w-24,
        theme_get_color_idx(menu_error?COLOR_DANGER:COLOR_FG_SOFT),bg);
}
static int menu_activate(int row,int* app){
    if(!menu_enabled(row))return DOCK_CMD_NONE;
    if(app)*app=menu_action;
    if(row==0){menu_open=0;return DOCK_CMD_LAUNCH;}
    if(row==1){menu_open=0;return DOCK_CMD_MINIMIZE;}
    if(row==2){menu_open=0;return DOCK_CMD_CLOSE;}
    if(row==3){
        int was_pinned=taskbar_is_pinned(menu_action);
        int result=taskbar_pin(menu_action,!was_pinned);
        if(result<0){menu_error=1;return DOCK_CMD_SAVE_FAILED;}
        menu_open=0;return was_pinned?DOCK_CMD_UNPIN:DOCK_CMD_CHANGED;
    }
    if(row==4||row==5){
        if(taskbar_move(menu_action,row==4?-1:1)<0){menu_error=1;return DOCK_CMD_SAVE_FAILED;}
        menu_open=0;return DOCK_CMD_CHANGED;
    }
    return DOCK_CMD_NONE;
}
int taskbar_context_mouse(int mx,int my,int*app){
    if(!menu_open)return DOCK_CMD_NONE;
    menu_keyboard=0;menu_last_mx=mx;menu_last_my=my;
    int row=menu_hit_row(mx,my);
    if(row>=0){menu_selected=row;return menu_activate(row,app);}
    if(mx<menu_x||mx>=menu_x+menu_w||my<menu_y||my>=menu_y+menu_h){menu_open=0;return DOCK_CMD_CHANGED;}
    return DOCK_CMD_NONE;
}
int taskbar_context_key(int key,int*app){
    if(!menu_open)return DOCK_CMD_NONE;
    if(key==KEY_ESC){menu_open=0;return DOCK_CMD_CHANGED;}
    if(key==KEY_UP||key==KEY_DOWN){
        menu_keyboard=1;
        int step=key==KEY_UP?-1:1,rows=menu_row_count();
        for(int i=0;i<rows;i++){menu_selected=(menu_selected+step+rows)%rows;if(menu_enabled(menu_selected))break;}
        return DOCK_CMD_CHANGED;
    }
    if(key==KEY_ENTER||key=='\n'||key==' ')return menu_activate(menu_selected,app);
    return DOCK_CMD_NONE;
}
