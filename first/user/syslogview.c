// syslogview.c - 系统日志查看器: 可视化内核 syslog (稳定性/监控可视化)
//
// 列出内核环形日志 (INFO/WARN/ERROR/SECURITY/DEBUG), 按级别着色, 支持滚动。
// 与安全中心的"审计"页不同, 这里展示全部日志, 用于运维监控与故障排查。
#include "syslogview.h"
#include "window.h"
#include "theme_api.h"
#include "cjk.h"
#include "kb.h"
#include "syslog.h"
#include "kutil.h"

static int sv_top = 0;
static int sv_x, sv_y, sv_w, sv_h;

void syslogview_open(void){ sv_top = 0; }

static uint8_t C(int t){ return theme_get_color_idx((color_token_t)t); }

static uint8_t level_color(int lv){
    switch(lv){
        case SYSLOG_ERROR:    return C(COLOR_DANGER);
        case SYSLOG_WARN:     return C(COLOR_WARNING);
        case SYSLOG_SECURITY: return C(COLOR_ACCENT);
        case SYSLOG_DEBUG:    return C(COLOR_FG_SOFT);
        default:              return C(COLOR_FG);
    }
}

void syslogview_draw(int x, int y, int w, int h){
    sv_x=x; sv_y=y; sv_w=w; sv_h=h;
    uint8_t bg=C(COLOR_BG_PANEL), soft=C(COLOR_FG_SOFT);
    gfx_fill_idx(x,y,x+w-1,y+h-1,bg);
    cjk_ui_text(x+8,y+4,"系统日志",C(COLOR_FG),bg);
    cjk_ui_text(x+8,y+20,"级别: INFO/WARN/ERR/SEC/DBG",soft,bg);
    gfx_fill_idx(x,y+36,x+w-1,y+36,C(COLOR_BORDER));

    int cnt = syslog_count();
    int rows = (h-44-8)/16; if(rows<1) rows=1;
    if(sv_top<0) sv_top=0;
    if(sv_top>cnt-rows) sv_top=cnt-rows; if(sv_top<0) sv_top=0;

    for(int i=0;i<rows;i++){
        int idx = sv_top + i;
        if(idx>=cnt) break;
        int lv; char buf[100];
        if(syslog_read(idx,&lv,buf,sizeof buf)<0) continue;
        int yy = y+44 + i*16;
        cjk_ui_text_ellipsis(x+8, yy, buf, w-16, level_color(lv), bg);
    }
    char foot[40];
    int p=0; const char* s="↑↓ 滚动 | 共 "; while(*s) foot[p++]=*s++;
    char num[8]; int nn=k_itoa((uint32_t)cnt,num); for(int i=0;i<nn;i++) foot[p++]=num[i];
    foot[p]=0;
    cjk_ui_text(x+8, y+h-18, foot, soft, bg);
}

int syslogview_key(int k){
    int cnt = syslog_count();
    if(k==KEY_ESC) return GUI_KEY_CLOSE;
    if(k==KEY_UP){ sv_top--; return 1; }
    if(k==KEY_DOWN){ sv_top++; return 1; }
    if(k==KEY_WHEEL_UP){ sv_top--; return 1; }
    if(k==KEY_WHEEL_DOWN){ sv_top++; return 1; }
    (void)cnt;
    return 1;
}

int syslogview_on_mouse(int x, int y, int down){ (void)x;(void)y;(void)down; return 0; }
int syslogview_tick(void){ return 0; }
