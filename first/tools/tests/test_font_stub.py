"""chrome_browser_complete T2.6: font_stub 字体占位单元测试."""
import shutil
import unittest

from test_gui_framework import run_c


STUB = r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "font_stub.h"
#include "font_stub.c"
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestFontStub(unittest.TestCase):

    def test_list_returns_faces(self):
        run_c(STUB + r'''
int main(void){
    font_stub_reset();
    char names[FONT_STUB_MAX_FACES][64];
    int n = font_stub_list(names, FONT_STUB_MAX_FACES);
    assert(n > 0);
    assert(names[0][0] != 0);
    assert(strcmp(names[0], "fixed") == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_list_respects_max_cap(self):
        run_c(STUB + r'''
int main(void){
    char names[FONT_STUB_MAX_FACES][64];
    int n = font_stub_list(names, 3);
    assert(n == 3);
    return 0;
}
''', [], stub_gfx=True)

    def test_metrics_ascent_positive(self):
        run_c(STUB + r'''
int main(void){
    int asc = 0, desc = 0, adv = 0;
    int rc = font_stub_metrics("fixed", &asc, &desc, &adv);
    assert(rc == 0);
    assert(asc > 0);
    assert(desc >= 0);
    assert(adv > 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_glyph_missing_returns_placeholder(self):
        run_c(STUB + r'''
int main(void){
    uint8_t bmp[8 * 8];
    memset(bmp, 0, sizeof(bmp));
    // 缺失字形 (非常用码点) 返回占位方块而非失败
    int rc = font_stub_glyph("fixed", 0x10FFFF, bmp, 8, 8);
    assert(rc == 0);
    // 边框非零 (占位方块)
    assert(bmp[0] != 0);
    assert(bmp[7] != 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_glyph_null_bitmap_rejected(self):
        run_c(STUB + r'''
int main(void){
    assert(font_stub_glyph("fixed", 0x41, 0, 8, 8) < 0);
    uint8_t bmp[16];
    assert(font_stub_glyph("fixed", 0x41, bmp, 0, 8) < 0);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()