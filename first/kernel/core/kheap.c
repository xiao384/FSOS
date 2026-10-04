// kheap.c - 内核堆分配器 (边界标签隐式空闲链表, 首次适配 + 合并)
//
// 设计:
//   - 每个块: [header:8][payload][footer:8], 块大小 16 字节对齐。
//   - header 低 1 位为 ALLOC 标志, 其余为块总长(含 header+footer)。
//   - footer 镜像 header, 用于前向/后向合并。
//   - sbrk 向上扩展, 上限 KHEAP_LIMIT。
//   物理地址 == 虚拟地址 (内核前 1GB 恒等映射), 直接返回物理指针即可。
#include "kheap.h"
#include "cpu.h"

#include <stdint.h>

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

static size_t g_limit = 256UL * 1024 * 1024;
static char*  g_heap_base;   // 第一个块 (prologue 之后)
static char*  g_brk;         // 当前堆顶 (epilogue 所在)
static size_t g_used;        // 已分配字节 (诊断)

static void* extend_heap(size_t words) {
    size_t w = (words % 2) ? words + 1 : words;   // 偶数 word, 保持对齐
    if ((size_t)g_brk > g_limit || w > (g_limit - (size_t)g_brk) / WSIZE) {
        return NULL;
    }
    char* old = g_brk;
    // 新块: header + footer(epilogue 旧的被覆盖, 末尾写新 epilogue)
    PUT(HDRP(old), PACK(w * WSIZE, 0));      // 新空闲块 header
    PUT(FTRP(old), PACK(w * WSIZE, 0));      // 新空闲块 footer
    g_brk = old + w * WSIZE;
    PUT(HDRP(g_brk), PACK(0, 1));            // 新 epilogue
    // 与之前可能的空闲块合并
    return (void*)old;   // 返回该空闲块 payload
}

void kheap_init(void) {
    g_heap_base = (char*)KHEAP_START;
    g_brk = g_heap_base;
    g_used = 0;
    // prologue: 分配 dummy 块, 使 PREV_BLKP 安全
    PUT(g_heap_base, 0);                       // alignment padding
    PUT(g_heap_base + WSIZE, PACK(DSIZE, 1));   // prologue header
    PUT(g_heap_base + DSIZE, PACK(DSIZE, 1));   // prologue footer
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
        PUT(HDRP(bp), PACK(size, 0));
        PUT(FTRP(bp), PACK(size, 0));
    } else if (!prev_alloc && next_alloc) {
        size += GET_SIZE(HDRP(PREV_BLKP(bp)));
        PUT(HDRP(PREV_BLKP(bp)), PACK(size, 0));
        PUT(FTRP(bp), PACK(size, 0));
        bp = PREV_BLKP(bp);
    } else {
        size += GET_SIZE(HDRP(PREV_BLKP(bp))) + GET_SIZE(HDRP(NEXT_BLKP(bp)));
        PUT(HDRP(PREV_BLKP(bp)), PACK(size, 0));
        PUT(FTRP(NEXT_BLKP(bp)), PACK(size, 0));
        bp = PREV_BLKP(bp);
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

static void place(void* bp, size_t asize) {
    size_t csize = GET_SIZE(HDRP(bp));
    if (csize - asize >= DSIZE * 4) {            // 剩余足够拆出新空闲块
        PUT(HDRP(bp), PACK(asize, 1));
        PUT(FTRP(bp), PACK(asize, 1));
        char* nb = (char*)NEXT_BLKP(bp);
        PUT(HDRP(nb), PACK(csize - asize, 0));
        PUT(FTRP(nb), PACK(csize - asize, 0));
    } else {
        PUT(HDRP(bp), PACK(csize, 1));
        PUT(FTRP(bp), PACK(csize, 1));
    }
}

static void* malloc_locked(size_t size) {
    if (size == 0 || size > SIZE_MAX - DSIZE * 4) return NULL;
    size_t asize = ALIGN_UP(size + DSIZE * 2, DSIZE * 2); // header+footer + 对齐
    void* bp = find_fit(asize);
    if (!bp) {
        bp = extend_heap(asize / WSIZE + CHUNK_WORDS);
        if (!bp) return NULL;
        bp = coalesce(bp);
    }
    place(bp, asize);
    // 记账口径: "整块计费" —— 记 place() 之后该块的真实大小 (拆分后 == asize,
    // 未拆分时 == 整个空闲块, 调用者可用空间也确实是这么大)。free_locked 用同一
    // 个字段做减法, 两边一致, 不会因拆分出的余块而向上漂移。
    size_t blk = GET_SIZE(HDRP(bp));
    g_used += blk;
    return bp;
}

static void free_locked(void* ptr) {
    if (!ptr) return;
    size_t blk = GET_SIZE(HDRP(ptr));
    PUT(HDRP(ptr), PACK(blk, 0));
    PUT(FTRP(ptr), PACK(blk, 0));
    g_used -= blk;   // 与 malloc_locked 的加法同口径: 整块大小
    coalesce(ptr);
}

static void* realloc_locked(void* ptr, size_t size) {
    if (!ptr) return malloc_locked(size);
    if (size == 0) { free_locked(ptr); return NULL; }
    if (size > SIZE_MAX - DSIZE * 4) return NULL;
    size_t old = GET_SIZE(HDRP(ptr));
    size_t need = ALIGN_UP(size + DSIZE * 2, DSIZE * 2);
    if (old >= need) return ptr;
    void* np = malloc_locked(size);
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

void* kmalloc(size_t size) {
    uint64_t flags = irq_save();
    void* result = malloc_locked(size);
    irq_restore(flags);
    return result;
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

void kheap_set_limit(uint64_t limit) {
    // 下限保护: 引导器内存探测异常时忽略 (如 UEFI 路径未写 0x6420 读到垃圾值),
    // 保持默认/原上限, 避免堆被压到远小于实际需求导致 kmalloc(gfx backbuffer) 失败。
    if (limit < (uint64_t)KHEAP_START + 16ULL * 1024 * 1024) {
        g_limit = KHEAP_LIMIT;
        return;
    }
    g_limit = limit < KHEAP_LIMIT ? (size_t)limit : KHEAP_LIMIT;
}
