// Searchable, keyboard-accessible FSOS launcher with session recent files.
#include "startmenu.h"
#include "gfx.h"
#include "cjk.h"
#include "theme_api.h"
#include "shell.h"
#include "kb.h"
#include "user.h"
#include "wm.h"
#include "vscode.h"
#include "filesys.h"
static anim_id_t g_open_anim=ANIM_INVALID;
static int g_menu_target=0,g_selected=0,g_query_len=0,g_nav=0;
static char g_query[48];
static char g_recent[4][FS_NAME_SZ];static uint32_t g_recent_dir[4];static int g_recent_count=0;
static int lower(int c){return c>='A'&&c<='Z'?c+32:c;}
static int matches(const char*s,const char*q){
    if(!*q)return 1;
    for(;*s;s++){int i=0;while(q[i]&&s[i]&&lower((unsigned char)q[i])==lower((unsigned char)s[i]))i++;if(!q[i])return 1;}return 0;
}
static const char* alias(int act){
    switch(act){case 6:return "files file manager";case 5:return "visual studio code vscode";case ACT_TERMINAL:return "terminal shell";case 3:return "settings";case 0:return "about";case 1:return "users";case 2:return "clock";case 7:return "disk";case 9:return "task manager services";default:return "";}
}
static int results(int*out){int n=0;for(int i=0;i<g_nstart;i++)if(g_start[i].act!=ACT_LOGOFF&&(matches(g_start[i].label,g_query)||matches(alias(g_start[i].act),g_query)))out[n++]=i;return n;}
int startmenu_width(void){int w=560;if(w>VGA_W-16)w=VGA_W-16;return w;}
int startmenu_height(void){int h=520;if(h>WM_TASKBAR_Y-16)h=WM_TASKBAR_Y-16;return h;}
int startmenu_x0(void){return(VGA_W-startmenu_width())/2;}
int startmenu_y0(void){return WM_TASKBAR_Y-startmenu_height()-8;}
static int menu_progress(void){return anim_is_active(g_open_anim)?anim_get_progress(g_open_anim):1000;}
int startmenu_is_visible(void){return g_menu_target||anim_is_active(g_open_anim);}
static int anim_y(void){int p=menu_progress();return startmenu_y0()+(g_menu_target?18*(1000-p)/1000:18*p/1000);}
static int compact(void){return startmenu_height()<300;}
static int row_height(void){return compact()?32:64;}
static int cols(void){return compact()?2:4;}
static int grid_top(void){return compact()?40:72;}
static int recent_visible(void){return startmenu_height()>=360&&!g_query_len;}
static int recent_count(void){return recent_visible()?(g_recent_count<2?g_recent_count:2):0;}
static int page_size(void){int rows=(startmenu_height()-grid_top()-44-(recent_visible()?80:0))/row_height();if(rows<1)rows=1;return rows*cols();}
void startmenu_set_open(int open){
    if(open&&!g_menu_target){g_query_len=0;g_query[0]=0;g_selected=0;g_nav=0;}
    open=!!open;
    if(open==g_menu_target)return;   // 状态未变化: 不播动画 (修复: 开机从未打开也创建
    anim_cancel(g_open_anim);        // CLOSE 动画 -> startmenu_is_visible() 为真 ->
    g_open_anim=anim_create(open?ANIM_STARTMENU_OPEN:ANIM_STARTMENU_CLOSE,theme_get_anim_duration(ANIM_MENU_T));
    g_menu_target=open;              // 菜单开机"自开"几秒且点不动)
}
void startmenu_item_rect(int i,int*x,int*y,int*w,int*h){
    int list[32],n=results(list),pos=-1;for(int j=0;j<n;j++)if(list[j]==i)pos=j;
    int page=g_selected<n?g_selected/page_size():0,start=page*page_size();
    *x=*y=-10000;*w=*h=0;if(pos<start||pos>=start+page_size())return;
    int tile=(startmenu_width()-24)/cols();pos-=start;
    *x=startmenu_x0()+12+(pos%cols())*tile;*y=anim_y()+grid_top()+(pos/cols())*row_height();*w=tile-4;*h=row_height()-4;
}
void startmenu_record_file(const char*name,uint32_t dir){
    if(!name||!*name)return;
    int found=g_recent_count;for(int i=0;i<g_recent_count;i++)if(dir==g_recent_dir[i]){int j=0;while(name[j]&&name[j]==g_recent[i][j])j++;if(!name[j]&&!g_recent[i][j]){found=i;break;}}
    if(found>3)found=3;for(int i=found;i>0;i--){for(int j=0;j<FS_NAME_SZ;j++)g_recent[i][j]=g_recent[i-1][j];g_recent_dir[i]=g_recent_dir[i-1];}
    int j=0;while(name[j]&&j<FS_NAME_SZ-1){g_recent[0][j]=name[j];j++;}g_recent[0][j]=0;g_recent_dir[0]=dir;if(found==g_recent_count&&g_recent_count<4)g_recent_count++;
}
static int activate(int selected){
    int list[32],n=results(list),nr=recent_count();
    if(selected<0)return STARTMENU_NONE;
    if(selected<n)return g_start[list[selected]].act;
    if(selected<n+nr){int i=selected-n;wm_launch_app(5);vscode_open_file_in(g_recent[i],g_recent_dir[i]);return STARTMENU_DISMISS;}
    if(selected==n+nr)return ACT_LOGOFF;
    if(selected==n+nr+1)return ACT_POWEROFF;
    return STARTMENU_NONE;   // 索引越界: 不执行任何危险操作(避免误关机)
}
int startmenu_on_key(int key,int mods){
    int list[32],n=results(list),total=n+recent_count()+2;
    if(key==KEY_ESC)return STARTMENU_DISMISS;
    if(key==KEY_ENTER)return (!n&&!g_nav)?STARTMENU_NONE:activate(g_selected);
    int delta=0, arrow=0;
    if(key==KEY_TAB)delta=(mods&KB_MOD_SHIFT)?-1:1;
    else if(key==KEY_RIGHT){delta=1;arrow=1;}
    else if(key==KEY_LEFT){delta=-1;arrow=1;}
    else if(key==KEY_DOWN){delta=cols();arrow=1;}
    else if(key==KEY_UP){delta=-cols();arrow=1;}
    if(delta){
        int s=g_selected+delta;
        if(arrow && n>0 && g_selected<n){
            // 应用区内用方向键: 不要因步长(cols)或单步越过应用区直接跳到"注销/关机"
            if(s>n-1)s=n-1;
            if(s<0)s=0;
        } else {
            s=((s%total)+total)%total;   // TAB 或已在页脚/最近区: 正常回绕(可跨段)
        }
        g_selected=s; g_nav=1; return STARTMENU_NONE;
    }
    if(key==KEY_BS&&g_query_len){g_query[--g_query_len]=0;g_selected=0;g_nav=0;}
    else if(key>=32&&key<127&&g_query_len<(int)sizeof(g_query)-1){g_query[g_query_len++]=(char)key;g_query[g_query_len]=0;g_selected=0;g_nav=0;}
    return STARTMENU_NONE;
}
int startmenu_footer_hit(int mx,int my){
    int x=startmenu_x0(),y=anim_y(),w=startmenu_width(),h=startmenu_height();
    if(my<y+h-36||my>=y+h-4)return 0;
    if(mx>=x+w-120&&mx<x+w-64)return ACT_LOGOFF;
    if(mx>=x+w-60&&mx<x+w-8)return ACT_POWEROFF;
    return 0;
}
int startmenu_on_click(int mx,int my){
    int footer=startmenu_footer_hit(mx,my);if(footer)return footer;
    int x=startmenu_x0(),y=anim_y(),w=startmenu_width(),h=startmenu_height();
    if(mx<x||mx>=x+w||my<y||my>=y+h)return STARTMENU_DISMISS;
    int list[32],n=results(list);if(n>page_size()&&mx>=x+w-64&&my>=y+8&&my<y+36){int next=(g_selected/page_size()+1)*page_size();g_selected=next<n?next:0;return STARTMENU_NONE;}for(int j=0;j<n;j++){int rx,ry,rw,rh;startmenu_item_rect(list[j],&rx,&ry,&rw,&rh);if(mx>=rx&&mx<rx+rw&&my>=ry&&my<ry+rh){g_selected=j;return activate(j);}}
    for(int i=0;i<recent_count();i++)if(mx>=x+12&&mx<x+w-12&&my>=y+h-96+i*24&&my<y+h-72+i*24)return activate(n+i);
    return STARTMENU_NONE;
}
void startmenu_draw(int mx,int my){
    int x=startmenu_x0(),y=anim_y(),w=startmenu_width(),h=startmenu_height(),fh=theme_get_font_h(FONT_TOKEN_BODY);
    uint8_t bg=theme_get_color_idx(COLOR_BG_MENU),fg=theme_get_color_idx(COLOR_FG),soft=theme_get_color_idx(COLOR_FG_SOFT),field=theme_get_color_idx(COLOR_FIELD),hover=theme_get_color_idx(COLOR_HOVER);
    gfx_fill_round_idx(x+3,y+5,x+w+3,y+h+5,12,theme_get_color_idx(COLOR_SHADOW));
    gfx_fill_round_idx(x,y,x+w-1,y+h-1,12,bg);gfx_round_rect_idx(x,y,x+w-1,y+h-1,12,theme_get_color_idx(COLOR_BORDER));
    int search_h=compact()?28:40;
    gfx_fill_round_idx(x+12,y+8,x+w-13,y+search_h,6,field);
    cjk_ui_text_ellipsis(x+20,y+12,g_query_len?g_query:"搜索应用 / Search",w-96,g_query_len?fg:soft,field);
    int list[32],n=results(list);if(n>page_size())cjk_ui_text(x+w-52,y+12,">>",fg,field);if(!compact())cjk_ui_text(x+16,y+48,g_query_len?"搜索结果":"固定应用",soft,bg);
    if(!n)cjk_ui_text(x+16,y+grid_top(),"没有匹配的应用",soft,bg);
    for(int j=0;j<n;j++){
        int rx,ry,rw,rh;startmenu_item_rect(list[j],&rx,&ry,&rw,&rh);if(!rw)continue;
        int hv=mx>=rx&&mx<rx+rw&&my>=ry&&my<ry+rh,focus=g_selected==j;
        if(hv||focus)gfx_fill_round_idx(rx,ry,rx+rw-1,ry+rh-1,6,hover);
        if(focus)gfx_round_rect_idx(rx,ry,rx+rw-1,ry+rh-1,6,theme_get_color_idx(COLOR_ACCENT));
        int size=compact()?20:28;draw_icon_big(g_start[list[j]].kind,rx+(compact()?4:(rw-size)/2),ry+4,size);
        if(compact())cjk_ui_text_ellipsis(rx+28,ry+(rh-fh)/2,g_start[list[j]].label,rw-32,fg,hv||focus?hover:bg);
        else {int tw=cjk_ui_text_w(g_start[list[j]].label);if(tw>rw-8)tw=rw-8;cjk_ui_text_ellipsis(rx+(rw-tw)/2,ry+36,g_start[list[j]].label,rw-8,fg,hv||focus?hover:bg);}
    }
    if(recent_visible()){
        cjk_ui_text(x+16,y+h-120,"最近文件",soft,bg);
        if(!g_recent_count)cjk_ui_text(x+16,y+h-96,"尚未打开文件",soft,bg);
        for(int i=0;i<recent_count();i++){int ry=y+h-96+i*24;uint8_t rb=g_selected==n+i?hover:bg;gfx_fill_round_idx(x+12,ry,x+w-13,ry+22,4,rb);cjk_ui_text_ellipsis(x+20,ry+2,g_recent[i],w-40,fg,rb);}
    }
    int fy=y+h-36;gfx_fill_idx(x+12,fy-5,x+w-13,fy-5,theme_get_color_idx(COLOR_BORDER));
    cjk_ui_text_ellipsis(x+16,fy+6,user_session_name(),w-150,fg,bg);
    const char* labels[2]={"注销","关机"};for(int i=0;i<2;i++){int bx=x+w-120+i*60;uint8_t bb=g_selected==n+recent_count()+i?hover:bg;gfx_fill_round_idx(bx,fy,bx+52,fy+30,4,bb);cjk_ui_text(bx+8,fy+6,labels[i],fg,bb);}
}
