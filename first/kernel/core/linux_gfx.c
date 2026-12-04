// linux_gfx.c - 图形输出 shim 实现 (P4)
//
// 将 Chrome 表面 (RGBA 像素缓冲) 呈现到 FSOS gfx 帧缓冲。
// 表面在屏幕上居中放置; 呈现时逐像素绘制 (shim 层, 性能非最优)。
// 内存预算: 表面像素缓冲由调用方管理, 本模块仅记录尺寸/位置元数据。
#include "linux_gfx.h"
#include "gfx.h"
#include "kheap.h"
#include <stdint.h>
#include <stddef.h>

// 表面元数据内存上限 (元数据本身很小, 这里限制的是 width*height 的上界)
#define LINUX_GFX_MAX_PIXELS  (1024 * 1024)   // 1M 像素上限 (~4MB RGBA)

typedef struct {
    int width;
    int height;
    int win_x;    // 屏幕偏移 x (居中)
    int win_y;    // 屏幕偏移 y (居中)
} linux_gfx_surface_t;

int linux_gfx_available(void) {
    return 1;
}

int linux_gfx_create_surface(int width, int height, void** out) {
    if (!out) return -22;                                   // -EINVAL
    if (width <= 0 || height <= 0) return -22;             // -EINVAL
    if ((uint64_t)width * (uint64_t)height > LINUX_GFX_MAX_PIXELS) return -22;
    int sw = gfx_width();
    int sh = gfx_height();
    if (sw <= 0 || sh <= 0) return -19;                    // -ENODEV
    if (width > sw || height > sh) return -22;             // -EINVAL
    linux_gfx_surface_t* s = (linux_gfx_surface_t*)kmalloc(sizeof(linux_gfx_surface_t));
    if (!s) return -12;                                    // -ENOMEM
    s->width = width;
    s->height = height;
    s->win_x = (sw - width) / 2;
    s->win_y = (sh - height) / 2;
    if (s->win_x < 0) s->win_x = 0;
    if (s->win_y < 0) s->win_y = 0;
    *out = s;
    return 0;
}

void linux_gfx_present(void* surface, const void* pixels, int width, int height) {
    linux_gfx_surface_t* s = (linux_gfx_surface_t*)surface;
    if (!s || !pixels) return;
    const uint8_t* px = (const uint8_t*)pixels;
    int sw = gfx_width();
    int sh = gfx_height();
    int eh = height < s->height ? height : s->height;
    int ew = width < s->width ? width : s->width;
    for (int y = 0; y < eh; y++) {
        for (int x = 0; x < ew; x++) {
            int sx = s->win_x + x;
            int sy = s->win_y + y;
            if (sx < 0 || sx >= sw || sy < 0 || sy >= sh) continue;
            uint8_t r = px[(y * width + x) * 4];
            uint8_t g = px[(y * width + x) * 4 + 1];
            uint8_t b = px[(y * width + x) * 4 + 2];
            gfx_pixel_rgb(sx, sy, r, g, b);
        }
    }
}

void linux_gfx_destroy(void* surface) {
    if (!surface) return;
    kfree(surface);
}