// cjk.c - 中英混排文本绘制 (8bpp, 后台缓冲)
// ASCII 字符使用 0xB0000 的 8x8 字体 (BIOS 加载器 / UEFI 加载器均装入);
// 汉字使用内嵌 16x16 常规字库与 24x24 Shell/UI 字库 (见 cjk_font.h)。
#include "cjk.h"
#include "gfx.h"
#include "theme_api.h"
#include "vga.h"
#include "cjk_font.h"
// UEFI 无 int10h 且 0xB0000 (VGA/MMIO 窗口) 读回的字形不可靠, 与 vga.c/gfx.c 保持一致,
// ASCII 一律从内核内置字体 boot/uefi/font8x8.h 的 g_font8x8[96][8] 取 (按 ch-0x20 索引)。
#include "boot/uefi/font8x8.h"

#define FONT8_ADDR 0xB0000UL      // 8x8 ASCII 字体基址 (gfx/vga 共用约定; 仅 BIOS 路径有用)

// UTF-8 解码: 返回码点并推进指针; *p 到字符串尾返回 0
static uint32_t utf8_next(const char** p) {
    const uint8_t* s = (const uint8_t*)*p;
    uint8_t c = *s;
    if (c == 0) return 0;
    if (c < 0x80) { (*p)++; return c; }
    // Reject overlong encodings, UTF-16 surrogates and code points above U+10FFFF.
    if(c>=0xC2 && c<=0xDF && (s[1]&0xC0)==0x80) {
        *p+=2;return ((uint32_t)(c&0x1F)<<6)|(s[1]&0x3F);
    }
    if(c>=0xE0 && c<=0xEF && (s[1]&0xC0)==0x80 &&
       !(c==0xE0 && s[1]<0xA0) && !(c==0xED && s[1]>=0xA0) && (s[2]&0xC0)==0x80) {
        *p+=3;return ((uint32_t)(c&15)<<12)|((uint32_t)(s[1]&63)<<6)|(s[2]&63);
    }
    if(c>=0xF0 && c<=0xF4 && (s[1]&0xC0)==0x80 &&
       !(c==0xF0 && s[1]<0x90) && !(c==0xF4 && s[1]>0x8F) &&
       (s[2]&0xC0)==0x80 && (s[3]&0xC0)==0x80) {
        *p+=4;return ((uint32_t)(c&7)<<18)|((uint32_t)(s[1]&63)<<12)|((uint32_t)(s[2]&63)<<6)|(s[3]&63);
    }
    (*p)++;                    // 非法字节: 跳过, 视为 ASCII '?'
    return '?';
}

int cjk_is_cjk(uint32_t cp) {
    if(cp==0x25A1)return 1; // explicit missing-wide-glyph box
    // CJK 统一表意文字 + 扩展常用区 + 全角符号统一视为宽字符
    if (cp >= 0x2E80 && cp <= 0x9FFF) return 1;
    if (cp >= 0x3000 && cp <= 0x30FF) return 1;    // CJK 标点/片假名
    if (cp >= 0xFF00 && cp <= 0xFFEF) return 1;    // 全角 ASCII/符号
    return 0;
}

int cjk_text_w(const char* s) {
    int w = 0;
    if(!s)return 0;
    int aw = 8;
    while (*s) {
        uint32_t cp = utf8_next(&s);
        w += cjk_is_cjk(cp) ? CJK_CHAR_W : aw;
    }
    return w;
}

// ---- 字形位图缓存 (LRU): 每个字符只栅格化一次, 之后整块 gfx_blit_idx ----
// 修复前: 每次绘制逐像素调 gfx_pixel_idx (LFB 下每像素 idx_to_rgb + pack_rgb +
// put_px 三层调用), 终端满屏重绘一次即数十万次函数调用 —— 这是打字/滚动卡顿的主因。
#define GCACHE_MAX   128
// 上限 48: 用户 UI 缩放 2x 时 CJK 字号可达 48px (24*2)。
// 超出则 gcache_get 返回 0, 退化为逐像素慢路径 (打字/滚动卡顿)。
#define GCACHE_WMAX  48
#define GCACHE_HMAX  48
typedef struct {
    uint32_t cp;
    uint16_t w, h;
    uint8_t  fg, bg;
    uint32_t stamp;
    uint8_t  bits[GCACHE_WMAX * GCACHE_HMAX];
} gcache_ent_t;
static gcache_ent_t g_gcache[GCACHE_MAX];
static uint32_t     g_gcache_stamp = 1;

// 与 ui_glyph/draw_ascii/draw_cjk 的栅格化规则逐位一致 (含缺字方框/箭头映射)
static void glyph_raster(uint8_t* bits, int w, int h, uint32_t cp, uint8_t fg, uint8_t bg) {
    for (int i = 0; i < w * h; i++) bits[i] = bg;
    int wide = cjk_is_cjk(cp);
    if (cp == 0x00b7 || cp == 0x2022) {           // 居中 2x2 点
        bits[(h / 2) * w + w / 2 - 1] = fg;
        bits[(h / 2) * w + w / 2] = fg;
        bits[(h / 2 + 1) * w + w / 2 - 1] = fg;
        bits[(h / 2 + 1) * w + w / 2] = fg;
        return;
    }
    if (cp==0x2190)cp='<';else if(cp==0x2192||cp==0x203a)cp='>';else if(cp==0x2191)cp='^';else if(cp==0x2193)cp='v';
    const uint16_t* gl16 = wide ? cjk_lookup(cp) : 0;
    const uint32_t* gl24 = (wide && h >= 24) ? cjk_lookup24(cp) : 0;
    unsigned ch = (cp >= 32 && cp < 128) ? cp : '?';
    const uint8_t* ascii = (const uint8_t*)g_font8x8 + (ch - 32) * 8;
    int gh = wide ? h : (h == 24 ? 16 : 8), top = (h - gh) / 2;
    for (int dy = 0; dy < gh; dy++)
        for (int dx = 0; dx < w; dx++) {
            int on;
            if (!wide) on = (ascii[dx * 8 / w] >> (dy * 8 / gh)) & 1;
            else if (gl24) on = (gl24[dy] >> (23 - dx)) & 1;
            else if (gl16) on = (gl16[dy * 16 / h] >> (15 - dx * 16 / w)) & 1;
            else on = (dx == 0 || dy == 0 || dx == w - 1 || dy == gh - 1);
            if (on) bits[(top + dy) * w + dx] = fg;
        }
}

// 返回缓存项 (未命中则栅格化); 位图尺寸超限时返回 0, 调用方退回逐像素路径
static gcache_ent_t* gcache_get(uint32_t cp, int w, int h, uint8_t fg, uint8_t bg) {
    if (w <= 0 || h <= 0 || w > GCACHE_WMAX || h > GCACHE_HMAX) return 0;
    gcache_ent_t* best = 0;
    for (int i = 0; i < GCACHE_MAX; i++) {
        gcache_ent_t* e = &g_gcache[i];
        if (e->cp == cp && e->w == w && e->h == h && e->fg == fg && e->bg == bg) {
            e->stamp = ++g_gcache_stamp;
            return e;
        }
        if (!best || e->stamp < best->stamp) best = e;
    }
    gcache_ent_t* e = 0;
    for (int i = 0; i < GCACHE_MAX; i++)
        if (g_gcache[i].cp == 0) { e = &g_gcache[i]; break; }
    if (!e) e = best;
    glyph_raster(e->bits, w, h, cp, fg, bg);
    e->cp = cp; e->w = (uint16_t)w; e->h = (uint16_t)h;
    e->fg = fg; e->bg = bg; e->stamp = ++g_gcache_stamp;
    return e;
}

static void draw_ascii(int x, int y, unsigned char ch, uint8_t fg, uint8_t bg) {
    if (ch < 0x20) {           // 控制字符: 画空白格子 (保底间距)
        gfx_fill_idx(x, y, x + 7, y + 7, bg);
        return;
    }
    if (ch >= 128) ch = '?';   // 内置字体只覆盖可打印 ASCII (0x20..0x7F)
    gcache_ent_t* e = gcache_get(ch, 8, 8, fg, bg);
    if (e) { gfx_blit_idx(x, y, 8, 8, e->bits); return; }
    const uint8_t* gl = (const uint8_t*)g_font8x8 + (uint32_t)(ch - 0x20) * 8;
    int sc = 1; /* Fixed 8x16 text cells for code editors. */
    for (int col = 0; col < 8; col++) {
        uint8_t bits = gl[col];
        for (int row = 0; row < 8; row++) {
            uint8_t c = ((bits >> row) & 1) ? fg : bg;
            int px = x + col * sc, py = y + row * sc;
            for (int dy = 0; dy < sc; dy++)
                for (int dx = 0; dx < sc; dx++)
                    gfx_pixel_idx(px + dx, py + dy, c);
        }
    }
}

static void draw_cjk(int x, int y, uint32_t cp, uint8_t fg, uint8_t bg) {
    gcache_ent_t* e = gcache_get(cp, CJK_CHAR_W, CJK_CHAR_H, fg, bg);
    if (e) { gfx_blit_idx(x, y, CJK_CHAR_W, CJK_CHAR_H, e->bits); return; }
    const uint16_t* gl = cjk_lookup(cp);
    // 背景格先铺满 (中文高 16, 可能超出所在行)
    gfx_fill_idx(x, y, x + CJK_CHAR_W - 1, y + CJK_CHAR_H - 1, bg);
    if (!gl) {
        // 缺字占位符: 16×16 方框 (fg 描边 + bg 填充)
        gfx_rect_idx(x, y, x + CJK_CHAR_W - 1, y + CJK_CHAR_H - 1, fg);
        return;
    }
    for (int row = 0; row < CJK_CHAR_H; row++) {
        uint16_t bits = gl[row];
        for (int col = 0; col < CJK_CHAR_W; col++) {
            if ((bits >> (15 - col)) & 1) gfx_pixel_idx(x + col, y + row, fg);
        }
    }
}

/* UI measurement and rasterization share the same cell metrics. */
static void ui_glyph(int x,int y,uint32_t cp,uint8_t fg,uint8_t bg,int over) {
    int h=theme_get_font_h(FONT_TOKEN_BODY);
    int wide=cjk_is_cjk(cp), w=wide?h:theme_get_font_w(FONT_TOKEN_ASCII);
    if (!over) {   // 缓存命中: 位图已含背景, 整块 blit (主路径, 消除逐像素调用)
        gcache_ent_t* e = gcache_get(cp, w, h, fg, bg);
        if (e) { gfx_blit_idx(x, y, e->w, e->h, e->bits); return; }
    }
    if (!over) gfx_fill_idx(x,y,x+w-1,y+h-1,bg);   // 兜底/over 模式: 原逐像素路径
    if(cp==0x00b7||cp==0x2022){gfx_fill_idx(x+w/2-1,y+h/2-1,x+w/2,y+h/2,fg);return;}
    if(cp==0x2190)cp='<';else if(cp==0x2192||cp==0x203a)cp='>';else if(cp==0x2191)cp='^';else if(cp==0x2193)cp='v';
    const uint16_t* gl16=wide?cjk_lookup(cp):0;
    const uint32_t* gl24=(wide&&h==24)?cjk_lookup24(cp):0;
    unsigned ch=(cp>=32&&cp<128)?cp:'?';
    const uint8_t* ascii=(const uint8_t*)g_font8x8+(ch-32)*8;
    int gh=wide?h:(h==24?16:8), top=(h-gh)/2;
    for(int dy=0;dy<gh;dy++) for(int dx=0;dx<w;dx++) {
        int on;
        if (!wide) on=(ascii[dx*8/w]>>(dy*8/gh))&1;
        else if(gl24) on=(gl24[dy]>>(23-dx))&1;
        else if(gl16) on=(gl16[dy*16/h]>>(15-dx*16/w))&1;
        else on=(dx==0||dy==0||dx==w-1||dy==gh-1);
        if(on) gfx_pixel_idx(x+dx,y+top+dy,fg);
    }
}
int cjk_ui_text_w(const char* s) {
    int w=0; if(!s)return 0;
    while(*s) { uint32_t cp=utf8_next(&s);
        w+=cjk_is_cjk(cp)?theme_get_font_h(FONT_TOKEN_BODY):theme_get_font_w(FONT_TOKEN_ASCII); }
    return w;
}
static void ui_text(int x,int y,const char* s,uint8_t fg,uint8_t bg,int over) {
    if(!s)return;
    while(*s) { uint32_t cp=utf8_next(&s);ui_glyph(x,y,cp,fg,bg,over);
        x+=cjk_is_cjk(cp)?theme_get_font_h(FONT_TOKEN_BODY):theme_get_font_w(FONT_TOKEN_ASCII); }
}
void cjk_ui_text(int x,int y,const char* s,uint8_t fg,uint8_t bg){ui_text(x,y,s,fg,bg,0);}
void cjk_ui_text_over(int x,int y,const char* s,uint8_t fg){ui_text(x,y,s,fg,0,1);}
static int ui_ellipsis(int x,int y,const char* s,int max_w,uint8_t fg,uint8_t bg,int over) {
    if(!s||max_w<=0)return 0;
    int aw=theme_get_font_w(FONT_TOKEN_ASCII), cw=theme_get_font_h(FONT_TOKEN_BODY);
    int cut=cjk_ui_text_w(s)>max_w, reserve=cut?2*aw:0, w=0;
    if(reserve>max_w) return 0;
    while(*s) { const char* next=s;uint32_t cp=utf8_next(&next);int cell=cjk_is_cjk(cp)?cw:aw;
        if(w+cell+reserve>max_w)break;
        ui_glyph(x+w,y,cp,fg,bg,over);w+=cell;s=next;
    }
    if(cut){ui_text(x+w,y,"..",fg,bg,over);w+=reserve;}
    return w;
}
int cjk_ui_text_ellipsis(int x,int y,const char* s,int max_w,uint8_t fg,uint8_t bg){return ui_ellipsis(x,y,s,max_w,fg,bg,0);}
int cjk_ui_text_ellipsis_over(int x,int y,const char* s,int max_w,uint8_t fg){return ui_ellipsis(x,y,s,max_w,fg,0,1);}

void cjk_text(int x, int y, const char* s, uint8_t fg, uint8_t bg) {
    if(!s)return;
    int aw = 8;
    int ah = 8;
    int off = (CJK_CHAR_H - ah) / 2;
    if (off < 0) off = 0;
    while (*s) {
        uint32_t cp = utf8_next(&s);
        if (!cjk_is_cjk(cp)) {
            draw_ascii(x, y + off, cp<128?(unsigned char)cp:'?', fg, bg);
            x += aw;
        } else {
            draw_cjk(x, y, cp, fg, bg);
            x += CJK_CHAR_W;
        }
    }
}

int cjk_text_ellipsis(int x, int y, const char* s, int max_w,
                      uint8_t fg, uint8_t bg) {
    if(!s||max_w<=0)return 0;
    int aw=8, reserve=2*aw, w=0;
    if(cjk_text_w(s)<=max_w){cjk_text(x,y,s,fg,bg);return cjk_text_w(s);}
    if(reserve>max_w)return 0;
    while(*s){const char* next=s;uint32_t cp=utf8_next(&next);int cell=cjk_is_cjk(cp)?16:aw;
        if(w+cell+reserve>max_w)break;
        char glyph[5];int n=(int)(next-s);for(int i=0;i<n;i++)glyph[i]=s[i];glyph[n]=0;
        cjk_text(x+w,y,glyph,fg,bg);w+=cell;s=next;
    }
    cjk_text(x+w,y,"..",fg,bg);return w+reserve;
}

int cjk_has_glyph(uint32_t cp) {
    if(cp>=32 && cp<128)return 1;
    if(cp==0x00B7 || cp==0x2022 || (cp>=0x2190 && cp<=0x2193) || cp==0x203A || cp==0x25A1)return 1;
    return cjk_is_cjk(cp) && cjk_lookup(cp)!=0;
}
