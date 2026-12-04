// browser.c - FSOS 原生 Chrome 风格浏览器
//
// 设计目标: 作为系统自带应用长期维护, 而非演示样例. 功能包括:
//   * Chrome 风格界面: 标签条 + Omnibox 地址栏 + 红/黄/绿/蓝窗口控制按钮 + Chrome 配色
//   * 地址栏直接输入网址回车访问; 前进/后退/刷新/主页
//   * 复用系统网络栈 (DNS 解析 -> TCP 三次握手 -> HTTP GET -> 取回 body) 真实下载网页
//   * 内置极简 HTML 渲染器: 标题层级 / 段落 / 无序列表 / 加粗 / 链接(可点击跳转) / 分隔线
//   * 鼠标滚轮 / 方向键 / 滚动条 滚动; 离线时网络栈自动进入模拟模式仍可演示全流程
//
// 线程模型: 取网页在后台内核线程中进行, 主线程(WM)保持响应并显示"正在加载"与
// 各阶段日志, 取回后解析并渲染. 网络栈自身有独立 net 线程周期性轮询.
#include "browser.h"

#include <stdint.h>

#include "window.h"
#include "net.h"
#include "gfx.h"
#include "vga.h"
#include "cjk.h"
#include "kb.h"
#include "idt.h"     // get_ticks / sleep_ms
#include "sched.h"   // sched_create_thread / sched_exit

// ------------------------------------------------------------------
// 常量
// ------------------------------------------------------------------
#define BLINE 200            // 单行文本缓冲(字节)
#define BSPAN 6              // 单行最多链接片段数
// 静态占用预算 (内核受 640KB 常规内存约束, 见 micropython/ports/fsos/Makefile:53-54):
//   sizeof(bline_t) = 201(text) + 3(对齐填充) + 3*4(len/color/nspan) + 6*12(bspan_t) = 288 字节
//   g_lines: 400 * 288 = 115200 字节 (~112.5KB); 改动前 2200 * 288 = 633600 字节
//   g_body : 32768 字节; 改动前 65536
//   合计 ~144.5KB (改动前 ~682.8KB, 省 ~538KB)
// 折衷: 单行可容纳的字节数 (BLINE) 不变, 因此折行/链接高亮行为不变;
// 减少的是"整页最多渲染多少行"与"原始 HTML 最多抓多少字节":
//   400 行 * 18px 行高 = 7200px 正文; 超长页面会像旧版一样在末尾被截断。
#define BROWSER_MAX_LINES 400
#define BODY_CAP 32768       // 原始 HTML body 缓冲 (超出部分截断)
#define NLOG 8
#define NHIST 40
#define NLINK 64
#define TAB_H 22
#define TOOL_H 36
#define STATUS_H 20
#define SCROLL_W 10

// 链接/状态机
enum { ST_BLANK = 0, ST_LOADING, ST_DONE, ST_ERROR };

// ------------------------------------------------------------------
// 数据结构
// ------------------------------------------------------------------
typedef struct { int s, e, link; } bspan_t;
typedef struct {
    char    text[BLINE + 1];
    int     len;
    int     color;
    int     nspan;
    bspan_t span[BSPAN];
} bline_t;

// ------------------------------------------------------------------
// 静态状态 (BSS)
// ------------------------------------------------------------------
// 这两块是浏览器唯一的"大件": 32KB + 400*288B (~112.5KB), 见上方常量处的占用说明。
static char     g_body[BODY_CAP] __attribute__((section(".bss")));
static bline_t  g_lines[BROWSER_MAX_LINES] __attribute__((section(".bss")));
static int      g_nlines;

static char     g_title[128];
static char     g_status[160];
static char     g_errmsg[160];

static char     g_url[256];
static int      g_url_len;
static int      g_url_focus;

static int      g_state;
static int      g_top;             // 视口首行
static int      g_content_x;       // 内容区左上(绘制期计算, 供命中)
static int      g_content_y;
static int      g_content_w;       // 内容区宽度(用于折行), open 时给默认
static int      g_content_h;

static int      g_fetching;        // 后台线程正在取
static int      g_do_fetch;        // 请求主线程启动取数据线程
static int      g_dirty_req;       // 取完后请求一次重绘
static char     g_fetch_url[256];

static char     g_hist[NHIST][256];
static int      g_hn, g_hc;        // 历史长度 / 当前位置

static char     g_links[NLINK][256];
static int      g_nlink;

static char     g_log[NLOG][120];
static int      g_nlog;

// 几何(供 on_mouse 命中)与绘制期状态
static int g_cx, g_cy, g_cw, g_ch;
static int g_tool_y;
typedef struct { int x, y, w, h, id; } gbtn_t;
static gbtn_t g_btn[5];            // 0退 1进 2刷 3首 4前往
static gbtn_t g_omni;
static int g_scroll_sx, g_scroll_sy, g_scroll_sh, g_scroll_th, g_scroll_ty;

// 解析期临时缓冲
static char    g_ctext[BLINE];
static int     g_clen, g_used, g_nspan, g_ccolor;
static bspan_t g_span[BSPAN];
static int     g_pending_bullet;

// ------------------------------------------------------------------
// 最小字符串工具 (不依赖 libc)
// ------------------------------------------------------------------
static int  b_len(const char* s){ int n=0; while(s&&s[n]) n++; return n; }
static void b_cpy(char* d, const char* s){ int i=0; if(!s){d[0]=0;return;} while(s[i]){ d[i]=s[i]; i++; } d[i]=0; }
static int  b_cmp(const char* a, const char* b){ if(!a||!b) return 0; while(*a && *a==*b){a++;b++;} return *a==*b; }
static int  b_ncmp(const char* a, const char* b, int n){ for(int i=0;i<n;i++){ if(a[i]!=b[i]) return 0; if(!a[i]) return 1; } return 1; }
static int  b_tolower(int c){ if(c>='A'&&c<='Z') return c+32; return c; }
static void b_cat(char* d, const char* s){ int i=b_len(d); while(*s) d[i++]=*s++; d[i]=0; }

// ------------------------------------------------------------------
// 字符宽度 (与 cjk_text 一致: ASCII 8px, 其它 16px)
// ------------------------------------------------------------------
static int cp_adv_of(const unsigned char* p, int* clen){
    unsigned c = p[0];
    if (c < 0x80)       { *clen = 1; return 8;  }
    if (c >= 0xC2 && c <= 0xDF) { *clen = 2; return 16; }
    if (c >= 0xE0 && c <= 0xEF) { *clen = 3; return 16; }
    if (c >= 0xF0 && c <= 0xF4) { *clen = 4; return 16; }
    *clen = 1; return 8;
}
static int text_w_n(const char* s, int n){
    int i=0, w=0;
    while (i < n){
        int cl; int adv = cp_adv_of((const unsigned char*)(s+i), &cl);
        if (i+cl > n) break;
        w += adv; i += cl;
    }
    return w;
}
// 返回在 x 像素处对应的字节下标(用于链接命中)
static int char_index_at_x(const char* s, int x){
    int i=0, w=0; int len = b_len(s);
    while (i < len){
        int cl; int adv = cp_adv_of((const unsigned char*)(s+i), &cl);
        if (w + adv > x) return i;
        w += adv; i += cl;
    }
    return i;
}

// ------------------------------------------------------------------
// 文本发射 / 折行
// ------------------------------------------------------------------
static void flush_line(void){
    if (g_nlines < BROWSER_MAX_LINES){
        bline_t* L = &g_lines[g_nlines];
        for (int k=0;k<g_clen;k++) L->text[k] = g_ctext[k];
        L->text[g_clen] = 0; L->len = g_clen; L->color = g_ccolor;
        L->nspan = g_nspan;
        for (int k=0;k<g_nspan;k++) L->span[k] = g_span[k];
        g_nlines++;
    }
    g_clen = 0; g_used = 0; g_nspan = 0;
}

static void emit_codepoint(const unsigned char* p, int n, int adv, int color, int link){
    if (g_content_w > 0 && g_clen > 0 && g_used + adv > g_content_w) flush_line();
    if (g_clen + n > BLINE) flush_line();
    for (int k=0;k<n;k++) if (g_clen < BLINE) g_ctext[g_clen++] = p[k];
    g_used += adv;
    g_ccolor = color;
    int idx = g_clen - n;                 // 起始字节下标
    if (link >= 0){
        if (g_nspan > 0 && g_span[g_nspan-1].link == link && g_span[g_nspan-1].e == idx){
            g_span[g_nspan-1].e = g_clen;
        } else if (g_nspan < BSPAN){
            g_span[g_nspan].s = idx; g_span[g_nspan].e = g_clen; g_span[g_nspan].link = link; g_nspan++;
        }
    }
}

static void emit_cp(int cp, int color, int link){
    unsigned char buf[5]; int n;
    if (cp < 0x80){ buf[0]=(unsigned char)cp; n=1; }
    else if (cp < 0x800){ buf[0]=0xC0|(cp>>6); buf[1]=0x80|(cp&0x3F); n=2; }
    else { buf[0]=0xE0|(cp>>12); buf[1]=0x80|((cp>>6)&0x3F); buf[2]=0x80|(cp&0x3F); n=3; }
    emit_codepoint(buf, n, (cp<0x80)?8:16, color, link);
}

static int entity_cp(const char* e){
    if (b_cmp(e,"amp"))  return '&';
    if (b_cmp(e,"lt"))   return '<';
    if (b_cmp(e,"gt"))   return '>';
    if (b_cmp(e,"quot")) return '"';
    if (b_cmp(e,"apos")) return '\'';
    if (b_cmp(e,"nbsp")) return ' ';
    if (e[0]=='#'){
        int v=0; const char* p=e+1;
        if (p[0]=='x'||p[0]=='X'){ p++; while((*p>='0'&&*p<='9')||(*p>='a'&&*p<='f')||(*p>='A'&&*p<='F')){ int d; char c=*p; if(c>='0'&&c<='9')d=c-'0'; else if(c>='a'&&c<='f')d=c-'a'+10; else d=c-'A'+10; v=v*16+d; p++; } }
        else { while(*p>='0'&&*p<='9'){ v=v*10+(*p-'0'); p++; } }
        if (v>0) return v;
    }
    return 0;
}

// 解码实体并逐字发射
static void emit_text(const char* s, int len, int color, int link){
    int i=0;
    if (g_pending_bullet){
        static const unsigned char bul[] = {0xE2,0x80,0xA2,0x20}; // "• "
        emit_codepoint(bul, 4, 16+8, color, link);
        g_pending_bullet = 0;
    }
    while (i < len){
        unsigned char c = (unsigned char)s[i];
        if (c == '&'){
            int j=i+1; char ent[16]; int eo=0;
            while (j < len && s[j] != ';' && eo < 15 && s[j] != '<') ent[eo++] = s[j++];
            if (j < len && s[j] == ';'){
                ent[eo] = 0; i = j+1;
                int cp = entity_cp(ent);
                if (cp > 0) emit_cp(cp, color, link);
                continue;
            }
            emit_codepoint(s+i, 1, 8, color, link); i++; continue;
        }
        int adv, cl;
        if (c < 0x80)            { adv=8;  cl=1; }
        else if (c>=0xC2&&c<=0xDF){ adv=16; cl=2; }
        else if (c>=0xE0&&c<=0xEF){ adv=16; cl=3; }
        else if (c>=0xF0&&c<=0xF4){ adv=16; cl=4; }
        else { i++; continue; }
        if (i+cl > len) { cl=1; adv=8; }
        emit_codepoint((const unsigned char*)(s+i), cl, adv, color, link);
        i += cl;
    }
}

// ------------------------------------------------------------------
// HTML 解析
// ------------------------------------------------------------------
static int tag_eq(const char* tn, int tnlen, const char* name){
    int nl=0; while(name[nl]) nl++;
    if (tnlen != nl) return 0;
    for (int i=0;i<nl;i++){ char a=b_tolower((unsigned char)tn[i]); if (a != name[i]) return 0; }
    return 1;
}

// 在标签内容 [p, p+len) 中查找属性 name="value"
static int find_attr(const char* p, int len, const char* name, char* out, int outsz){
    int nl = b_len(name);
    for (int i=0; i+nl < len; i++){
        if (b_ncmp(p+i, name, nl) && (p[i+nl]=='=' || p[i+nl]==' ')){
            int k = i+nl;
            while (k < len && p[k]==' ') k++;
            if (k < len && p[k]=='='){ k++; while(k<len && p[k]==' ')k++;
                char q=0; if(p[k]=='"'||p[k]=='\''){ q=p[k]; k++; }
                int o=0;
                while (k < len && (q ? p[k]!=q : (p[k]!=' '&&p[k]!='>'&&p[k]!='/'&&p[k]!='\t'&&p[k]!='\r'&&p[k]!='\n'))){
                    if (o < outsz-1) out[o++] = p[k++]; else break;
                }
                out[o]=0; return 1;
            }
        }
    }
    return 0;
}

static int add_link(const char* href){
    if (g_nlink >= NLINK) return -1;
    b_cpy(g_links[g_nlink], href);
    return g_nlink++;
}

static void append_title(const char* s, int len){
    int i=0; int base = b_len(g_title);
    while (i < len && base < (int)sizeof(g_title)-1){
        unsigned char c=(unsigned char)s[i];
        if (c=='&'){
            int j=i+1; char ent[16]; int eo=0;
            while(j<len && s[j]!=';' && eo<15 && s[j]!='<') ent[eo++]=s[j++];
            if(j<len && s[j]==';'){ ent[eo]=0; i=j+1; int cp=entity_cp(ent); if(cp>0 && cp<128) g_title[base++]=(char)cp; continue; }
            g_title[base++]=(char)c; i++; continue;
        }
        g_title[base++] = (char)c; i++;
    }
    g_title[base]=0;
}

static void derive_title(void){
    if (g_title[0]) return;
    // 从 <title> 或首个 <h1> 提取
    const char* b = g_body;
    const char* t = 0;
    for (int i=0;i<b_len(b);i++){
        if (b_tolower(b[i])=='<' && b_tolower(b[i+1])=='t' && b_tolower(b[i+2])=='i' && b_tolower(b[i+3])=='t' && b_tolower(b[i+4])=='l' && b_tolower(b[i+5])=='e'){
            int j=i+6; while(j<b_len(b)&&b[j]!='>')j++; j++;
            int k=j; while(k<b_len(b)&&b[k]!='<')k++;
            int n=k-j; if(n>0&&n<(int)sizeof(g_title)){ for(int x=0;x<n;x++) g_title[x]=b[j+x]; g_title[n]=0; return; }
        }
    }
    b_cpy(g_title, "FSOS Chrome");
}

static void b_parse(void){
    g_nlines = 0; g_nlink = 0; g_title[0] = 0;
    g_clen = 0; g_used = 0; g_nspan = 0; g_ccolor = COL_BLACK;
    int n = b_len(g_body);
    int i = 0;
    int skip = 0;          // 1=script 2=style 3=title
    int bold = 0;
    int link = -1;
    int heading = 0;       // 当前标题层级(>0)
    while (i < n){
        if (g_body[i] == '<'){
            int j = i+1;
            if (g_body[j]=='!'){
                if (j+2 < n && g_body[j+1]=='-' && g_body[j+2]=='-'){
                    int e=i+2; while(e+2<n && !(g_body[e]=='-'&&g_body[e+1]=='-'&&g_body[e+2]=='>')) e++;
                    i = (e+2<n)? e+3 : n; continue;
                } else { int e=i; while(e<n && g_body[e]!='>') e++; i=e+1; continue; }
            }
            int tagstart = j;
            while (j<n && g_body[j]!='>' && g_body[j]!=' ' && g_body[j]!='/' && g_body[j]!='\t' && g_body[j]!='\n' && g_body[j]!='\r') j++;
            int namelen = j - tagstart;
            int closing = (namelen>0 && g_body[tagstart]=='/') ? 1 : 0;
            const char* tn = g_body + (closing ? tagstart+1 : tagstart);
            int tnlen = namelen - (closing?1:0);
            if (tnlen>0 && tn[tnlen-1]=='/') tnlen--;        // 自闭合尾斜杠
            int e = i; while (e<n && g_body[e]!='>') e++;
            const char* tagbody = g_body + tagstart;
            int tagbodylen = e - tagstart;

            if (tag_eq(tn,tnlen,"script")) skip = closing?0:1;
            else if (tag_eq(tn,tnlen,"style")) skip = closing?0:2;
            else if (tag_eq(tn,tnlen,"title")) skip = closing?0:3;
            else if (tag_eq(tn,tnlen,"b") || tag_eq(tn,tnlen,"strong")) bold = closing?0:1;
            else if (tag_eq(tn,tnlen,"i") || tag_eq(tn,tnlen,"em")) { /* 仅标记, 无独立字体 */ }
            else if (tag_eq(tn,tnlen,"a")){
                if (!closing){
                    char href[256];
                    if (find_attr(tagbody, tagbodylen, "href", href, sizeof href)) link = add_link(href);
                    else link = -1;
                } else link = -1;
            }
            else {
                // 块级标签
                int isBlock = tag_eq(tn,tnlen,"p")||tag_eq(tn,tnlen,"div")||tag_eq(tn,tnlen,"li")||
                              tag_eq(tn,tnlen,"ul")||tag_eq(tn,tnlen,"ol")||tag_eq(tn,tnlen,"blockquote")||
                              tag_eq(tn,tnlen,"header")||tag_eq(tn,tnlen,"footer")||tag_eq(tn,tnlen,"section")||
                              tag_eq(tn,tnlen,"article")||tag_eq(tn,tnlen,"nav")||tag_eq(tn,tnlen,"table")||
                              tag_eq(tn,tnlen,"tr")||tag_eq(tn,tnlen,"td")||tag_eq(tn,tnlen,"th");
                int isH = (tnlen>=2 && tn[0]=='h' && tn[1]>='1' && tn[1]<='6');
                int isBr = tag_eq(tn,tnlen,"br");
                int isHr = tag_eq(tn,tnlen,"hr");
                if (isH){
                    heading = closing?0:(tn[1]-'0');
                    if (!closing){ flush_line(); }
                    else { flush_line(); flush_line(); }
                } else if (isBr){
                    flush_line();
                } else if (isHr){
                    flush_line();
                    int cnt = (g_content_w>0)? (g_content_w/8) : 40;
                    for (int q=0;q<cnt;q++){ if(g_clen<BLINE) g_ctext[g_clen++]='-'; g_used+=8; }
                    flush_line();
                } else if (isBlock){
                    flush_line();
                    if (!closing) flush_line();
                    if (tag_eq(tn,tnlen,"li") && !closing) g_pending_bullet = 1;
                    if (closing) flush_line();
                }
            }
            i = e+1;
        } else {
            int j=i; while(j<n && g_body[j]!='<') j++;
            int tlen = j-i;
            if (skip==1 || skip==2){ i=j; continue; }
            if (tlen > 0){
                if (skip==3) append_title(g_body+i, tlen);
                else {
                    int color = (link>=0)? COL_LBLUE : (heading? COL_TITLEBG : COL_BLACK);
                    emit_text(g_body+i, tlen, color, link);
                }
            }
            i = j;
        }
    }
    flush_line();
}

// ------------------------------------------------------------------
// 网络: 取数据线程 + 日志
// ------------------------------------------------------------------
static void browser_log(const char* msg, int color){
    (void)color;
    if (g_nlog < NLOG) { b_cpy(g_log[g_nlog], msg); g_nlog++; }
    else { for (int i=0;i<NLOG-1;i++) b_cpy(g_log[i], g_log[i+1]); b_cpy(g_log[NLOG-1], msg); }
    b_cpy(g_status, msg);
}

static const char* BROWSER_HOME =
    "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>FSOS Chrome 主页</title></head>"
    "<body>"
    "<h1>欢迎使用 FSOS Chrome</h1>"
    "<p>这是运行在自研内核 <b>FSOS</b> 上的原生浏览器, 复用系统的 DNS + TCP + HTTP 网络栈真实下载网页。</p>"
    "<p>在上方地址栏输入网址(例如 example.com)并按回车, 即可发起 DNS 解析、TCP 三次握手与 HTTP GET, 并渲染返回的正文。</p>"
    "<h2>快速开始</h2>"
    "<ul>"
    "<li>点击地址栏, 输入 example.com, 按回车</li>"
    "<li>点击下方链接体验页面内跳转</li>"
    "<li>使用鼠标滚轮或方向键 / PageUp/PageDown 滚动页面</li>"
    "</ul>"
    "<p><a href=\"http://example.com\">访问 example.com (演示真实/模拟网络栈)</a></p>"
    "<p><a href=\"home\">返回本主页</a></p>"
    "<h2>关于网络</h2>"
    "<p>当真实网络不可用时, 系统会自动进入<b>模拟模式</b>: 仍完整走一遍 DNS / TCP / HTTP 流程并打印各阶段日志, 最终生成一份示例页面, 便于观察每一步结果。</p>"
    "</body></html>";

static void do_load(const char* url){
    if (b_cmp(url, "home")){
        b_cpy(g_body, BROWSER_HOME);
        g_title[0] = 0; b_parse();
    } else {
        int off = 0;
        int n = net_wget(url, g_body, BODY_CAP-1, &off, browser_log);
        if (n < 0){
            b_cpy(g_errmsg, "下载失败: 网络不可用且模拟流程也未完成");
            b_cpy(g_body, "<h1>无法访问</h1><p>该地址当前无法连接。请检查网络或稍后重试。</p>");
            g_title[0]=0; b_parse();
            g_state = ST_ERROR; g_dirty_req = 1; return;
        }
        g_body[n] = 0;
        g_title[0] = 0; b_parse();
    }
    derive_title();
    g_top = 0;
    g_state = ST_DONE;
    g_dirty_req = 1;
}

static void browser_worker(void){
    do_load(g_fetch_url);
    g_fetching = 0;
    g_dirty_req = 1;
    sched_exit();
}

// ------------------------------------------------------------------
// URL 规范化 / 导航 / 历史
// ------------------------------------------------------------------
static void normalize_url(const char* in, char* out){
    if (b_cmp(in, "home")) { b_cpy(out, "home"); return; }
    // 是否含 "://"
    int has = 0;
    for (int i=0;i<b_len(in)-2;i++){ if(in[i]==':'&&in[i+1]=='/'&&in[i+2]=='/'){ has=1; break; } }
    if (has){ b_cpy(out, in); return; }
    // 去首尾空白(简单)
    const char* p = in; while(*p==' '||*p=='\t')p++;
    b_cpy(out, "http://");
    b_cat(out, p);
}

static void pretty_url(const char* in, char* out){
    if (b_cmp(in, "home")){ b_cpy(out, "home"); return; }
    if (b_ncmp(in, "http://", 7)) b_cpy(out, in+7);
    else if (b_ncmp(in, "https://", 8)) b_cpy(out, in+8);
    else b_cpy(out, in);
}

static void hist_push(const char* url){
    if (g_hn > 0 && b_cmp(g_hist[g_hn-1], url)) return;
    if (g_hc < g_hn-1) g_hn = g_hc+1;       // 截断前向历史
    if (g_hn < NHIST){ b_cpy(g_hist[g_hn], url); g_hn++; g_hc = g_hn-1; }
}

static void perform_fetch(const char* url){
    if (g_fetching) return;
    b_cpy(g_fetch_url, url);
    char pretty[256]; pretty_url(url, pretty);
    b_cpy(g_url, pretty); g_url_len = b_len(g_url);
    g_status[0]=0; g_nlog=0;
    g_state = ST_LOADING;
    g_do_fetch = 1;
}

static void navigate(const char* raw){
    char norm[256]; normalize_url(raw, norm);
    // 降级路径: 不静默把 https:// 当作 http:// 处理, 而是显式提示且停留当前页 (spec 5.5.3-3)
    if (browser_url_is_https(norm)){ browser_show_unsupported(norm); return; }
    hist_push(norm);
    perform_fetch(norm);
}

// 地址协议判定: 1 = https:// (本浏览器不支持), 0 = 其它
int browser_url_is_https(const char* url){
    return (url && b_ncmp(url, "https://", 8)) ? 1 : 0;
}

// HTTPS 不支持提示: 显示业务化文案, 停留当前页(不改动 g_url/历史), 不崩溃。
void browser_show_unsupported(const char* url){
    (void)url;
    b_cpy(g_status, "暂不支持 HTTPS，请使用 http:// 地址");
    b_cpy(g_errmsg, "暂不支持 HTTPS，请使用 http:// 地址");
    b_cpy(g_body, "<h1>暂不支持 HTTPS</h1><p>当前内置浏览器暂不支持 HTTPS，请改用 http:// 地址访问。</p>");
    g_nlines = 0; g_top = 0;
    g_state = ST_ERROR;
    g_dirty_req = 1;
}

static void back(void){ if (g_hc > 0){ g_hc--; perform_fetch(g_hist[g_hc]); } }
static void fwd(void){ if (g_hc < g_hn-1){ g_hc++; perform_fetch(g_hist[g_hc]); } }
static void reload(void){ if (g_hn > 0) perform_fetch(g_hist[g_hc]); else navigate("home"); }

// ------------------------------------------------------------------
// 几何辅助
// ------------------------------------------------------------------
static int vis_lines(void){
    int lh = 18; // CJK 行高
    int h = (g_content_h > lh) ? g_content_h : lh;
    return h / lh;
}
static int scroll_max(void){
    int v = vis_lines();
    int m = g_nlines - v;
    return (m > 0) ? m : 0;
}

// ------------------------------------------------------------------
// 绘制
// ------------------------------------------------------------------
static void draw_logo(int cx, int cy, int r){
    if (gfx_is_lfb()){
        gfx_disc_aa(cx,            cy - (r*3)/5, r,  0xEA,0x43,0x35); // 红(上)
        gfx_disc_aa(cx - (r*4)/5,  cy + (r*3)/5, r,  0xFB,0xBC,0x05); // 黄(左下)
        gfx_disc_aa(cx + (r*4)/5,  cy + (r*3)/5, r,  0x34,0xA8,0x53); // 绿(右下)
        gfx_disc_aa(cx,            cy,            r*5/9, 0x42,0x85,0xF4); // 蓝心
    } else {
        gfx_fill_round_idx(cx-r, cy-r, cx+r, cy+r, r, COL_LBLUE);
        gfx_fill_idx(cx-r/3, cy-r/3, cx+r/3, cy+r/3, COL_WHITE);
    }
}

static void draw_nav_btn(int id, int bx, int by, int bs, const char* label){
    gfx_fill_round_idx(bx, by, bx+bs-1, by+bs-1, 6, COL_WHITE);
    gfx_round_rect_idx(bx, by, bx+bs-1, by+bs-1, 6, COL_SHADOW);
    cjk_text(bx + (bs-16)/2, by + (bs-16)/2, label, COL_BLACK, COL_WHITE);
    g_btn[id].x = bx; g_btn[id].y = by; g_btn[id].w = bs; g_btn[id].h = bs; g_btn[id].id = id;
}

static void draw_loading(int x, int y, int w, int h){
    gfx_fill_idx(x, y, x+w-1, y+h-1, COL_WHITE);
    cjk_text(x+12, y+14, "正在加载…", COL_ACCENT, COL_WHITE);
    cjk_text(x+12, y+34, g_url[0]?g_url:"", COL_BLACK, COL_WHITE);
    int ly = y+58;
    for (int i=0;i<g_nlog;i++){
        cjk_text(x+12, ly, g_log[i], COL_DGRAY, COL_WHITE);
        ly += 16;
        if (ly > y+h-10) break;
    }
}

static void draw_content(void){
    if (g_nlines == 0) return;
    int lh = 18;
    int x = g_content_x, y = g_content_y;
    int vis = vis_lines();
    for (int li=g_top; li<g_nlines && (li-g_top)<vis; li++){
        bline_t* L = &g_lines[li];
        int yy = y + (li-g_top)*lh;
        if (yy + lh < y || yy > y + g_content_h) continue;
        if (L->len > 0) cjk_text(x, yy, L->text, (uint8_t)L->color, COL_WHITE);
        for (int s=0;s<L->nspan;s++){
            int s0 = L->span[s].s, s1 = L->span[s].e;
            if (s1 <= s0) continue;
            char tmp[BLINE+1]; int o=0;
            for (int k=s0;k<s1 && o<BLINE;k++) tmp[o++] = L->text[k];
            tmp[o]=0;
            int px = x + text_w_n(L->text, s0);
            cjk_text(px, yy, tmp, COL_BLUE, COL_WHITE);
            int ww = cjk_text_w(tmp);
            gfx_rect_idx(px, yy+lh-3, px+ww-1, yy+lh-2, COL_BLUE);
        }
    }
}

static void draw_scrollbar(void){
    if (g_nlines <= vis_lines()) return;
    int sx = g_cx + g_cw - SCROLL_W, sy = g_content_y, sh = g_content_h;
    gfx_fill_idx(sx, sy, sx+SCROLL_W-1, sy+sh-1, COL_PANEL);
    int total = g_nlines;
    int vis = vis_lines();
    int th = (vis * sh) / total; if (th < 12) th = 12;
    int ty;
    int max = scroll_max();
    if (max > 0) ty = sy + (g_top * (sh - th)) / max;
    else ty = sy;
    if (ty < sy) ty = sy;
    if (ty + th > sy + sh) ty = sy + sh - th;
    g_scroll_sx = sx; g_scroll_sy = sy; g_scroll_sh = sh; g_scroll_th = th; g_scroll_ty = ty;
    gfx_fill_round_idx(sx, ty, sx+SCROLL_W-1, ty+th-1, 4, COL_LGRAY);
}

void browser_draw(int x, int y, int w, int h){
    g_cx=x; g_cy=y; g_cw=w; g_ch=h;
    gfx_fill_idx(x, y, x+w-1, y+h-1, COL_WHITE);

    // 标签条
    int tab_y = y, tab_h = TAB_H;
    gfx_fill_idx(x, tab_y, x+w-1, tab_y+tab_h-1, COL_PANEL);
    int tabx = x+4, tabw = (w-8>200)?200:(w-8);
    gfx_fill_round_idx(tabx, tab_y+2, tabx+tabw-1, tab_y+tab_h-1, 6, COL_WHITE);
    cjk_text(tabx+8, tab_y+4, g_title[0]?g_title:"新标签页", COL_BLACK, COL_WHITE);

    // 工具栏
    int tool_y = y + tab_h, tool_h = TOOL_H;
    g_tool_y = tool_y;
    gfx_fill_idx(x, tool_y, x+w-1, tool_y+tool_h-1, COL_PANEL);
    draw_logo(x+12, tool_y + tool_h/2, 9);

    int bx = x+26, by = tool_y + (tool_h-28)/2, bs = 28;
    draw_nav_btn(0, bx, by, bs, "退"); bx += bs+2;   // 后退
    draw_nav_btn(1, bx, by, bs, "进"); bx += bs+2;   // 前进
    draw_nav_btn(2, bx, by, bs, "刷"); bx += bs+2;   // 刷新
    draw_nav_btn(3, bx, by, bs, "首"); bx += bs+2;   // 主页

    // Omnibox 地址栏
    int ox = bx + 8;
    int gw = 30;
    int ow = (x + w - 12) - ox - (gw + 4);
    if (ow < 40) ow = 40;
    int oy = tool_y + (tool_h-26)/2, oh = 26;
    g_omni.x = ox; g_omni.y = oy; g_omni.w = ow; g_omni.h = oh;
    gfx_fill_round_idx(ox, oy, ox+ow-1, oy+oh-1, 8, COL_WHITE);
    gfx_round_rect_idx(ox, oy, ox+ow-1, oy+oh-1, 8, COL_SHADOW);
    cjk_text(ox+6, oy+(oh-16)/2, g_url, COL_BLACK, COL_WHITE);
    if (g_url_focus && ((get_ticks()/400)&1)){
        int cw = cjk_text_w(g_url);
        gfx_fill_idx(ox+6+cw, oy+3, ox+6+cw+1, oy+oh-4, COL_BLACK);
    }
    // 前往按钮
    int gx = ox + ow + 4;
    gfx_fill_round_idx(gx, oy, gx+gw-1, oy+oh-1, 8, COL_ACCENT);
    cjk_text(gx + (gw-16)/2, oy+(oh-16)/2, "去", COL_WHITE, COL_ACCENT);
    g_btn[4].x = gx; g_btn[4].y = oy; g_btn[4].w = gw; g_btn[4].h = oh; g_btn[4].id = 4;

    // 内容区
    int conx = x + 2;
    int cony = tool_y + tool_h + 2;
    int conw = w - 4 - SCROLL_W;
    int conh = h - (tool_y + tool_h + 2) - STATUS_H;
    if (conw < 10) conw = 10;
    if (conh < 10) conh = 10;
    g_content_x = conx; g_content_y = cony; g_content_w = conw; g_content_h = conh;
    gfx_fill_idx(conx, cony, conx+conw-1, cony+conh-1, COL_WHITE);

    if (g_state == ST_LOADING) draw_loading(conx, cony, conw, conh);
    else if (g_state == ST_ERROR) draw_loading(conx, cony, conw, conh);
    else draw_content();

    draw_scrollbar();

    // 状态栏
    int sty = y + h - STATUS_H;
    gfx_fill_idx(x, sty, x+w-1, y+h-1, COL_PANEL);
    gfx_rect_idx(x, sty, x+w-1, sty, COL_SHADOW);
    cjk_text(x+4, sty+3, g_status, COL_BLACK, COL_PANEL);
}

// ------------------------------------------------------------------
// 交互
// ------------------------------------------------------------------
static void do_button(int id){
    if (id == 0) back();
    else if (id == 1) fwd();
    else if (id == 2) reload();
    else if (id == 3) navigate("home");
    else if (id == 4){ if (g_url_len>0) navigate(g_url); }
}

static void do_scroll_click(int my){
    if (g_nlines <= vis_lines()) return;
    int rel = my - g_scroll_sy;
    int sh = g_scroll_sh;
    int max = scroll_max();
    if (rel < g_scroll_th){ if (g_top > 0) g_top--; return; }
    if (rel > sh - g_scroll_th){ if (g_top < max) g_top++; return; }
    // 拖动到比例位置
    int ty = rel - g_scroll_th/2;
    if (ty < 0) ty = 0;
    if (ty > sh - g_scroll_th) ty = sh - g_scroll_th;
    g_top = (ty * max) / (sh - g_scroll_th);
    if (g_top < 0) g_top = 0;
    if (g_top > max) g_top = max;
}

int browser_on_mouse(int mx, int my, int ldown){
    if (ldown == 0) return 0;
    int rx = mx - g_cx, ry = my - g_cy;
    if (rx < 0 || ry < 0 || rx >= g_cw || ry >= g_ch) return 0;

    // 工具栏
    if (ry >= g_tool_y && ry < g_tool_y + TOOL_H){
        for (int i=0;i<5;i++){
            if (mx >= g_btn[i].x && mx < g_btn[i].x + g_btn[i].w &&
                my >= g_btn[i].y && my < g_btn[i].y + g_btn[i].h){
                do_button(g_btn[i].id); return 1;
            }
        }
        if (mx >= g_omni.x && mx < g_omni.x + g_omni.w &&
            my >= g_omni.y && my < g_omni.y + g_omni.h){
            g_url_focus = 1; return 1;
        }
        return 1;
    }

    // 滚动条
    if (rx >= g_cw - SCROLL_W){ do_scroll_click(my); return 1; }

    // 内容区: 链接命中
    if (g_state == ST_DONE){
        int li = g_top + (my - g_content_y) / 18;
        if (li >= 0 && li < g_nlines){
            bline_t* L = &g_lines[li];
            int lx = mx - g_content_x;
            if (lx >= 0 && L->len > 0){
                int idx = char_index_at_x(L->text, lx);
                for (int s=0;s<L->nspan;s++){
                    if (idx >= L->span[s].s && idx < L->span[s].e){
                        navigate(g_links[L->span[s].link]); return 1;
                    }
                }
            }
        }
        g_url_focus = 0;
        return 1;
    }
    return 1;
}

int browser_key(int k){
    if (g_url_focus){
        if (k == KEY_ENTER){ g_url_focus = 0; if (g_url_len>0) navigate(g_url); return 1; }
        if (k == KEY_BS){ if (g_url_len>0) g_url[--g_url_len]=0; return 1; }
        if (k == KEY_ESC){ g_url_focus = 0; return 1; }
        if (k >= 32 && k <= 126 && g_url_len < 255){ g_url[g_url_len++] = (char)k; g_url[g_url_len]=0; return 1; }
        return 1;
    }
    if (k == KEY_WHEEL_UP){ if (g_top>0) g_top--; return 1; }
    if (k == KEY_WHEEL_DOWN){ int m=scroll_max(); if (g_top<m) g_top++; return 1; }
    if (k == KEY_PGUP){ int v=vis_lines(); g_top-=v; if(g_top<0)g_top=0; return 1; }
    if (k == KEY_PGDN){ int v=vis_lines(); g_top+=v; int m=scroll_max(); if(g_top>m)g_top=m; return 1; }
    if (k == KEY_UP){ if (g_top>0) g_top--; return 1; }
    if (k == KEY_DOWN){ int m=scroll_max(); if (g_top<m) g_top++; return 1; }
    if (k == KEY_F5){ reload(); return 1; }
    if (k == 'l' || k == 'L'){ g_url_focus = 1; return 1; }
    return 1; // 全部消费, 避免误关窗口
}

int browser_tick(void){
    if (g_do_fetch){
        g_do_fetch = 0; g_fetching = 1;
        sched_create_thread(browser_worker, "browser");
        return 1;
    }
    if (g_dirty_req){ g_dirty_req = 0; return 1; }
    if (g_state == ST_LOADING) return 1;
    return 0;
}

// ------------------------------------------------------------------
// 生命周期
// ------------------------------------------------------------------
void browser_open(void){
    g_nlines = 0; g_state = ST_BLANK; g_url_focus = 0; g_top = 0;
    g_hn = 0; g_hc = 0; g_nlink = 0; g_fetching = 0; g_do_fetch = 0; g_dirty_req = 0;
    g_content_w = 340; g_content_h = 200;
    g_nlog = 0; g_status[0] = 0; g_title[0] = 0; g_url[0]=0; g_url_len=0;
    navigate("home");
}

void browser_close(void){
    g_fetching = 0; g_do_fetch = 0; g_state = ST_BLANK;
    g_nlines = 0; g_hn = 0; g_hc = 0; g_nlink = 0; g_top = 0;
    g_url[0]=0; g_url_len=0; g_url_focus=0; g_title[0]=0; g_status[0]=0;
}
