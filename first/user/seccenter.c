// seccenter.c - 安全中心: 用户与权限 / 数据加密 / 系统审计 / 系统配置
//
// 整合三大支柱的可视化入口:
//   安全 - 用户账户(明文口令, 符合项目既定策略)、角色权限、加密演示、审计日志
//   稳定 - 展示内核 syslog 中的安全/错误事件
//   自由 - 直接读写 /etc/fsos.conf 配置, 自定义系统行为
#include "seccenter.h"
#include "window.h"
#include "theme_api.h"
#include "cjk.h"
#include "gui.h"
#include "kb.h"
#include "user.h"
#include "perm.h"
#include "syslog.h"
#include "crypto.h"
#include "config.h"
#include "kheap.h"
#include "kutil.h"

static int sc_sec = 0;   // 0 用户  1 加密  2 审计  3 配置
static int sc_sel = 0;
static int sc_x, sc_y, sc_w, sc_h;
static char sc_status[64];
static char sc_enc[80];
static char sc_dec[80];

void seccenter_open(void){
    sc_sec = 0; sc_sel = 0; sc_status[0] = 0; sc_enc[0] = 0; sc_dec[0] = 0;
}

static uint8_t C(int t){ return theme_get_color_idx((color_token_t)t); }

// ---- 加密演示 (仅演示, 不是用户数据保护) ----
// 用固定示例文本 + 硬编码口令 "master-key" 走一遍 XTEA 加解密, 用于验证保密链路可用。
// 它不加密任何用户文件, 也不参与账户口令存储 —— 本系统的账户口令按既定策略明文存储
// (见 kernel/core/crypto.h:4-5 与 REPAIR_NOTES.md:55), 打开本页不代表数据被保护。
// 缓冲区大小: kmalloc(pl+16) 满足 crypto.h:17 的 "out 须 >= inlen+8"; 解密输出 <= 密文长度。
static void do_crypto_demo(void){
    const char* plain = "FSOS 机密数据 2026-10-03";
    int pl = k_strlen(plain);
    uint8_t* enc = kmalloc(pl + 16);
    uint8_t* dec = kmalloc(pl + 16);
    if (!enc || !dec) {   // 分配失败时只释放真正拿到的块 (不依赖 kfree(NULL) 的语义)
        if (enc) kfree(enc);
        if (dec) kfree(dec);
        k_strncpy(sc_status, "内存不足, 演示未执行", sizeof sc_status);
        return;
    }
    int enclen = 0, declen = 0;
    crypto_encrypt("master-key", (const uint8_t*)plain, pl, enc, &enclen);
    static const char* hx = "0123456789ABCDEF";
    int p = 0;
    // 写入前先确认剩余空间够 2 个十六进制字符 + 结束符 (sc_enc 共 80 字节)
    for(int i=0;i<enclen && p + 3 <= (int)sizeof sc_enc;i++){
        uint8_t b = enc[i]; sc_enc[p++]=hx[b>>4]; sc_enc[p++]=hx[b&0xF];
    }
    sc_enc[p]=0;
    crypto_decrypt("master-key", enc, enclen, dec, &declen);
    k_memcpy(sc_dec, dec, declen < 79 ? declen : 79);
    sc_dec[declen < 79 ? declen : 79] = 0;
    kfree(enc); kfree(dec);
    k_strncpy(sc_status, "演示: 示例文本已加密并成功还原", sizeof sc_status);
    syslog(SYSLOG_SECURITY, "seccenter: crypto demo executed (XTEA, demo only)");
}

static void do_add_user(void){
    char name[16]={0}, pass[16]={0}, role[4]={0}; int nl=0, pl=0, rl=0;
    DialogField f[3];
    f[0].label="用户名"; f[0].buf=name; f[0].len=&nl; f[0].max=15; f[0].secret=0;
    f[1].label="密码";   f[1].buf=pass; f[1].len=&pl; f[1].max=15; f[1].secret=1;
    f[2].label="角色0/1";f[2].buf=role; f[2].len=&rl; f[2].max=3;  f[2].secret=0;
    if(gui_dialog_form("新增用户", f, 3, "添加", "取消") && name[0]){
        uint8_t r = (role[0]=='1') ? ROLE_ADMIN : ROLE_NORMAL;
        if(user_add(name, pass, r)==0){ user_save(); k_strncpy(sc_status,"用户已添加",sizeof sc_status);
            syslog(SYSLOG_SECURITY, "seccenter: user added '%s'", name); }
        else k_strncpy(sc_status, "添加失败(重名?)", sizeof sc_status);
    }
}
static void do_chpass(void){
    if(sc_sel<0 || sc_sel>=user_count()) return;
    char pass[16]={0}; int pl=0;
    DialogField f[1];
    f[0].label="新密码"; f[0].buf=pass; f[0].len=&pl; f[0].max=15; f[0].secret=1;
    if(gui_dialog_form("修改密码", f, 1, "确定", "取消")){
        if(user_setpass(sc_sel, pass)==0){ user_save(); k_strncpy(sc_status,"密码已修改",sizeof sc_status);
            syslog(SYSLOG_SECURITY, "seccenter: password changed for '%s'", user_get(sc_sel)->name); }
    }
}

void seccenter_draw(int x, int y, int w, int h){
    sc_x=x; sc_y=y; sc_w=w; sc_h=h;
    uint8_t bg=C(COLOR_BG_PANEL), fg=C(COLOR_FG), soft=C(COLOR_FG_SOFT),
           acc=C(COLOR_ACCENT), hover=C(COLOR_HOVER), warn=C(COLOR_WARNING);
    gfx_fill_idx(x,y,x+w-1,y+h-1,bg);
    cjk_ui_text(x+8,y+4,"安全中心",fg,bg);
    const char* tabs[4]={"1 用户","2 加密","3 审计","4 配置"};
    for(int i=0;i<4;i++) cjk_ui_text(x+8+i*72, y+22, tabs[i], i==sc_sec?acc:soft, bg);
    gfx_fill_idx(x, y+40, x+w-1, y+40, acc);

    int top = y+48;
    if(sc_sec==0){
        cjk_ui_text(x+8, top, "用户与权限（管理员可增删/改密）", soft, bg);
        int n = user_count(); if(n<=0) n=1;
        if(sc_sel<0) sc_sel=0;
        if(sc_sel>=user_count()) sc_sel=user_count()-1;
        if(sc_sel<0) sc_sel=0;
        int rows=(h-48-30)/18; if(rows<1) rows=1;
        for(int i=0;i<user_count() && i<rows;i++){
            int yy=top+20+i*18; uint8_t rb=i==sc_sel?hover:bg;
            gfx_fill_idx(x+4,yy,x+w-5,yy+16,rb);
            const UserRec* u=user_get(i);
            char line[48]; int p=0;
            const char* nm=u?u->name:"?"; while(*nm&&p<16) line[p++]=*nm++;
            line[p++]=':';
            const char* rl=u?(u->role==ROLE_ROOT?"root":(u->role==ROLE_ADMIN?"admin":"user")):"?";
            while(*rl&&p<40) line[p++]=*rl++;
            line[p]=0;
            cjk_ui_text(x+12,yy+2,line,fg,rb);
        }
        cjk_ui_text(x+8,y+h-20,"A 新增 | P 改密 | D 删除 | ↑↓ 选择",soft,bg);
    } else if(sc_sec==1){
        // 措辞明确: 本页是算法演示, 不是用户数据保护 (口令仍为明文存储, 见文件头注释)。
        cjk_ui_text(x+8, top, "数据加密演示（XTEA）", soft, bg);
        cjk_ui_text(x+8, top+22, "示例密文(HEX):", soft, bg);
        cjk_ui_text(x+8, top+40, sc_enc[0]?sc_enc:"（按 E 加密演示）", fg, bg);
        cjk_ui_text(x+8, top+66, "还原示例明文:", soft, bg);
        cjk_ui_text(x+8, top+84, sc_dec[0]?sc_dec:"-", fg, bg);
        cjk_ui_text_ellipsis(x+8, y+h-20, "E 演示加解密 — 不保护用户数据", w-16, soft, bg);
    } else if(sc_sec==2){
        cjk_ui_text(x+8, top, "系统审计日志（安全事件）", soft, bg);
        int cnt=syslog_count(), shown=0;
        for(int i=cnt-1;i>=0 && shown<8;i--){
            int lv; char buf[100];
            if(syslog_read(i,&lv,buf,sizeof buf)<0) continue;
            if(lv!=SYSLOG_SECURITY) continue;
            cjk_ui_text_ellipsis(x+8, top+20+shown*16, buf, w-16, warn, bg);
            shown++;
        }
        if(shown==0) cjk_ui_text(x+8, top+20, "（暂无安全事件）", soft, bg);
    } else {
        cjk_ui_text(x+8, top, "系统配置（可自定义，持久化 /etc/fsos.conf）", soft, bg);
        int n=config_count(); if(sc_sel>=n) sc_sel=n-1; if(sc_sel<0) sc_sel=0;
        int rows=(h-48-30)/18; if(rows<1) rows=1;
        for(int i=sc_sel;i<n && i<sc_sel+rows;i++){
            int yy=top+20+(i-sc_sel)*18; uint8_t rb=i==sc_sel?hover:bg;
            gfx_fill_idx(x+4,yy,x+w-5,yy+16,rb);
            char line[80]; int p=0;
            // 边界核对: 键名 <=24, ':' 1 字节, 值 <=70 -> line[80] 内最大下标 70, 不会越界;
            // config_key/config_val 越界返回 NULL, 下面的 while 条件已判空。
            const char* k=config_key(i); while(k&&*k&&p<24) line[p++]=*k++;
            line[p++]=':';
            const char* v=config_val(i); while(v&&*v&&p<70) line[p++]=*v++;
            line[p]=0;
            cjk_ui_text(x+12,yy+2,line,fg,rb);
        }
        cjk_ui_text(x+8,y+h-20,"↑↓ 选择 | Enter 切换布尔",soft,bg);
    }
    // 默认提示与实际策略保持一致: 账户口令按既定策略明文存储 (非哈希), 加密页只是演示。
    cjk_ui_text_ellipsis(x+8, y+h-6, sc_status[0]?sc_status:"账户口令为明文存储 | 加密页仅为演示", w-16, soft, bg);
}

int seccenter_key(int k){
    if(k=='1'){ sc_sec=0; sc_sel=0; sc_status[0]=0; return 1; }
    if(k=='2'){ sc_sec=1; sc_status[0]=0; return 1; }
    if(k=='3'){ sc_sec=2; sc_status[0]=0; return 1; }
    if(k=='4'){ sc_sec=3; sc_sel=0; sc_status[0]=0; return 1; }
    if(k==KEY_ESC) return GUI_KEY_CLOSE;

    if(sc_sec==0){
        int n=user_count(); if(n<=0) n=1;
        if(k==KEY_UP){ if(sc_sel>0) sc_sel--; return 1; }
        if(k==KEY_DOWN){ if(sc_sel<n-1) sc_sel++; return 1; }
        if(!perm_can_modify()){ k_strncpy(sc_status,"需要管理员权限",sizeof sc_status); return 1; }
        if(k=='a'||k=='A'){ do_add_user(); return 1; }
        if(k=='p'||k=='P'){ do_chpass(); return 1; }
        if(k=='d'||k=='D'){
            if(sc_sel>=0 && sc_sel<n){
                if(user_remove(sc_sel)==0){ user_save(); k_strncpy(sc_status,"已删除用户",sizeof sc_status);
                    syslog(SYSLOG_SECURITY,"seccenter: user removed idx=%d",sc_sel); }
                else k_strncpy(sc_status,"无法删除(最后管理员?)",sizeof sc_status);
            }
            return 1;
        }
    } else if(sc_sec==1){
        if(k=='e'||k=='E'){ do_crypto_demo(); return 1; }
    } else if(sc_sec==3){
        int n=config_count();
        if(k==KEY_UP){ if(sc_sel>0) sc_sel--; return 1; }
        if(k==KEY_DOWN){ if(sc_sel<n-1) sc_sel++; return 1; }
        if(k==KEY_ENTER){
            const char* kk=config_key(sc_sel); const char* vv=config_val(sc_sel);
            if(kk&&vv){ config_set(kk, config_get_bool(kk,0)?"0":"1"); }
            return 1;
        }
    }
    return 1;
}

int seccenter_on_mouse(int x, int y, int down){ (void)x;(void)y;(void)down; return 0; }
int seccenter_tick(void){ return 0; }
