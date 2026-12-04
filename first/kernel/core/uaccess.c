// uaccess.c - 用户态指针校验 / 安全拷贝 (实现, 见 uaccess.h)
#include "uaccess.h"
#include "paging.h"    // paging_query / USER_SPACE_* / PG_*
#include <stddef.h>

// 区间校验: [start, start+len) 必须完全在用户空间内, 且每页 present+user。
// 溢出安全: start+len 回绕 (end < start) 直接判非法。
static int range_ok(uint64_t start, uint64_t len, uint64_t required) {
    if (len == 0) return 1;                       // 空区间: 不触碰任何字节
    uint64_t end = start + len;
    if (end < start) return 0;                    // 地址回绕
    if (start < USER_SPACE_START) return 0;
    if (end > USER_SPACE_END) return 0;           // 半开区间: end 允许等于上界
    for (uint64_t v = start & ~0xFFFULL; v < end; v += 0x1000) {
        uint64_t flags = 0;
        if (paging_query(v, &flags) < 0) return 0;                       // 未映射
        if ((flags & required) != required) return 0;
    }
    return 1;
}

int uaccess_ok(const void* ptr, unsigned long len) {
    return range_ok((uint64_t)(uintptr_t)ptr, (uint64_t)len, PG_PRESENT | PG_USER);
}

int uaccess_write_ok(const void* ptr, unsigned long len) {
    return range_ok((uint64_t)(uintptr_t)ptr, (uint64_t)len, PG_PRESENT | PG_USER | PG_RW);
}

int copy_from_user(void* dst, const void* user_src, unsigned long len) {
    if (!uaccess_ok(user_src, len)) return -1;
    const uint8_t* s = (const uint8_t*)user_src;
    uint8_t* d = (uint8_t*)dst;
    for (unsigned long i = 0; i < len; i++) d[i] = s[i];
    return 0;
}

int copy_to_user(void* user_dst, const void* src, unsigned long len) {
    if (!uaccess_write_ok(user_dst, len)) return -1;
    uint8_t* d = (uint8_t*)user_dst;
    const uint8_t* s = (const uint8_t*)src;
    for (unsigned long i = 0; i < len; i++) d[i] = s[i];
    return 0;
}

long strnlen_user(const char* user_s, unsigned long max) {
    if (!user_s) return -1;
    uint64_t base = (uint64_t)(uintptr_t)user_s;
    if (base < USER_SPACE_START || base >= USER_SPACE_END) return -1;
    uint64_t page_end = 0;                        // 当前已校验页的结束地址 (0=尚未校验)
    for (unsigned long i = 0; i < max; i++) {
        uint64_t v = base + (uint64_t)i;
        if (v >= USER_SPACE_END) return -1;       // 不得走出用户空间
        if (v >= page_end) {                      // 跨页才做页表校验 (整串只需 O(len/4096) 次)
            if (!range_ok(v, 1, PG_PRESENT | PG_USER)) return -1; // 该字节所在页不可访问
            page_end = (v & ~0xFFFULL) + 0x1000;
        }
        if (user_s[i] == 0) return (long)i;       // 成功: 不含 NUL 的长度
    }
    return -1;                                    // max 内没有 NUL (含过长字符串)
}
