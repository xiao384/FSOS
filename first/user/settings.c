// settings.c - 系统设置实现 (gui_full_upgrade Phase 14)
//
// macOS System Settings 风格: Sidebar 分类 + Content 设置项。
// 设计依据: .codeartsdoer/specs/gui_full_upgrade/design.md 3.14
// 沙盒安全分类: .codeartsdoer/specs/sandbox_security/design.md 2.4.4
#include "settings.h"
#include "theme_api.h"
#include "gfx.h"
#include "vga.h"
#include "cjk.h"
#include "animation.h"
#include "sandbox_policy.h"
#include "user.h"
#include "sysconf.h"
#include "kb.h"
#include "event_queue.h"
#include "window.h"
#include "compositor.h"
#include "shell.h"
#include "idt.h"
#include "connectivity.h"

static int g_open = 0;
static int g_category = 0;  // 0-6 原有 7=安全

static int g_px = 0, g_py = 0, g_pw = 0, g_ph = 0;

static int g_disp_sel = 0;
static int g_disp_top = 0;
static int g_restart_confirm = 0;
static const char* g_disp_msg = 0;
static const char* g_appearance_msg = 0;
static int g_appearance_sel;

static int g_pw_step = 0;
static char g_pw_old[16]; static int g_pw_old_len = 0;
static char g_pw_new[16]; static int g_pw_new_len = 0;
static char g_pw_confirm[16]; static int g_pw_confirm_len = 0;
static const char* g_pw_msg = 0;

static void settings_itoa(uint32_t v, char* buf) {
    if (v == 0) { buf[0] = '0'; buf[1] = '\0'; return; }
    char tmp[12]; int i = 0;
    while (v > 0) { tmp[i++] = '0' + (v % 10); v /= 10; }
    int j = 0;
    while (i > 0) buf[j++] = tmp[--i];
    buf[j] = '\0';
}

static void settings_fmt_mode(uint16_t w, uint16_t h, uint8_t bpp, char* buf) {
    char num[12]; int p = 0;
    settings_itoa(w, num); for (int i = 0; num[i]; i++) buf[p++] = num[i];
    buf[p++] = ' '; buf[p++] = 'x'; buf[p++] = ' ';
    settings_itoa(h, num); for (int i = 0; num[i]; i++) buf[p++] = num[i];
    buf[p++] = ' '; buf[p++] = 'x'; buf[p++] = ' ';
    settings_itoa(bpp, num); for (int i = 0; num[i]; i++) buf[p++] = num[i];
    buf[p] = '\0';
}

static void settings_stars(int len, char* buf) {
    for (int i = 0; i < len; i++) buf[i] = '*';
    buf[len] = '\0';
}

static const char* categories[] = {
    "外观", "显示器", "声音", "网络", "用户", "应用", "系统", "安全", "蓝牙"
};
#define N_CATEGORY 9

static int settings_row(void) {
    int row=theme_get_font_h(FONT_TOKEN_BODY)+8;
    return row<28?28:row;
}
void settings_apply_preferences(void) {
    sysconf_t* cfg=sysconf();
    if(cfg->ui_version!=0xA1 || cfg->ui_mode>1 || cfg->ui_accent>3 || (cfg->ui_effects&~7u))return;
    theme_set_mode((theme_mode_t)cfg->ui_mode);
    theme_set_accent_choice(cfg->ui_accent);
    anim_set_enabled(cfg->ui_effects&1);
    anim_set_reduced((cfg->ui_effects&2)!=0);
    theme_set_blur_level((cfg->ui_effects&4)&&gfx_is_lfb()?BLUR_LEVEL_1:BLUR_LEVEL_0);
}
static void appearance_change(int row) {
    if(row==0)theme_set_mode(theme_get_mode()==THEME_MODE_DARK?THEME_MODE_LIGHT:THEME_MODE_DARK);
    else if(row==1)theme_set_accent_choice((theme_get_accent_choice()+1)%4);
    else if(row==2)anim_set_enabled(!anim_get_enabled());
    else if(row==3)anim_set_reduced(!anim_get_reduced());
    else if(row==4)theme_set_blur_level(theme_get_blur_level()==BLUR_LEVEL_0&&gfx_is_lfb()?BLUR_LEVEL_1:BLUR_LEVEL_0);
    else return;
    uint8_t effects=(anim_get_enabled()?1:0)|(anim_get_reduced()?2:0)|(theme_get_blur_level()!=BLUR_LEVEL_0?4:0);
    g_appearance_msg=sysconf_save_ui(theme_get_mode(),theme_get_accent_choice(),effects)==0?
        "已应用并保存":"已应用，保存失败";
    compositor_invalidate_all();
}
static int settings_sidebar(void) {
    int sw=g_pw/3;
    if(sw>160)sw=160;
    return sw;
}
static int display_rows(void) {
    int n=g_ph/settings_row()-6;
    return n>0?n:0;
}
static void display_visible(void) {
    int n=display_rows(),cnt=gfx_mode_count();
    if(g_disp_sel>=cnt)g_disp_sel=cnt?cnt-1:0;
    if(g_disp_sel<0)g_disp_sel=0;
    if(g_disp_top>g_disp_sel)g_disp_top=g_disp_sel;
    if(n>0 && g_disp_sel>=g_disp_top+n)g_disp_top=g_disp_sel-n+1;
}
static void display_save(void) {
    gfx_mode_t m;
    if(gfx_mode_get(g_disp_sel,&m)!=0)return;
    if(sysconf_save_disp(m.width,m.height,m.bpp)!=0)
        g_disp_msg="保存失败，请重试";
    else if(g_disp_sel==gfx_mode_current())g_disp_msg="已保存当前分辨率";
    else g_disp_msg="已保存，重启后生效";
}
static void display_safe(void) {
    for(int i=0;i<gfx_mode_count();i++) {
        gfx_mode_t m;gfx_mode_get(i,&m);
        if(m.width==640 && m.height==480){g_disp_sel=i;display_visible();display_save();return;}
    }
    g_disp_msg="设备未提供 640 x 480";
}
void settings_open(void) {
    connectivity_open();
    sysconf_load();
    g_appearance_msg=0;g_appearance_sel=0;
    g_open=1;g_category=0;g_disp_top=0;g_disp_msg=0;g_restart_confirm=0;
    g_pw_step=0;g_pw_old_len=g_pw_new_len=g_pw_confirm_len=0;g_pw_msg=0;
    g_disp_sel=gfx_mode_current();if(g_disp_sel<0)g_disp_sel=0;
    for(int i=0;i<gfx_mode_count();i++) {
        gfx_mode_t m;gfx_mode_get(i,&m);
        if(m.width==sysconf_disp_w() && m.height==sysconf_disp_h() && m.bpp==sysconf_disp_bpp())g_disp_sel=i;
    }
}
void settings_close(void) {
    g_open=0;g_restart_confirm=0;g_pw_step=0;
    for(int i=0;i<16;i++)g_pw_old[i]=g_pw_new[i]=g_pw_confirm[i]=0;
}
int settings_is_open(void) { return g_open; }

void settings_draw(int x, int y, int w, int h) {
    if (!g_open) return;
    g_px = x; g_py = y; g_pw = w; g_ph = h;
    uint8_t bg     = theme_get_color_idx(COLOR_BG_PANEL);
    uint8_t fg     = theme_get_color_idx(COLOR_FG);
    uint8_t soft   = theme_get_color_idx(COLOR_FG_SOFT);
    uint8_t accent = theme_get_color_idx(COLOR_ACCENT);
    uint8_t on_accent = theme_get_color_idx(COLOR_ON_ACCENT);

    // Sidebar (左侧 1/3)
    int sw = settings_sidebar();
    int row = settings_row();
    gfx_fill_idx(x, y, x + sw - 1, y + h - 1, bg);
    for (int i = 0; i < N_CATEGORY; i++) {
        int yy = y + 8 + i * row;
        if (i == g_category) {
            gfx_fill_round_idx(x + 4, yy, x + sw - 8, yy + row - 4, 4, accent);
        }
        cjk_ui_text_over(x + 12, yy + 2, categories[i], i == g_category ? on_accent : soft);
    }

    // Content (右侧 2/3)
    int cx = x + sw + 4;
    int cw = w - sw - 8;
    gfx_fill_idx(cx, y, cx + cw - 1, y + h - 1, bg);

    // 按 category 显示设置项
    switch (g_category) {
        case 0: {
            static const char* labels[]={"主题","强调色","桌面动画","降低动画","透明效果"};
            static const char* colors[]={"蓝色","紫色","青绿","琥珀"};
            const char* values[]={theme_get_mode()==THEME_MODE_DARK?"深色":"浅色",
                colors[theme_get_accent_choice()],anim_get_enabled()?"开启":"关闭",
                anim_get_reduced()?"开启":"关闭",theme_get_blur_level()==BLUR_LEVEL_0?"关闭":"开启"};
            int gap=row+8;
            for(int i=0;i<5;i++) {
                int yy=y+8+i*gap;
                uint8_t surface=theme_get_color_idx(i==g_appearance_sel?COLOR_HOVER:COLOR_FIELD);
                gfx_fill_round_idx(cx+4,yy,cx+cw-4,yy+row-1,theme_get_radius(RADIUS_CTRL_T),surface);
                cjk_ui_text_ellipsis(cx+12,yy+4,labels[i],cw/2-12,fg,surface);
                cjk_ui_text_ellipsis(cx+cw/2+4,yy+4,values[i],cw/2-16,soft,surface);
            }
            cjk_ui_text_ellipsis(cx+8,y+h-row,g_appearance_msg?g_appearance_msg:"点击或按回车切换",cw-16,soft,bg);
            break;
        }
        case 7: {  // 安全 (沙盒策略)
            sandbox_policy_t policy;
            sandbox_policy_load(&policy);
            cjk_ui_text_over(cx + 12, y + 12, "沙盒安全策略", fg);
            cjk_ui_text_over(cx + 12, y + 40, "CPU 限制", soft);
            {
                char val[16];
                sandbox_itoa(policy.cpu_limit_percent, val);
                cjk_ui_text_over(cx + 120, y + 40, val, fg);
                cjk_ui_text_over(cx + 160, y + 40, "%", soft);
            }
            cjk_ui_text_over(cx + 12, y + 64, "内存限制", soft);
            {
                char val[16];
                sandbox_itoa(policy.memory_limit_mb, val);
                cjk_ui_text_over(cx + 120, y + 64, val, fg);
                cjk_ui_text_over(cx + 160, y + 64, "MB", soft);
            }
            cjk_ui_text_over(cx + 12, y + 88, "磁盘限制", soft);
            {
                char val[16];
                sandbox_itoa(policy.disk_write_limit_mb, val);
                cjk_ui_text_over(cx + 120, y + 88, val, fg);
                cjk_ui_text_over(cx + 160, y + 88, "MB", soft);
            }
            cjk_ui_text_over(cx + 12, y + 112, "网络限制", soft);
            {
                char val[16];
                sandbox_itoa(policy.network_limit_kbps, val);
                cjk_ui_text_over(cx + 120, y + 112, val, fg);
                cjk_ui_text_over(cx + 160, y + 112, "KB/s", soft);
            }
            cjk_ui_text_over(cx + 12, y + 148, "白名单", soft);
            {
                char val[16];
                sandbox_itoa((uint32_t)policy.whitelist_count, val);
                cjk_ui_text_over(cx + 120, y + 148, val, fg);
            }
            cjk_ui_text_over(cx + 12, y + 172, "黑名单", soft);
            {
                char val[16];
                sandbox_itoa((uint32_t)policy.blacklist_count, val);
                cjk_ui_text_over(cx + 120, y + 172, val, fg);
            }
            break;
        }
        case 1: {
            char buf[40];
            settings_fmt_mode((uint16_t)gfx_width(),(uint16_t)gfx_height(),gfx_is_lfb()?32:8,buf);
            cjk_ui_text_over(cx+8,y+4,"当前分辨率",fg);
            cjk_ui_text_over(cx+8,y+row+4,buf,soft);
            int cnt=gfx_mode_count();
            cjk_ui_text_ellipsis(cx+8,y+2*row+4,cnt?"选择后保存，重启生效":"当前驱动不支持调整",cw-16,soft,bg);
            display_visible();
            int rows=display_rows();
            for(int n=0;n<rows && g_disp_top+n<cnt;n++) {
                int i=g_disp_top+n,yy=y+(3+n)*row;
                gfx_mode_t m;gfx_mode_get(i,&m);
                if(i==g_disp_sel)gfx_fill_round_idx(cx+4,yy,cx+cw-4,yy+row-4,4,accent);
                settings_fmt_mode(m.width,m.height,m.bpp,buf);
                cjk_ui_text_ellipsis(cx+8,yy+2,buf,cw-16,i==g_disp_sel?on_accent:soft,i==g_disp_sel?accent:bg);
            }
            if(cnt>0 && rows>0) {
                int yy=y+h-3*row,half=cw/2;
                cjk_ui_text_over(cx+8,yy+4,"< 上一页",soft);
                cjk_ui_text_over(cx+half+4,yy+4,"下一页 >",soft);
                yy+=row;
                gfx_fill_round_idx(cx+4,yy,cx+half-4,yy+row-4,4,accent);
                gfx_fill_round_idx(cx+half+4,yy,cx+cw-4,yy+row-4,4,accent);
                cjk_ui_text_ellipsis(cx+8,yy+2,"保存",half-16,on_accent,accent);
                cjk_ui_text_ellipsis(cx+half+8,yy+2,"恢复 640",half-16,on_accent,accent);
            }
            if(g_disp_msg)cjk_ui_text_ellipsis(cx+8,y+h-row+2,g_disp_msg,cw-16,soft,bg);
            break;
        }
        case 6: {
            cjk_ui_text_over(cx+12,y+12,"系统",fg);
            cjk_ui_text_ellipsis(cx+12,y+row+12,"重启前请保存文件",cw-24,soft,bg);
            gfx_fill_round_idx(cx+12,y+3*row,cx+cw-12,y+4*row-4,4,accent);
            cjk_ui_text_ellipsis(cx+20,y+3*row+2,g_restart_confirm?"确认重启":"重启系统",cw-40,on_accent,accent);
            cjk_ui_text_ellipsis(cx+12,y+5*row,"按住 Shift 启动可恢复显示",cw-24,soft,bg);
            break;
        }
        case 4: {  // 用户
            cjk_ui_text_over(cx + 12, y + 12, "用户", fg);
            cjk_ui_text_over(cx + 12, y + 36, "当前用户：", soft);
            cjk_ui_text_over(cx + 100, y + 36, user_session_name(), fg);
            if (g_pw_step == 0) {
                gfx_fill_round_idx(cx + 12, y + 64, cx + 112, y + 88, 4, accent);
                cjk_ui_text_over(cx + 24, y + 68, "修改密码", fg);
            } else if (g_pw_step == 4) {
                cjk_ui_text_over(cx + 12, y + 64, "密码已修改", fg);
            } else {
                char stars[16];
                if (g_pw_step >= 1) {
                    cjk_ui_text_over(cx + 12, y + 64, "当前密码:", soft);
                    settings_stars(g_pw_old_len, stars);
                    cjk_ui_text_over(cx + 100, y + 64, stars, fg);
                }
                if (g_pw_step >= 2) {
                    cjk_ui_text_over(cx + 12, y + 92, "新密码:", soft);
                    settings_stars(g_pw_new_len, stars);
                    cjk_ui_text_over(cx + 100, y + 92, stars, fg);
                }
                if (g_pw_step >= 3) {
                    cjk_ui_text_over(cx + 12, y + 120, "确认密码:", soft);
                    settings_stars(g_pw_confirm_len, stars);
                    cjk_ui_text_over(cx + 100, y + 120, stars, fg);
                }
            }
            if (g_pw_msg)
                cjk_ui_text_over(cx + 12, y + h - 24, g_pw_msg, soft);
            break;
        }
        case 3: case 8:
            connectivity_draw(g_category==8,cx,y,cw,h);
            break;
        default:
            cjk_ui_text_over(cx + 12, y + 12, categories[g_category], soft);
            break;
    }
}

int settings_on_key(int key) {
    if (!g_open) return 0;

    if (g_category == 4 && g_pw_step > 0) {
        if (key == 27) {
            g_pw_step = 0; g_pw_old_len = g_pw_new_len = g_pw_confirm_len = 0; g_pw_msg = 0;
            return 1;
        }
        if (key == 8) {
            if (g_pw_step == 1 && g_pw_old_len > 0) g_pw_old_len--;
            else if (g_pw_step == 2 && g_pw_new_len > 0) g_pw_new_len--;
            else if (g_pw_step == 3 && g_pw_confirm_len > 0) g_pw_confirm_len--;
            return 1;
        }
        if (key == 13) {
            if (g_pw_step == 1) {
                g_pw_old[g_pw_old_len] = '\0';
                if (user_verify(user_session(), g_pw_old) == 0) { g_pw_step = 2; g_pw_msg = 0; }
                else g_pw_msg = "当前密码错误";
            } else if (g_pw_step == 2) {
                g_pw_step = 3; g_pw_msg = 0;
            } else if (g_pw_step == 3) {
                g_pw_new[g_pw_new_len] = '\0';
                g_pw_confirm[g_pw_confirm_len] = '\0';
                if (g_pw_new_len < 1 || g_pw_new_len > 14) {
                    g_pw_msg = "密码长度需为 1-14 字符";
                } else {
                    int match = 1;
                    for (int i = 0; i <= g_pw_new_len; i++)
                        if (g_pw_new[i] != g_pw_confirm[i]) { match = 0; break; }
                    if (!match) {
                        g_pw_msg = "两次输入不一致";
                    } else {
                        user_setpass(user_session(), g_pw_new);
                        if (user_save() == 0) { g_pw_step = 4; g_pw_msg = "已修改"; }
                        else g_pw_msg = "修改失败";
                    }
                }
            } else if (g_pw_step == 4) {
                g_pw_step = 0; g_pw_old_len = g_pw_new_len = g_pw_confirm_len = 0; g_pw_msg = 0;
            }
            return 1;
        }
        if (key >= 32 && key <= 126) {
            if (g_pw_step == 1 && g_pw_old_len < 14) g_pw_old[g_pw_old_len++] = (char)key;
            else if (g_pw_step == 2 && g_pw_new_len < 14) g_pw_new[g_pw_new_len++] = (char)key;
            else if (g_pw_step == 3 && g_pw_confirm_len < 14) g_pw_confirm[g_pw_confirm_len++] = (char)key;
            return 1;
        }
        return 1;
    }

    if(key==KEY_TAB){g_category=(g_category+1)%N_CATEGORY;g_restart_confirm=0;return 1;}
    if((g_category==3||g_category==8)&&connectivity_key(g_category==8,key))return 1;
    if(g_category==0) {
        if(key==KEY_UP){if(g_appearance_sel>0)g_appearance_sel--;return 1;}
        if(key==KEY_DOWN){if(g_appearance_sel<4)g_appearance_sel++;return 1;}
        if(key==KEY_ENTER||key==' '){appearance_change(g_appearance_sel);return 1;}
    }
    if (g_category == 1) {
        int cnt=gfx_mode_count(),step=display_rows();if(step<1)step=1;
        if(key==KEY_UP || key==KEY_WHEEL_UP)g_disp_sel--;
        else if(key==KEY_DOWN || key==KEY_WHEEL_DOWN)g_disp_sel++;
        else if(key==KEY_PGUP)g_disp_sel-=step;
        else if(key==KEY_PGDN)g_disp_sel+=step;
        else if(key==KEY_HOME)g_disp_sel=0;
        else if(key==KEY_END)g_disp_sel=cnt-1;
        else if(key==KEY_ENTER){display_save();return 1;}
        else if(key!=KEY_ESC)return 0;
        display_visible();
        if(key!=KEY_ESC){g_disp_msg=0;return 1;}
    }
    if (key == KEY_ESC) { settings_close(); return GUI_KEY_CLOSE; }
    if (key == KEY_UP) { if (g_category > 0) g_category--; return 1; }
    if (key == KEY_DOWN) { if (g_category < N_CATEGORY - 1) g_category++; return 1; }
    return 0;
}

int settings_on_mouse(int mx, int my, int ldown) {
    if (!g_open || !ldown) return 0;
    if(mx<g_px || mx>=g_px+g_pw || my<g_py || my>=g_py+g_ph)return 0;
    int row=settings_row();
    int sw = settings_sidebar();
    int cx = g_px + sw + 4;
    int cw = g_pw - sw - 8;

    if (mx >= g_px && mx < g_px + sw) {
        for (int i = 0; i < N_CATEGORY; i++) {
            int yy = g_py + 8 + i * row;
            if (my >= yy && my < yy + row - 4) { g_restart_confirm=0; g_category = i; return 1; }
        }
        return 1;
    }

    if (mx >= cx && mx < cx + cw) {
        if(g_category==3||g_category==8)return connectivity_mouse(g_category==8,mx,my);
        if (g_category == 0) {
            int dy=my-g_py-8,gap=row+8;
            if(dy>=0 && dy/gap<5 && dy%gap<row){g_appearance_sel=dy/gap;appearance_change(g_appearance_sel);}
            return 1;
        }
        if (g_category == 6) {
            if(my>=g_py+3*row && my<g_py+4*row-4) {
                if(g_restart_confirm)desktop_reboot();else g_restart_confirm=1;
            }else g_restart_confirm=0;
            return 1;
        }
        if (g_category == 1) {
            int cnt=gfx_mode_count(),rows=display_rows();
            if(cnt==0 || rows==0)return 1;
            int dy=my-g_py,footer=g_ph-3*row;
            if(dy>=3*row && dy<3*row+rows*row) {
                int i=g_disp_top+(dy-3*row)/row;
                if(i<cnt){g_disp_sel=i;g_disp_msg=0;}
            } else if(dy>=footer && dy<footer+row) {
                g_disp_sel+=(mx<cx+cw/2)?-rows:rows;
                display_visible();g_disp_msg=0;
            } else if(dy>=footer+row && dy<footer+2*row) {
                if(mx<cx+cw/2)display_save();else display_safe();
            }
            return 1;
        }
        if (g_category == 4) {
            if (g_pw_step == 0) {
                if (mx >= cx + 12 && mx < cx + 112 && my >= g_py + 64 && my < g_py + 88) {
                    g_pw_step = 1; g_pw_msg = 0; return 1;
                }
            } else if (g_pw_step == 4) {
                g_pw_step = 0; g_pw_old_len = g_pw_new_len = g_pw_confirm_len = 0; g_pw_msg = 0;
                return 1;
            }
            return 1;
        }
        return 1;
    }
    return 0;
}
