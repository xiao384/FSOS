// kheap.h - 内核堆分配器接口
#ifndef KHEAP_H
#define KHEAP_H

#include <stddef.h>
#include <stdint.h>

// 堆起点: MicroPython GC 堆结束于 0x01800000, 内核堆紧随其后
#ifndef KHEAP_START
#define KHEAP_START 0x01800000UL
#endif
// 堆上限: 扩展至 0x1C000000 (~448MB), 但严格低于用户代码区(0x20000000),
// 以免与用户进程代码 / 内核栈(保留 0x1C000000..0x1D000000)冲突。
#ifndef KHEAP_LIMIT
#define KHEAP_LIMIT 0x1C000000UL
#endif

void  kheap_init(void);
void  kheap_set_limit(uint64_t limit);
void* kmalloc(size_t size);
void* kmalloc_tag(size_t size, uint8_t tag);
void  kfree(void* ptr);
void* krealloc(void* ptr, size_t size);

// 诊断
size_t kheap_used(void);
size_t kheap_free_total(void);

// K1-T1: 16 项分配标签。标签越界一律归 KTAG_OTHER。
typedef enum {
    KTAG_NONE = 0, KTAG_KERNEL, KTAG_GUI, KTAG_PROC, KTAG_VFS,
    KTAG_NET, KTAG_DRV, KTAG_LINUX, KTAG_MODULE, KTAG_GFX,
    KTAG_FONT, KTAG_SANDBOX, KTAG_TEMP, KTAG_DIAG, KTAG_TEST,
    KTAG_OTHER
} ktag_t;
#define KTAG_COUNT 16

typedef struct {
    size_t   live_bytes[KTAG_COUNT];
    size_t   peak_bytes[KTAG_COUNT];
    size_t   largest_free;      // 最大空闲块 (含 header+footer, 字节)
    uint32_t frag_permille;     // 1 - largest_free/free_total, 千分比
} kheap_report_t;

// 输出各标签 live/peak、最大空闲块与碎片率; out==NULL 无操作。
void kheap_report(kheap_report_t* out);

// 返回首个 live_bytes >= threshold 的标签; 无则 -1, bytes 回填该标签字节数。
int  kheap_leak_tag(size_t threshold, size_t* bytes);

#endif // KHEAP_H