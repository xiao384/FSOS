import unittest
from test_gui_framework import run_c


SYSLOG_STUB = r'''
#include <stdarg.h>
void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }
void syslog_init(void) {}
int  syslog_count(void) { return 0; }
int  syslog_read(int idx, int* lv, char* buf, int n) { (void)idx;(void)lv;(void)buf;(void)n; return 0; }
void syslog_flush(void) {}
void kpanic(const char* msg) { (void)msg; }
'''


class TestX11Resource(unittest.TestCase):
    def test_alloc_free_reuse_no_leak(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
''' + SYSLOG_STUB + r'''
#include "x11_resource.c"
int main(void){
    x11_resource_reset();
    uint32_t ids[1000];
    for (int i = 0; i < 1000; i++) {
        ids[i] = x11_resource_alloc(X11_RES_WINDOW);
        assert(ids[i] != 0);
        assert(x11_resource_valid(ids[i]));
        assert(x11_resource_type(ids[i]) == X11_RES_WINDOW);
    }
    for (int i = 0; i < 1000; i++) {
        x11_resource_free(ids[i]);
        assert(!x11_resource_valid(ids[i]));
    }
    for (int i = 0; i < 1000; i++) {
        uint32_t id = x11_resource_alloc(X11_RES_GC);
        assert(id != 0);
        assert(x11_resource_valid(id));
        x11_resource_free(id);
    }
    fprintf(stderr, "x11_resource: 1000 alloc/free/reuse OK\n");
    return 0;
}
''', [], stub_gfx=True)

    def test_id_uniqueness(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
''' + SYSLOG_STUB + r'''
#include "x11_resource.c"
int main(void){
    x11_resource_reset();
    uint32_t ids[100];
    for (int i = 0; i < 100; i++) {
        ids[i] = x11_resource_alloc(X11_RES_PIXMAP);
        assert(ids[i] != 0);
        for (int j = 0; j < i; j++)
            assert(ids[i] != ids[j]);
    }
    fprintf(stderr, "x11_resource: 100 unique IDs OK\n");
    return 0;
}
''', [], stub_gfx=True)

    def test_bind_get(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
''' + SYSLOG_STUB + r'''
#include "x11_resource.c"
int main(void){
    x11_resource_reset();
    uint32_t id = x11_resource_alloc(X11_RES_WINDOW);
    assert(id != 0);
    assert(x11_resource_get(id) == 0);
    int marker = 42;
    x11_resource_bind(id, &marker);
    assert(x11_resource_get(id) == &marker);
    assert(*(int*)x11_resource_get(id) == 42);
    x11_resource_free(id);
    assert(x11_resource_get(id) == 0);
    fprintf(stderr, "x11_resource: bind/get OK\n");
    return 0;
}
''', [], stub_gfx=True)

    def test_invalid_id_silent(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
''' + SYSLOG_STUB + r'''
#include "x11_resource.c"
int main(void){
    x11_resource_reset();
    x11_resource_free(0);
    x11_resource_free(1);
    x11_resource_free(0x12345678);
    x11_resource_free(0xFFFFFFFF);
    assert(!x11_resource_valid(0));
    assert(!x11_resource_valid(1));
    assert(!x11_resource_valid(0x12345678));
    assert(x11_resource_get(0) == 0);
    x11_resource_bind(0, (void*)1);
    assert(x11_resource_type(0) == 0);
    fprintf(stderr, "x11_resource: invalid ID silent OK\n");
    return 0;
}
''', [], stub_gfx=True)

    def test_mixed_types(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
''' + SYSLOG_STUB + r'''
#include "x11_resource.c"
int main(void){
    x11_resource_reset();
    uint32_t win = x11_resource_alloc(X11_RES_WINDOW);
    uint32_t gc  = x11_resource_alloc(X11_RES_GC);
    uint32_t px  = x11_resource_alloc(X11_RES_PIXMAP);
    uint32_t at  = x11_resource_alloc(X11_RES_ATOM);
    uint32_t ft  = x11_resource_alloc(X11_RES_FONT);
    assert(x11_resource_type(win) == X11_RES_WINDOW);
    assert(x11_resource_type(gc)  == X11_RES_GC);
    assert(x11_resource_type(px)  == X11_RES_PIXMAP);
    assert(x11_resource_type(at)  == X11_RES_ATOM);
    assert(x11_resource_type(ft)  == X11_RES_FONT);
    fprintf(stderr, "x11_resource: mixed types OK\n");
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()