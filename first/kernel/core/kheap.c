// kheap.c - 内核堆分配器 (边界标签隐式空闲链表, 首次适配 + 合并)
//
// 设计:
//   - 每个块: [header:8][payload][footer:8], 块大小 16 字节对齐。
//   - header 低 1 位为 ALLOC 标志, 其余为块总长(含 header+footer)。
//   - footer 镜像 header, 用于前向/后向合并。
//   - sbrk 向上扩展, 上限 KHEAP_LIMIT。
//   物理地址 == 虚拟地址 (内核前 1GB 恒等映射), 直接返回物理指针即可。
//
// K1-T1 分配标签: size 按 16 字节对齐, 低 4 位本可复用。bit0 为 ALLOC,
// header 的 bit1..3 存 tag 低 3 位, footer 的 bit1 存 tag 最高位, 合计 16 项。
// GET_SIZE/GET_ALLOC 都会掩掉低 4 位, 因此不改变既有块格式与对齐。
#include "kheap.h"
#include "cpu.h"
#include "serial.h"   // 调试: 大分配诊断输出

#include <stdint.h>

// ---- 调试打印 (定位堆分配异常) ----
static void kh_hex(uint64_t v) {
    const char* d = "0123456789ABCDEF";
    serial_debug_puts("0x");
    for (int i = 60; i >= 0; i -= 4) serial_debug_putc(d[(v >> i) & 0xF]);
}

#define WSIZE 8
#define DSIZE 16
#define ALIGN_UP(x, a)  (((x) + (a) - 1) & ~((size_t)(a) - 1))
#define CHUNK_WORDS  (4096 / WSIZE)   // 每次扩展 4KB

#define PACK(size, alloc)  ((size) | (alloc))
#define GET(p)    (*(volatile size_t*)(p))
#define PUT(p, v) (*(volatile size_t*)(p) = (v))

#define GET_SIZE(p)  (GET(p) & ~0xFUL)
#define GET_ALLOC(p) (GET(p) & 0x1UL)

// bp = 块指针(指向 payload)
#define HDRP(bp)  ((size_t*)(bp) - 1)
#define FTRP(bp)  ((size_t*)(bp) + (GET_SIZE(HDRP(bp)) / WSIZE) - 2)
#define NEXT_BLKP(bp)  ((char*)(bp) + GET_SIZE(HDRP(bp)))
#define PREV_BLKP(bp)  ((char*)(bp) - GET_SIZE((size_t*)(bp) - 2))

#define HDR_TAG_LO(p)  ((uint8_t)((GET(p) & 0xEUL) >> 1))
#define FTR_TAG_HI(p)  ((uint8_t)((GET(p) & 0x2UL) >> 1))

static size_t g_limit = 256UL * 1024 * 1024;
static char*  g_heap_base;   // 第一个块 (prologue 之后)
static char*  g_brk;         // 当前堆顶 (epilogue 所在)
static size_t g_used;        // 已分配字节 (诊断)
static size_t g_live[KTAG_COUNT];
static size_t g_peak[KTAG_COUNT];

static uint8_t get_tag(void* bp) {
    return (uint8_t)(HDR_TAG_LO(HDRP(bp)) | (FTR_TAG_HI(FTRP(bp)) << 3));
}

static void pack_block(void* bp, size_t size, size_t alloc, uint8_t tag) {
    PUT(HDRP(bp), PACK(size, alloc) | (((size_t)(tag & 0x7)) << 1));
    PUT(FTRP(bp), PACK(size, alloc) | (((size_t)((tag >> 3) & 0x1)) << 1));
}

static void tag_account(uint8_t tag, size_t bytes) {
    if (tag >= KTAG_COUNT) tag = KTAG_OTHER;
    g_live[tag] += bytes;
    if (g_live[tag] > g_peak[tag]) g_peak[tag] = g_live[tag];
}

static void tag_release(uint8_t tag, size_t bytes) {
    if (tag >= KTAG_COUNT) tag = KTAG_OTHER;
    g_live[tag] = (g_live[tag] >= bytes) ? (g_live[tag] - bytes) : 0;
}

static void* extend_heap(size_t words) {
    size_t w = (words % 2) ? words + 1 : words;   // 偶数 word, 保持对齐
    if ((size_t)g_brk > g_limit || w > (g_limit - (size_t)g_brk) / WSIZE) {
        return NULL;
    }
    char* old = g_brk;
    // 新块: header + footer(epilogue 旧的被覆盖, 末尾写新 epilogue)
    pack_block(old, w * WSIZE, 0, 0);        // 新空闲块 header + footer
    g_brk = old + w * WSIZE;
    PUT(HDRP(g_brk), PACK(0, 1));            // 新 epilogue
    // 与之前可能的空闲块合并
    return (void*)old;   // 返回该空闲块 payload
}

void kheap_init(void) {
    g_heap_base = (char*)KHEAP_START;
    g_brk = g_heap_base;
    g_used = 0;
    for (int i = 0; i < KTAG_COUNT; i++) {
        g_live[i] = 0;
        g_peak[i] = 0;
    }
    // prologue: 分配 dummy 块, 使 PREV_BLKP 安全
    PUT(g_heap_base, 0);                       // alignment padding
    pack_block(g_heap_base + DSIZE, DSIZE, 1, 0);   // prologue header + footer
    g_brk = g_heap_base + DSIZE * 2;
    PUT(HDRP(g_brk), PACK(0, 1));                 // epilogue
    extend_heap(CHUNK_WORDS);
}

static void* coalesce(void* bp) {
    size_t prev_alloc = GET_ALLOC(FTRP(PREV_BLKP(bp)));
    size_t next_alloc = GET_ALLOC(HDRP(NEXT_BLKP(bp)));
    size_t size = GET_SIZE(HDRP(bp));

    if (prev_alloc && next_alloc) return bp;
    if (prev_alloc && !next_alloc) {
        size += GET_SIZE(HDRP(NEXT_BLKP(bp)));
        pack_block(bp, size, 0, 0);
    } else if (!prev_alloc && next_alloc) {
        size += GET_SIZE(HDRP(PREV_BLKP(bp)));
        bp = PREV_BLKP(bp);
        pack_block(bp, size, 0, 0);
    } else {
        size += GET_SIZE(HDRP(PREV_BLKP(bp))) + GET_SIZE(HDRP(NEXT_BLKP(bp)));
        bp = PREV_BLKP(bp);
        pack_block(bp, size, 0, 0);
    }
    return bp;
}

static void* find_fit(size_t asize) {
    // 首次适配, 从 prologue 之后的第一个块开始
    for (char* p = g_heap_base + DSIZE * 2; ; p = NEXT_BLKP(p)) {
        size_t h = GET(HDRP(p));
        if ((h & ~0xFUL) == 0) break;            // 到达 epilogue
        if (!(h & 0x1) && (h & ~0xFUL) >= asize) return p;
    }
    return NULL;
}

static void place(void* bp, size_t asize, uint8_t tag) {
    size_t csize = GET_SIZE(HDRP(bp));
    if (csize - asize >= DSIZE * 4) {            // 剩余足够拆出新空闲块
        pack_block(bp, asize, 1, tag);
        char* nb = (char*)NEXT_BLKP(bp);
        pack_block(nb, csize - asize, 0, 0);
    } else {
        pack_block(bp, csize, 1, tag);
    }
}

static void* malloc_locked(size_t size, uint8_t tag) {
    if (size == 0 || size > SIZE_MAX - DSIZE * 4) return NULL;
    if (tag >= KTAG_COUNT) tag = KTAG_OTHER;
    size_t asize = ALIGN_UP(size + DSIZE * 2, DSIZE * 2); // header+footer + 对齐
    void* bp = find_fit(asize);
    if (!bp) {
        bp = extend_heap(asize / WSIZE + CHUNK_WORDS);
        if (!bp) return NULL;
        bp = coalesce(bp);
    }
    place(bp, asize, tag);
    // 记账口径: "整块计费" —— 记 place() 之后该块的真实大小 (拆分后 == asize,
    // 未拆分时 == 整个空闲块, 调用者可用空间也确实是这么大)。free_locked 用同一
    // 个字段做减法, 两边一致, 不会因拆分出的余块而向上漂移。
    size_t blk = GET_SIZE(HDRP(bp));
    g_used += blk;
    tag_account(tag, blk);
    return bp;
}

static void free_locked(void* ptr) {
    if (!ptr) return;
    uint8_t tag = get_tag(ptr);
    size_t blk = GET_SIZE(HDRP(ptr));
    g_used -= blk;
    tag_release(tag, blk);
    pack_block(ptr, blk, 0, 0);
    coalesce(ptr);
}

static void* realloc_locked(void* ptr, size_t size) {
    if (!ptr) return malloc_locked(size, KTAG_NONE);
    if (size == 0) { free_locked(ptr); return NULL; }
    if (size > SIZE_MAX - DSIZE * 4) return NULL;
    size_t old = GET_SIZE(HDRP(ptr));
    size_t need = ALIGN_UP(size + DSIZE * 2, DSIZE * 2);
    if (old >= need) return ptr;
    uint8_t tag = get_tag(ptr);
    void* np = malloc_locked(size, tag);
    if (!np) return NULL;
    // 只拷贝调用者可见的字节。分配时 asize = ALIGN_UP(size + 2*DSIZE, 2*DSIZE),
    // 且块大小 >= asize, 所以当初请求的长度一定 <= old - 2*DSIZE: 取
    // min(本次请求长度, old - 2*DSIZE) 既能拷全旧数据, 又不会把未拆分余块的
    // 松弛字节 (相邻堆块的数据) 带进新块 (旧代码用 old - DSIZE 会多拷 16 字节)。
    size_t copy = old > DSIZE * 2 ? old - DSIZE * 2 : 0;
    if (copy > size) copy = size;
    for (size_t i = 0; i < copy; i++)
        ((char*)np)[i] = ((char*)ptr)[i];
    free_locked(ptr);
    return np;
}

size_t kheap_used(void)       { return g_used; }
size_t kheap_free_total(void) {
    uint64_t flags = irq_save();
    size_t total = 0;
    for (char* p = g_heap_base + DSIZE * 2; ; p = NEXT_BLKP(p)) {
        size_t h = GET(HDRP(p));
        if ((h & ~0xFUL) == 0) break;
        if (!(h & 0x1)) total += (h & ~0xFUL);
    }
    irq_restore(flags);
    return total;
}

void* kmalloc_tag(size_t size, uint8_t tag) {
    uint64_t flags = irq_save();
    void* result = malloc_locked(size, tag);
    if (size >= 0x100000) {
        serial_debug_puts("[kheap] kmalloc size="); kh_hex(size);
        serial_debug_puts(" -> "); kh_hex((uint64_t)(uintptr_t)result);
        serial_debug_puts(" brk="); kh_hex((uint64_t)(uintptr_t)g_brk);
        serial_debug_puts(" limit="); kh_hex((uint64_t)g_limit);
        serial_debug_puts("\r\n");
    }
    irq_restore(flags);
    return result;
}

void* kmalloc(size_t size) {
    return kmalloc_tag(size, KTAG_NONE);
}

void kfree(void* ptr) {
    uint64_t flags = irq_save();
    free_locked(ptr);
    irq_restore(flags);
}

void* krealloc(void* ptr, size_t size) {
    uint64_t flags = irq_save();
    void* result = realloc_locked(ptr, size);
    irq_restore(flags);
    return result;
}

void kheap_report(kheap_report_t* out) {
    if (!out) return;
    for (int i = 0; i < KTAG_COUNT; i++) {
        out->live_bytes[i] = g_live[i];
        out->peak_bytes[i] = g_peak[i];
    }
    uint64_t flags = irq_save();
    size_t largest = 0;
    size_t free_total = 0;
    for (char* p = g_heap_base + DSIZE * 2; ; p = NEXT_BLKP(p)) {
        size_t h = GET(HDRP(p));
        if ((h & ~0xFUL) == 0) break;
        if (!(h & 0x1)) {
            size_t s = h & ~0xFUL;
            free_total += s;
            if (s > largest) largest = s;
        }
    }
    irq_restore(flags);
    out->largest_free = largest;
    out->frag_permille = free_total
        ? (uint32_t)(1000 - (largest * 1000) / free_total) : 0;
}

int kheap_leak_tag(size_t threshold, size_t* bytes) {
    if (!threshold) return -1;
    /* KTAG_NONE 是未标注的默认分配, 不代表泄漏; OTHER 是兜底桶。 */
    for (int i = KTAG_KERNEL; i < KTAG_OTHER; i++) {
        if (g_live[i] >= threshold) {
            if (bytes) *bytes = g_live[i];
            return i;
        }
    }
    return -1;
}

void kheap_set_limit(uint64_t limit) {
    // 下限保护: 引导器内存探测异常时忽略 (如 UEFI 路径未写 0x6420 读到垃圾值),
    // 保持默认/原上限, 避免堆被压到远小于实际需求导致 kmalloc(gfx backbuffer) 失败。
    if (limit < (uint64_t)KHEAP_START + 16ULL * 1024 * 1024) {
        g_limit = KHEAP_LIMIT;
        return;
    }
    g_limit = limit < KHEAP_LIMIT ? (size_t)limit : KHEAP_LIMIT;
}