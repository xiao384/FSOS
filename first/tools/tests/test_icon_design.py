"""Render the real application icons through a bounded framebuffer adapter."""
import shutil
import unittest

from test_gui_framework import run_c


FRAMEBUFFER = r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "icon.h"
#include "theme_api.h"

#define CAP 80
static uint32_t pixels[CAP][CAP], saved[CAP][CAP];
static uint32_t ui_palette[GFX_COLORS_EXT];
static int lfb = 1, origin_x, origin_y, extent, writes;
static int clipped, clip_left, clip_top, clip_right, clip_bottom;

int gfx_is_lfb(void) { return lfb; }
int gfx_height(void) { return 600; }
int gfx_width(void) { return 800; }
int gfx_font_scale(void) { return 2; }
int gfx_scale(void) { return 1; }
int gfx_clip_active(void) { return clipped; }
int gfx_clip_intersects(int x0, int y0, int x1, int y1) {
    return !clipped || (x1 >= clip_left && x0 <= clip_right &&
                        y1 >= clip_top && y0 <= clip_bottom);
}
void gfx_set_ui_palette(const uint32_t* colors, int count) {
    assert(count <= GFX_COLORS_EXT);
    memcpy(ui_palette, colors, (size_t)count * sizeof(*colors));
}
void gfx_idx_rgb(uint8_t idx, uint8_t* r, uint8_t* g, uint8_t* b) {
    /* UI indices follow the real theme; legacy colors remain stable. */
    uint32_t rgb = idx >= 160 && idx < 160 + GFX_COLORS_EXT
        ? ui_palette[idx - 160]
        : ((uint32_t)idx * 0x070503u) & 0xffffffu;
    *r = (uint8_t)(rgb >> 16); *g = (uint8_t)(rgb >> 8); *b = (uint8_t)rgb;
}
static void put(int x, int y, uint32_t color) {
    /* Check arguments before clipping, including for tiny and negative origins. */
    assert(extent > 0 && x >= origin_x && y >= origin_y);
    assert(x < origin_x + extent && y < origin_y + extent);
    if (clipped && (x < clip_left || x > clip_right ||
                    y < clip_top || y > clip_bottom)) return;
    pixels[y - origin_y][x - origin_x] = color;
    writes++;
}
void gfx_alpha_over_rgb(int x, int y, uint8_t r, uint8_t g, uint8_t b, int cov) {
    assert(cov >= 0 && cov <= 256);
    if (cov) put(x, y, 0x80000000u | ((uint32_t)r << 16) |
                ((uint32_t)g << 8) | b);
}
void gfx_pixel_idx(int x, int y, uint8_t idx) {
    uint8_t r, g, b;
    gfx_idx_rgb(idx, &r, &g, &b);
    put(x, y, 0x80000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b);
}
int fs_read(const char* name, char* buffer, int capacity) {
    (void)name; (void)buffer; (void)capacity; return -1;
}
void vga_pixel(int x, int y, uint8_t idx) { gfx_pixel_idx(x, y, idx); }
static void reset(int x, int y, int size) {
    assert(size <= CAP);
    origin_x = x; origin_y = y; extent = size; writes = 0;
    memset(pixels, 0, sizeof(pixels));
}
static void save(void) { memcpy(saved, pixels, sizeof(pixels)); }
static void equal_saved(void) { assert(!memcmp(saved, pixels, sizeof(pixels))); }
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class IconDesignTests(unittest.TestCase):
    def test_requested_size_is_respected_in_both_graphics_modes(self):
        run_c(FRAMEBUFFER + r'''
int main(void) {
    const int sizes[] = {-3, 0, 1, 8, 16, 20, 24, 32, 40, 48, 64, 72};
    const int origins[][2] = {{0, 0}, {11, 13}, {-5, -7}};
    for (lfb = 0; lfb <= 1; lfb++) {
        theme_init(lfb, 2);
        for (int kind = -1; kind <= ICON_KIND_MAX + 1; kind++)
            for (unsigned n = 0; n < sizeof(sizes)/sizeof(sizes[0]); n++)
                for (unsigned p = 0; p < sizeof(origins)/sizeof(origins[0]); p++) {
                    int size = sizes[n];
                    reset(origins[p][0], origins[p][1], size);
                    icon_render_big(kind, origin_x, origin_y, size);
                    if (size > 0) assert(writes > 0);
                    else assert(writes == 0);
                    if (size >= 16) {
                        uint32_t first = 0; int varied = 0;
                        for (int y = 0; y < size; y++) for (int x = 0; x < size; x++)
                            if (pixels[y][x]) {
                                if (!first) first = pixels[y][x];
                                else if (pixels[y][x] != first) varied = 1;
                            }
                        assert(varied); /* A real mark, not only an empty tile. */
                    }
                }
    }
    return 0;
}
''', ["user/icon.c", "user/theme.c"])

    def test_application_identity_colors_survive_theme_and_accent_changes(self):
        run_c(FRAMEBUFFER + r'''
int main(void) {
    for (lfb = 0; lfb <= 1; lfb++) {
        theme_init(lfb, 2);
        for (int kind = 0; kind < ICON_KIND_MAX; kind++) {
            theme_set_mode(THEME_MODE_DARK); theme_set_accent_choice(0);
            reset(7, 9, 48); icon_render_big(kind, 7, 9, 48);
            assert(writes > 0); save();
            for (int mode = 0; mode < 2; mode++)
                for (int accent = 0; accent < 4; accent++) {
                    theme_set_mode(mode); theme_set_accent_choice(accent);
                    reset(7, 9, 48); icon_render_big(kind, 7, 9, 48);
                    equal_saved();
                }
        }
        /* The four most common applications must remain distinguishable. */
        const int common[] = {4, 10, 14, 19};
        for (int i = 0; i < 4; i++) for (int j = i + 1; j < 4; j++) {
            reset(7, 9, 32); icon_render_big(common[i], 7, 9, 32); save();
            reset(7, 9, 32); icon_render_big(common[j], 7, 9, 32);
            assert(memcmp(saved, pixels, sizeof(pixels)));
        }
    }
    return 0;
}
''', ["user/icon.c", "user/theme.c"])

    def test_legacy_entry_points_and_partial_repaints_use_same_design(self):
        run_c(FRAMEBUFFER + r'''
int main(void) {
    const int mapping[ICON_COUNT] = {4, 1, 2, 3, 21, 5};
    for (lfb = 0; lfb <= 1; lfb++) {
        theme_init(lfb, 2);
        for (int id = 0; id < ICON_COUNT; id++) {
            reset(5, 6, ICON_SIZE); icon_render_big(mapping[id], 5, 6, ICON_SIZE); save();
            reset(5, 6, ICON_SIZE); icon_draw_builtin(id, 5, 6); equal_saved();
            reset(5, 6, ICON_SIZE); icon_render(mapping[id], 5, 6); equal_saved();
        }
        for (int kind = 0; kind < ICON_KIND_MAX; kind++) {
            clipped = 0;
            reset(5, 6, 48); icon_render_big(kind, 5, 6, 48); save();
            clipped = 1; clip_left = 15; clip_right = 33; clip_top = 18; clip_bottom = 35;
            reset(5, 6, 48); icon_render_big(kind, 5, 6, 48); assert(writes > 0);
            for (int y = 0; y < 48; y++) for (int x = 0; x < 48; x++) {
                if (x + 5 >= clip_left && x + 5 <= clip_right &&
                    y + 6 >= clip_top && y + 6 <= clip_bottom)
                    assert(pixels[y][x] == saved[y][x]);
                else assert(pixels[y][x] == 0);
            }
            clip_left = clip_top = 100; clip_right = clip_bottom = 120;
            reset(5, 6, 48); icon_render_big(kind, 5, 6, 48); assert(writes == 0);
        }
        clipped = 0;
    }
    return 0;
}
''', ["user/icon.c", "user/theme.c"])


if __name__ == "__main__":
    unittest.main()
