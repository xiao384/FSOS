// control.c - FSOS 统一控件系统实现 (gui_framework Phase 8)
//
// 5 态状态机 + 焦点管理器 + 控件绘制 (Theme API 驱动)。
// 设计依据: .codeartsdoer/specs/gui_framework/design.md 2.1.9
#include "control.h"
#include "gfx.h"
#include "vga.h"
#include "cjk.h"
#include "theme.h"
#include "theme_api.h"
#include "kb.h"

// ---- 焦点管理器内部状态 ----
#define FOCUS_MAX 32
static control_t* g_focus_chain[FOCUS_MAX];
static int g_focus_count = 0;
static int g_focus_idx = -1;

// ---- 内部绘制助手 ----
static void fill_round(int x0, int y0, int x1, int y1, int r, uint8_t c) {
    if (gfx_is_lfb()) {
        uint8_t cr, cg, cb; gfx_idx_rgb(c, &cr, &cg, &cb);
        gfx_fill_round_rgb_aa(x0, y0, x1, y1, r, cr, cg, cb);
    } else gfx_fill_round_idx(x0, y0, x1, y1, r, c);
}
static void rect_round(int x0, int y0, int x1, int y1, int r, uint8_t c) {
    if (gfx_is_lfb()) {
        uint8_t cr, cg, cb; gfx_idx_rgb(c, &cr, &cg, &cb);
        gfx_round_rect_rgb_aa(x0, y0, x1, y1, r, cr, cg, cb);
    } else gfx_round_rect_idx(x0, y0, x1, y1, r, c);
}

// ==================== 控件生命周期 ====================

void control_init(control_t* c, control_type_t type, int id,
                  int x, int y, int w, int h, const char* text) {
    c->type = type;
    c->state = CTRL_STATE_NORMAL;
    c->id = id;
    c->x = x; c->y = y; c->w = w; c->h = h;
    c->text = text;
    c->value = 0;
    c->min_val = 0; c->max_val = 100;
    c->visible = 1;
    c->enabled = 1;
    c->armed=c->group=c->item_count=c->top=c->cursor=c->capacity=0;
    c->buffer=0;c->items=0;c->depths=0;c->expanded=0xffffffffu;
    c->on_click = 0;
    c->on_change = 0;
}

void control_set_state(control_t* c, control_state_t state) {
    if (!c->enabled) { c->state = CTRL_STATE_DISABLED; return; }
    c->state = state;
}

void control_set_enabled(control_t* c, int enabled) {
    c->enabled = enabled ? 1 : 0;
    if (!c->enabled) c->state = CTRL_STATE_DISABLED;
    else if (c->state == CTRL_STATE_DISABLED) c->state = CTRL_STATE_NORMAL;
}

control_state_t control_get_state(control_t* c) {
    return c->state;
}

static char clipboard[16385] __attribute__((section(".bss")));
void gui_clipboard_set(const char*text,int length){int n=0;if(text)while(n<length&&n<16384&&text[n]){clipboard[n]=text[n];n++;}clipboard[n]=0;}
const char* gui_clipboard_get(void){return clipboard;}
void control_bind_text(control_t*c,char*buffer,int capacity){c->buffer=buffer;c->capacity=capacity;c->cursor=0;if(buffer&&capacity>0){buffer[capacity-1]=0;while(buffer[c->cursor])c->cursor++;}c->text=buffer;}
void control_bind_items(control_t*c,const char* const*items,int count,const unsigned char*depths){c->items=items;c->item_count=count>0?count:0;c->depths=depths;c->top=0;c->value=0;c->expanded=0xffffffffu;}
static int is_list(control_t*c){return c->type==CTRL_LISTBOX||c->type==CTRL_TREEVIEW||c->type==CTRL_MENU||c->type==CTRL_CONTEXTMENU||c->type==CTRL_COMBOBOX;}
static int is_text(control_t*c){return c->type==CTRL_TEXTBOX||c->type==CTRL_TEXTAREA;}
static int focusable(control_t*c){return c&&c->visible&&c->enabled&&c->type!=CTRL_LABEL&&c->type!=CTRL_PANEL&&c->type!=CTRL_DIALOG&&c->type!=CTRL_SEPARATOR&&c->type!=CTRL_PROGRESSBAR&&c->type!=CTRL_IMAGE;}
static int row_visible(control_t*c,int i){
    if(c->type!=CTRL_TREEVIEW||!c->depths)return 1;
    int depth=c->depths[i];for(int j=i-1;j>=0&&depth>0;j--)if(c->depths[j]<depth){if(j<32&&!(c->expanded&(1u<<j)))return 0;depth=c->depths[j];}return 1;
}
static void changed(control_t*c){if(c->on_change)c->on_change(c);}
static void activate(control_t*c){
    if(c->type==CTRL_CHECKBOX){c->value=!c->value;changed(c);}
    if(c->type==CTRL_RADIO){for(int i=0;i<g_focus_count;i++){control_t*r=g_focus_chain[i];if(r!=c&&r->type==CTRL_RADIO&&r->group==c->group&&r->value){r->value=0;changed(r);}}c->value=1;changed(c);}
    if(c->type==CTRL_TREEVIEW&&c->value<32){c->expanded^=1u<<c->value;changed(c);}
    if(c->on_click)c->on_click(c);
}
void control_draw(control_t*c){
    if(!c||!c->visible||c->w<=0||c->h<=0)return;
    int on,l,t,r,b;gfx_get_clip(&on,&l,&t,&r,&b);
    int x0=c->x,y0=c->y,x1=c->x+c->w-1,y1=c->y+c->h-1;
    if(on){if(x0<l)x0=l;if(y0<t)y0=t;if(x1>r)x1=r;if(y1>b)y1=b;}gfx_set_clip(x0,y0,x1,y1);
    uint8_t bg=theme_get_color_idx(is_text(c)?COLOR_FIELD:COLOR_BG_PANEL),fg=theme_get_color_idx(c->enabled?COLOR_FG:COLOR_FG_SOFT);
    if(c->state==CTRL_STATE_HOVER)bg=theme_get_color_idx(COLOR_HOVER);
    if(c->state==CTRL_STATE_PRESSED)bg=theme_get_color_idx(COLOR_PRESSED);
    uint8_t border=theme_get_color_idx(c->state==CTRL_STATE_FOCUSED?COLOR_BORDER_FOCUS:COLOR_BORDER);
    if(!c->enabled)bg=theme_get_color_idx(COLOR_DISABLED);
    int rad=theme_get_radius(RADIUS_CTRL_T),fh=theme_get_font_h(FONT_TOKEN_BODY),row=theme_get_metric(METRIC_ROW_HEIGHT);
    if(c->type==CTRL_SEPARATOR){gfx_fill_idx(c->x,c->y,c->x+c->w-1,c->y,border);goto done;}
    if(c->type!=CTRL_LABEL){fill_round(c->x,c->y,c->x+c->w-1,c->y+c->h-1,rad,bg);rect_round(c->x,c->y,c->x+c->w-1,c->y+c->h-1,rad,border);}
    if(c->type==CTRL_CHECKBOX||c->type==CTRL_RADIO){
        rect_round(c->x+5,c->y+(c->h-16)/2,c->x+21,c->y+(c->h+16)/2,c->type==CTRL_RADIO?8:3,border);
        if(c->value)fill_round(c->x+9,c->y+c->h/2-4,c->x+17,c->y+c->h/2+4,3,theme_get_color_idx(COLOR_ACCENT));
        cjk_ui_text_ellipsis(c->x+28,c->y+(c->h-fh)/2,c->text,c->w-32,fg,bg);
    }else if(c->type==CTRL_PROGRESSBAR||c->type==CTRL_SLIDER||c->type==CTRL_SCROLLBAR){
        int range=c->max_val-c->min_val,val=c->value-c->min_val;if(val<0)val=0;if(val>range)val=range;
        int extent=range>0?(c->w-8)*val/range:0;
        if(c->type==CTRL_SCROLLBAR){int pos=range>0?(c->h-24)*val/range:0;fill_round(c->x+3,c->y+3+pos,c->x+c->w-4,c->y+20+pos,3,theme_get_color_idx(COLOR_ACCENT));}
        else if(extent>0)fill_round(c->x+4,c->y+4,c->x+4+extent,c->y+c->h-5,3,theme_get_color_idx(COLOR_ACCENT));
    }else if(is_list(c)){
        int yy=c->y+4;for(int i=c->top;i<c->item_count&&yy+row<=c->y+c->h;i++){
            if(!row_visible(c,i))continue;uint8_t rb=i==c->value?theme_get_color_idx(COLOR_ACCENT_SOFT):bg;
            fill_round(c->x+3,yy,c->x+c->w-4,yy+row-2,3,rb);
            int indent=c->depths?c->depths[i]*12:0;
            if(c->type==CTRL_TREEVIEW){cjk_ui_text(c->x+6+indent,yy+4,i<32&&(c->expanded&(1u<<i))?"-":"+",fg,rb);indent+=16;}
            cjk_ui_text_ellipsis(c->x+6+indent,yy+(row-fh)/2,c->items?c->items[i]:"",c->w-12-indent,fg,rb);yy+=row;
        }
    }else if(c->type==CTRL_TAB&&c->item_count){
        int tw=c->w/c->item_count;for(int i=0;i<c->item_count;i++){uint8_t rb=i==c->value?theme_get_color_idx(COLOR_ACCENT_SOFT):bg;fill_round(c->x+i*tw,c->y,c->x+(i+1)*tw-1,c->y+c->h-1,rad,rb);cjk_ui_text_ellipsis(c->x+i*tw+6,c->y+(c->h-fh)/2,c->items[i],tw-12,fg,rb);}
    }else if(c->type==CTRL_TEXTAREA){
        const char*p=c->text?c->text:"";int yy=c->y+4;
        while(*p&&yy+fh<c->y+c->h){char line[256];int n=0;while(*p&&*p!='\n'){if(n<255)line[n++]=*p;p++;}line[n]=0;if(*p)p++;cjk_ui_text_ellipsis(c->x+6,yy,line,c->w-12,fg,bg);yy+=fh+4;}
    }else if(c->text)cjk_ui_text_ellipsis(c->x+6,c->y+(c->h-fh)/2,c->text,c->w-12,fg,bg);
    if(is_text(c)&&c->state==CTRL_STATE_FOCUSED)gfx_fill_idx(c->x+6,c->y+c->h-4,c->x+c->w-7,c->y+c->h-3,theme_get_color_idx(COLOR_ACCENT));
done:
    if(on)gfx_set_clip(l,t,r,b);else gfx_reset_clip();
}
static void select_mouse(control_t*c,int mx,int my){
    if(c->type==CTRL_TAB&&c->item_count){int value=(mx-c->x)*c->item_count/c->w;if(value>=c->item_count)value=c->item_count-1;c->value=value;changed(c);}
    if(is_list(c)){int row=(my-c->y-4)/theme_get_metric(METRIC_ROW_HEIGHT);for(int i=c->top;i<c->item_count;i++)if(row_visible(c,i)&&row--==0){c->value=i;changed(c);break;}}
    if(c->type==CTRL_SLIDER||c->type==CTRL_SCROLLBAR){int pos=c->type==CTRL_SLIDER?mx-c->x:my-c->y,span=c->type==CTRL_SLIDER?c->w:c->h;c->value=c->min_val+(c->max_val-c->min_val)*pos/(span>1?span-1:1);if(c->value<c->min_val)c->value=c->min_val;if(c->value>c->max_val)c->value=c->max_val;changed(c);}
}
int control_on_mouse(control_t*c,int mx,int my,int down){
    if(!focusable(c)){if(c)c->armed=0;return 0;}
    int inside=mx>=c->x&&mx<c->x+c->w&&my>=c->y&&my<c->y+c->h;
    if(down){if(inside){
        for(int i=0;i<g_focus_count;i++)if(g_focus_chain[i]==c){
            if(g_focus_idx>=0)control_set_state(g_focus_chain[g_focus_idx],CTRL_STATE_NORMAL);
            g_focus_idx=i;break;
        }
        c->armed=1;c->state=CTRL_STATE_PRESSED;select_mouse(c,mx,my);return 1;}return 0;}
    int armed=c->armed;c->armed=0;
    if(armed&&inside){c->state=CTRL_STATE_FOCUSED;activate(c);return 1;}
    c->state=focus_manager_get()==c?CTRL_STATE_FOCUSED:inside?CTRL_STATE_HOVER:CTRL_STATE_NORMAL;return inside;
}
static int text_key(control_t*c,int key){
    if(!c->buffer||c->capacity<=0)return 0;
    int len=0;while(c->buffer[len])len++;if(c->cursor>len)c->cursor=len;
    if(key==3){gui_clipboard_set(c->buffer,len);return 1;}
    if(key==24){gui_clipboard_set(c->buffer,len);c->buffer[0]=0;c->cursor=0;changed(c);return 1;}
    if(key==KEY_HOME){c->cursor=0;return 1;}if(key==KEY_END){c->cursor=len;return 1;}
    if(key==KEY_LEFT){if(c->cursor)c->cursor--;while(c->cursor&&((unsigned char)c->buffer[c->cursor]&192)==128)c->cursor--;return 1;}
    if(key==KEY_RIGHT){if(c->cursor<len)c->cursor++;while(c->cursor<len&&((unsigned char)c->buffer[c->cursor]&192)==128)c->cursor++;return 1;}
    if(key==KEY_BS||key==KEY_DEL){int start=c->cursor,end=start;if(key==KEY_BS){if(!start)return 1;start--;while(start&&((unsigned char)c->buffer[start]&192)==128)start--;}else{if(end==len)return 1;end++;while(end<len&&((unsigned char)c->buffer[end]&192)==128)end++;}for(int i=end;i<=len;i++)c->buffer[start+i-end]=c->buffer[i];c->cursor=start;changed(c);return 1;}
    char one[2]={(char)key,0};const char*insert=one;
    if(key==22)insert=clipboard;else if(key==KEY_ENTER&&c->type==CTRL_TEXTAREA)one[0]='\n';else if(key<32||key>126)return 0;
    int n=0;while(insert[n])n++;if(len+n>=c->capacity)return 1;
    for(int i=len;i>=c->cursor;i--)c->buffer[i+n]=c->buffer[i];for(int i=0;i<n;i++)c->buffer[c->cursor+i]=insert[i];c->cursor+=n;changed(c);return 1;
}
int control_on_key(control_t*c,int key){
    if(!focusable(c))return 0;
    if(key==KEY_TAB){if(kb_mods()&KB_MOD_SHIFT)focus_manager_prev();else focus_manager_next();return 1;}
    if(is_text(c)&&text_key(c,key))return 1;
    if((is_list(c)||c->type==CTRL_TAB)&&(key==KEY_DOWN||key==KEY_UP||key==KEY_LEFT||key==KEY_RIGHT)){
        int delta=key==KEY_DOWN||key==KEY_RIGHT?1:-1,i=c->value+delta;
        while(i>=0&&i<c->item_count&&!row_visible(c,i))i+=delta;
        if(i>=0&&i<c->item_count){c->value=i;if(i<c->top)c->top=i;int rows=(c->h-8)/theme_get_metric(METRIC_ROW_HEIGHT);if(rows<1)rows=1;if(i>=c->top+rows)c->top=i-rows+1;changed(c);}return 1;
    }
    if(key==' '||key==KEY_ENTER){activate(c);c->state=CTRL_STATE_FOCUSED;return 1;}
    return 0;
}
void focus_manager_init(void){g_focus_count=0;g_focus_idx=-1;}
void focus_manager_add(control_t*c){if(!c||g_focus_count>=FOCUS_MAX)return;for(int i=0;i<g_focus_count;i++)if(g_focus_chain[i]==c)return;g_focus_chain[g_focus_count++]=c;}
void focus_manager_remove(control_t*c){for(int i=0;i<g_focus_count;i++)if(g_focus_chain[i]==c){control_set_state(c,CTRL_STATE_NORMAL);for(int j=i;j<g_focus_count-1;j++)g_focus_chain[j]=g_focus_chain[j+1];g_focus_count--;if(g_focus_idx==i)g_focus_idx=-1;else if(g_focus_idx>i)g_focus_idx--;return;}}
static void focus_step(int delta){
    if(!g_focus_count)return;
    if(g_focus_idx>=0)control_set_state(g_focus_chain[g_focus_idx],CTRL_STATE_NORMAL);
    int idx=g_focus_idx;if(idx<0)idx=delta>0?-1:0;g_focus_idx=-1;
    for(int n=0;n<g_focus_count;n++){idx=(idx+delta+g_focus_count)%g_focus_count;if(focusable(g_focus_chain[idx])){g_focus_idx=idx;control_set_state(g_focus_chain[idx],CTRL_STATE_FOCUSED);break;}}
}
void focus_manager_next(void){focus_step(1);}void focus_manager_prev(void){focus_step(-1);}
control_t* focus_manager_get(void){return g_focus_idx>=0&&g_focus_idx<g_focus_count&&focusable(g_focus_chain[g_focus_idx])?g_focus_chain[g_focus_idx]:0;}
void focus_manager_clear(void){if(g_focus_idx>=0)control_set_state(g_focus_chain[g_focus_idx],CTRL_STATE_NORMAL);focus_manager_init();}
