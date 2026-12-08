// gfx.h - 统一图形核心 (8bpp mode13h 或 VBE 32bpp 线性帧缓冲, 双缓冲)
//
// 所有绘制写入后台缓冲, gfx_flip() 整屏翻到前台, 消除闪烁并提速。
// 8bpp 路径用调色板索引 (vga.c 兼容); LFB 路径用 0xRRGGBB 真彩 (C++ 桌面用)。
#ifndef GFX_H
#define GFX_H

#include <stdint.h>

// COL_* 索引对应的真彩色 (0xRRGGBB), 与 mode13h DAC 调色板一致
#define GFX_COLORS 32
extern const uint32_t gfx_palette[GFX_COLORS];
// 现代 UI 柔和扩展色 (COL_UI_* 160..165, 6-bit DAC 格式, 与 gfx_palette 一致)
#define GFX_COLORS_EXT 25
extern const uint32_t gfx_palette_ext[GFX_COLORS_EXT];
// Replace UI token colors only; legacy VGA and bitmap palettes remain intact.
void gfx_set_ui_palette(const uint32_t* colors, int count);

void  gfx_init(void);
// 强制使用 8bpp mode13h 路径 (即便 boot.asm 探测到 VBE 也忽略).
// 用途: WM 等子系统需要"与 vga.c 前端缓冲 (0xA0000) 一致"的兼容模式,
//       以便退出 WM 后 vga 系界面 (菜单/终端) 仍能正常显示.
void  gfx_init_mode13(void);
int   gfx_width(void);
int   gfx_height(void);
int   gfx_is_lfb(void);          // 1 = VBE 线性帧缓冲, 0 = mode13h 8bpp
int   gfx_font_scale(void);      // 字体缩放因子 (VBE LFB: 按屏高 2/3/4; mode13h 与 UEFI GOP 原生路径: 1)
// 逻辑->原生像素缩放: 当前所有路径恒为 1 —— GOP 帧缓冲按【原生分辨率】使用, 逻辑
// 坐标就等于物理坐标; 文本放大由 theme/CJK 层自己做最近邻块拷贝。g_scale>1 的
// 抗锯齿放大路径 (gfx_glyph_aa 等) 目前未启用, 详见 gfx.c 中该族的注释。
int   gfx_scale(void);

// 真彩接口 (LFB / 桌面)
void gfx_clear_rgb(uint8_t r, uint8_t g, uint8_t b);
void gfx_pixel_rgb(int x, int y, uint8_t r, uint8_t g, uint8_t b);
void gfx_fill_rgb(int x0, int y0, int x1, int y1, uint8_t r, uint8_t g, uint8_t b);
void gfx_rect_rgb(int x0, int y0, int x1, int y1, uint8_t r, uint8_t g, uint8_t b);
void gfx_text_rgb(int x, int y, const char* s,
                  uint8_t fr, uint8_t fg, uint8_t fb,
                  uint8_t br, uint8_t bg, uint8_t bb);
int  gfx_text_w(const char* s);

// UEFI 原生路径下 vga.c 文本的抗锯齿字形接口
void gfx_draw_char_aa(int x, int y, char ch,
                      uint8_t fr, uint8_t fg, uint8_t fb,
                      uint8_t br, uint8_t bg, uint8_t bb);
void gfx_idx_rgb(uint8_t idx, uint8_t* r, uint8_t* g, uint8_t* b);
void gfx_draw_cjk_aa(int x, int y, const uint16_t* rows,
                     uint8_t fr, uint8_t fg, uint8_t fb,
                     uint8_t br, uint8_t bg, uint8_t bb);
void gfx_draw_cjk24_aa(int x, int y, const uint32_t* rows,
                       uint8_t fr, uint8_t fg, uint8_t fb,
                       uint8_t br, uint8_t bg, uint8_t bb);

// 8bpp 索引接口 (vga.c 兼容, COL_* 索引)
void gfx_clear_idx(uint8_t idx);
void gfx_pixel_idx(int x, int y, uint8_t idx);
void gfx_fill_idx(int x0, int y0, int x1, int y1, uint8_t idx);
void gfx_rect_idx(int x0, int y0, int x1, int y1, uint8_t idx);
void gfx_text_idx(int x, int y, const char* s, uint8_t fg, uint8_t bg);
// 行主序 (w*h 个) 调色板索引位图整块写入后台缓冲 (遵守裁剪框/屏幕边界)。
// 供字形缓存使用: 每字符一次调用替代逐像素 put_px, 消除文本渲染的主要开销。
void gfx_blit_idx(int x, int y, int w, int h, const uint8_t* idx);

// desktop_perf_fix T4: 后台缓冲原地行平移 (供终端滚动"整块平移 + 补绘新行")。
// dy>0 内容下移 dy 行, dy<0 内容上移 |dy| 行; 空出的 |dy| 行以 bg/(r,g,b) 填充。
// 不受绘制裁剪框限制, 直接改写后台缓冲; 参数非法 (w<=0/h<=0/dy==0/|dy|>=h) 为空操作;
// 不触发 gfx_flip。g_scale!=1 路径退化为空操作 (当前所有显示路径 g_scale==1)。
void gfx_scroll_idx(int x, int y, int w, int h, int dy, uint8_t bg);
void gfx_scroll_rgb(int x, int y, int w, int h, int dy, uint8_t r, uint8_t g, uint8_t b);

// 为 mode13h 的附加位图资源设置 DAC 调色板项。LFB 路径无需硬件调色板，调用无副作用。
void gfx_set_palette_rgb(uint8_t index, uint8_t r, uint8_t g, uint8_t b);

// 圆角矩形原语 (ui_polish): r 内部钳制为 min(r, min(w,h)/4), r=0 退化为直角.
// 逐像素经 gfx_pixel_idx 裁剪越界, 不触发 gfx_flip.
void gfx_fill_round_idx(int x0, int y0, int x1, int y1, int r, uint8_t idx);
void gfx_round_rect_idx(int x0, int y0, int x1, int y1, int r, uint8_t idx);

// 现代 UI 抗锯齿与渐变原语 (modern_ui): AA 锁定边缘 1px, 8bpp 退化为索引原语.
void gfx_line_aa(int x0, int y0, int x1, int y1, uint8_t r, uint8_t g, uint8_t b);
void gfx_disc_aa(int cx, int cy, int rr, uint8_t r, uint8_t g, uint8_t b);
void gfx_fill_round_rgb_aa(int x0, int y0, int x1, int y1, int rad, uint8_t r, uint8_t g, uint8_t b);
void gfx_round_rect_rgb_aa(int x0, int y0, int x1, int y1, int rad, uint8_t r, uint8_t g, uint8_t b);
void gfx_gradient_v_rgb(int x0, int y0, int x1, int y1,
                        uint8_t r1, uint8_t g1, uint8_t b1,
                        uint8_t r2, uint8_t g2, uint8_t b2);
void gfx_gradient_v_idx(int x0, int y0, int x1, int y1, uint8_t s, uint8_t e);
uint8_t gfx_trans_idx(uint8_t fg, uint8_t bg);
void gfx_alpha_over_rgb(int x, int y, uint8_t r, uint8_t g, uint8_t b, int cov);

// 导出: 透明背景字形 (字形覆盖度直接混合到现有帧, 供玻璃/壁纸表面绘制文字)
void gfx_draw_char_over(int x, int y, char ch, uint8_t fr, uint8_t fg, uint8_t fb);
void gfx_draw_cjk_aa_over(int x, int y, const uint16_t* rows, uint8_t fr, uint8_t fg, uint8_t fb);
void gfx_draw_cjk24_aa_over(int x, int y, const uint32_t* rows, uint8_t fr, uint8_t fg, uint8_t fb);

// 半透明填充 (a=0..256): macOS 玻璃质感顶栏/悬浮面板
void gfx_fill_rgb_alpha(int x0, int y0, int x1, int y1, uint8_t r, uint8_t g, uint8_t b, int a);
void gfx_fill_round_rgb_alpha(int x0, int y0, int x1, int y1, int rad, uint8_t r, uint8_t g, uint8_t b, int a);

// 毛玻璃模糊 (盒式模糊, LFB 32bpp 路径): 对后台缓冲指定区域做 radius 窗口均值模糊。
// 8bpp 路径下为空实现 (调用方走降级分支)。radius 钳制至 0..8。
void gfx_blur_rgb(int x0, int y0, int x1, int y1, int radius);

// Fast native-GOP wallpaper blit: RGB565 source, cover/crop to destination.
void gfx_blit_rgb565_cover(const uint16_t* src, int sw, int sh, int dw, int dh);

// 桌面壁纸呈现 (LFB 32bpp): 缩放(cover)+上下遮罩烘焙进缓存, 之后每帧仅内存拷贝。
// 相比每帧重跑 30 万像素的 64 位除法缩放, 大幅提升帧率。
// 返回 1 = 已处理; 0 = 非 32bpp LFB 路径 (调用方走 8bpp 程序化回退)。
int  gfx_desktop_wallpaper_present(const uint16_t* src, int sw, int sh,
                                   int top_h, int bot_h, int top_a, int bot_a,
                                   uint8_t mr, uint8_t mg, uint8_t mb);

// 脏区局部重绘: 设置/清除绘制裁剪框 (逻辑坐标, 闭区间; 越界自动钳制到屏幕)。
// wm.c 的合成器在重绘每个脏区域前调用 set_clip, 绘制后 reset_clip。
// 所有像素级原语 (put_px / put_px_real / alpha_blend_native / 矩形填充) 均会遵守,
// 使"仅重绘变化区域"成为可能, 大幅降低整屏合成开销。
void gfx_set_clip(int x0, int y0, int x1, int y1);
void gfx_reset_clip(void);
void gfx_get_clip(int* active,int* x0,int* y0,int* x1,int* y1);
// 当前是否处于裁剪状态 / 是否与逻辑矩形相交 (供上层跳过无关绘制)
int  gfx_clip_active(void);
int  gfx_clip_intersects(int x0, int y0, int x1, int y1);

void gfx_flip(void);             // 后台缓冲 -> 前台 (翻页)
void gfx_flip_rect(int x, int y, int w, int h); // Present only completed damage; never read MMIO.
void gfx_flip_rows(int y0, int y1); // 只翻转行区间 [y0,y1] (脏区优化)

void gfx_ser_putc(char c);
void gfx_ser_str(const char* s);

#define GFX_MODE_TABLE_ADDR 0x6500UL
#define GFX_MODE_COUNT_ADDR 0x6600UL
#define GFX_MODE_MAX        32

typedef struct {
    uint16_t mode_id;
    uint16_t width;
    uint16_t height;
    uint8_t  bpp;
    uint8_t  reserved;
} gfx_mode_t;

int gfx_mode_count(void);
int gfx_mode_get(int idx, gfx_mode_t* out);
int gfx_mode_current(void);
int gfx_mode_find(uint16_t w, uint16_t h);
int gfx_mode_add_current(void);
// 推荐规则单一来源 (Q9): 目标 1920x1080, 不推荐超过目标的模式。
#define GFX_TARGET_W 1920
#define GFX_TARGET_H 1080
int gfx_mode_recommend(void);
int gfx_mode_pick_smallest(void);
// 目标 1920x1080 是否缺失: 返回 1 并填充描述, 已存在返回 0 (单一来源, 供设置页三态使用)。
int gfx_mode_target_missing(gfx_mode_t* out);
int gfx_mode_runtime_switchable(void);
// 运行时切换分辨率 (Bochs VBE 端口, QEMU std VGA); 成功 0, 失败 -1 保持原模式。
int gfx_set_mode_runtime(uint16_t w, uint16_t h);

// ---- 引导显示状态块 (disp_boot_t, display_ux_overhaul P0.5) ----
// 引导器 (BIOS loader.asm / UEFI main.c) 在低内存 0x66C0 写入 16 字节,
// 内核只读; 0x66C0..0x66CF 位于 VBE 模式表 (0x6500..0x6601) 之后、
// ACPI RSDP 副本 (0x6800) 之前, 三者互不重叠。
#define DISP_BOOT_ADDR   0x66C0UL
#define DISP_BOOT_MAGIC  0x42505344UL   // 'DSPB' (小端)

typedef enum { GFX_PATH_MODE13H = 0, GFX_PATH_VBE = 1, GFX_PATH_GOP = 2 } gfx_path_t;
typedef enum { GFX_SRC_DEFAULT = 0, GFX_SRC_SAVED = 1, GFX_SRC_SHIFT = 2 } gfx_src_t;
typedef enum {
    GFX_REASON_OK = 0,
    GFX_REASON_NOT_PROVIDED = 1,        // UEFI 枚举里没有目标分辨率
    GFX_REASON_NO_CANDIDATES = 2,       // UEFI: 枚举结果为空
    GFX_REASON_NO_CANDIDATES_BIOS = 3,  // BIOS: VBE 候选计数为 0
    GFX_REASON_SAVED_INVALID = 4,       // 已保存值在当前固件不可用
    GFX_REASON_SAFE = 5,                // 安全模式 (已忽略保存偏好)
} gfx_reason_t;

typedef struct {
    uint32_t magic;
    uint16_t req_w;
    uint16_t req_h;
    uint8_t  src;
    uint8_t  reason;
    uint8_t  reserved[6];
} disp_boot_t;

typedef struct {
    uint8_t  path;          // gfx_path_t
    uint8_t  src;           // gfx_src_t
    uint8_t  reason;        // gfx_reason_t
    uint8_t  safe_mode;     // 1 = 当前处于最小安全分辨率
    uint16_t req_w, req_h;
    uint16_t act_w, act_h;
    uint16_t cand_count;
    uint16_t reserved;
} gfx_display_status_t;

_Static_assert(sizeof(disp_boot_t) == 16, "disp_boot_t must stay 16 bytes");
_Static_assert(__builtin_offsetof(disp_boot_t, req_w) == 4, "disp_boot_t.req_w offset");
_Static_assert(__builtin_offsetof(disp_boot_t, src) == 8, "disp_boot_t.src offset");
_Static_assert(__builtin_offsetof(disp_boot_t, reason) == 9, "disp_boot_t.reason offset");

// 组装当前显示状态 (路径/请求/实际/来源/原因/候选数)。
void gfx_display_status(gfx_display_status_t* out);
// 输出固定单行: [disp] path=GOP req=1920x1080 act=1920x1080 src=default reason=ok cand=12 safe=0
void gfx_display_report(void);

// UEFI (GOP) 旧兼容呈现入口: 保留用于 BIOS/旧路径诊断.
// 由 PIT 中断周期调用 (内部节流); BIOS 路径无 GOP 信息, 自动失效.
void gfx_gop_present(void);

#endif // GFX_H
