// pmm.c - 物理页帧分配器: 位图 + 每帧引用计数 (真实低端 RAM, 恒等映射直接访问)
//
// 为什么不再复用内核堆: 帧会被以 PG_USER|PG_OWNED 映射给 ring3。若"帧"就是
// kmalloc 的切片, 等于把内核堆直接暴露给用户进程 (隔离漏洞)。帧必须来自真实
// 物理内存, 并与内核堆窗口 / 内核镜像 / 固件保留区完全隔离。
#include "pmm.h"
#include "kheap.h"
#include "cpu.h"
#include <stdint.h>

// 位图覆盖上限: 4GB -> 1048576 个 4KB 帧 (与 loader.asm 的 0~4GB 恒等映射一致)
#define PMM_MAX_FRAMES    (1UL << 20)
#define PMM_BITMAP_BYTES  (PMM_MAX_FRAMES / 8)

// 保留帧的引用计数哨兵: 既不可分配也不可释放
#define PMM_REF_RESERVED  0xFFU
// 普通帧引用计数上限 (饱和处理, 避免 uint8_t 回绕)
#define PMM_REF_MAX       0xFEU

// 永久保留的物理区间 (见 pmm_init 中的逐条说明)
#define PMM_LOW_END           0x00100000ULL   // 低端 1MB (引导结构/VGA/页表区)
#define PMM_MP_HEAP_START     0x01000000ULL   // MicroPython GC 堆 (mpconfigport.h)
#define PMM_MP_HEAP_END       0x01800000ULL
#define PMM_KSTACK_START      0x1C000000ULL   // 内核栈保留区 (loader.asm: rsp=0x1D000000)
#define PMM_KSTACK_END        0x1D000000ULL
#define PMM_USER_IDENT_START  0x20000000ULL   // loader 把 512MB~1GB 恒等映射为 user
#define PMM_USER_IDENT_END    0x40000000ULL
#define PMM_MMIO_START        0xC0000000ULL   // loader 把 3~4GB 映射为 MMIO (VBE LFB)
#define PMM_MMIO_END          0x100000000ULL

// 显式归位 .bss (NOBITS, 不进镜像; 由 start.asm 的 _start 用 rep stosq 清零)。
//
// 根因修复在 tools/build_config.py: 去掉 -fdata-sections 后, 无初值 static 数组
// 会自动落 .bss (带该标志时 MinGW/GCC 会把它们编成 .data$<name> 并连 1.15MB
// 零字节一起写进镜像, 直接撑爆 KERNEL_MAX_SECTORS 布局上限 —— 这正是首次完整
// 构建失败的原因)。
//
// 这里仍保留显式属性作为双保险, 与 user/editor.c 等处的既有约定一致:
// 即便将来有人重新引入 -fdata-sections, 这两个数组也不会再进镜像。
static uint8_t  g_frame_bitmap[PMM_BITMAP_BYTES] __attribute__((section(".bss")));  // 1=不可分配, 0=空闲
static uint8_t  g_frame_ref[PMM_MAX_FRAMES]      __attribute__((section(".bss")));  // 每帧引用计数 (0=空闲, 0xFF=保留)
static uint32_t s_search_hint = 0;                 // 下次搜索起点 (帧号)
static uint32_t s_alloc_ceiling = 0;               // 可分配帧数上限 (0=总量未知)
static uint64_t s_allocated = 0;                   // 已交出帧的字节数

// 真实物理内存总量 (由引导器 e820 检测, kernel_main 写入; 0=未知)
static uint64_t s_phys_total = 0;
// 内核镜像占用 (链接脚本 __kernel_end - 1MB 加载基址)
extern char __kernel_end;
static uint64_t s_kernel_bytes = (uint64_t)&__kernel_end - 0x100000ULL;

// 把 [base, end) 覆盖到的帧标记为保留: 位图置 1 且引用计数写哨兵
// (永不分配, 永不被 pmm_free_frame 回收)。超出位图范围的部分忽略。
static void pmm_reserve(uint64_t base, uint64_t end) {
    const uint64_t limit_phys = (uint64_t)PMM_MAX_FRAMES * PMM_PAGE;
    if (base >= limit_phys) return;
    if (end > limit_phys) end = limit_phys;
    if (end <= base) return;
    uint32_t first = (uint32_t)(base / PMM_PAGE);
    uint32_t last = (uint32_t)((end + PMM_PAGE - 1) / PMM_PAGE);
    for (uint32_t i = first; i < last; i++) {
        g_frame_bitmap[i >> 3] |= (uint8_t)(1u << (i & 7));
        g_frame_ref[i] = PMM_REF_RESERVED;
    }
}

void pmm_init(void) {
    for (unsigned i = 0; i < PMM_BITMAP_BYTES; i++) g_frame_bitmap[i] = 0;
    for (unsigned i = 0; i < PMM_MAX_FRAMES; i++) g_frame_ref[i] = 0;
    s_allocated = 0;
    s_phys_total = 0;
    s_alloc_ceiling = 0;                                  // 总量未知: 拒绝分配
    s_search_hint = (uint32_t)(PMM_LOW_END / PMM_PAGE);    // 帧 0 起永不返回
    pmm_reserve(0, PMM_LOW_END);                          // 引导结构/VGA/页表/低端缓冲
    pmm_reserve(PMM_LOW_END, (uint64_t)(uintptr_t)&__kernel_end);  // 内核镜像 (含 BSS)
    pmm_reserve(PMM_MP_HEAP_START, PMM_MP_HEAP_END);      // MicroPython GC 堆窗口
    pmm_reserve((uint64_t)KHEAP_START, (uint64_t)KHEAP_LIMIT);     // 内核堆窗口
    pmm_reserve(PMM_KSTACK_START, PMM_KSTACK_END);        // 内核栈保留区
    // loader.asm 把 512MB~1GB 恒等映射为 user: ring3 可直接读写该物理区间,
    // 因此不能把进程私有帧放在那里 (否则又变成跨进程可读写的共享内存)。
    pmm_reserve(PMM_USER_IDENT_START, PMM_USER_IDENT_END);
    // loader.asm 把 3~4GB 映射为 MMIO (VBE LFB 等), 不是通用 RAM。
    pmm_reserve(PMM_MMIO_START, PMM_MMIO_END);
}

uint64_t pmm_alloc_frame(void) {
    uint64_t flags = irq_save();
    uint32_t ceiling = s_alloc_ceiling;
    uint64_t pa = 0;
    if (ceiling > (uint32_t)PMM_MAX_FRAMES) ceiling = (uint32_t)PMM_MAX_FRAMES;
    if (ceiling) {
        uint32_t i = s_search_hint;
        // 不变式: 低于 s_search_hint 的帧全部已被占用 (释放时会回退该起点),
        // 因此只需向下扫描; 扫到上限仍无空闲即表示位图耗尽。
        while (i < ceiling && (g_frame_bitmap[i >> 3] & (uint8_t)(1u << (i & 7)))) i++;
        if (i < ceiling) {
            g_frame_bitmap[i >> 3] |= (uint8_t)(1u << (i & 7));
            g_frame_ref[i] = 1;
            s_search_hint = i + 1;
            s_allocated += PMM_PAGE;
            pa = (uint64_t)i * PMM_PAGE;
        } else {
            s_search_hint = ceiling;                      // 已耗尽: 下次立即失败
        }
    }
    irq_restore(flags);
    // 总量未知 (ceiling==0) 或耗尽: 返回 0 而不是伪帧地址。
    if (!pa) return 0;
    // 清零: elf_load / sched / syscall 都依赖拿到全零页。
    for (unsigned k = 0; k < PMM_PAGE; k++) ((uint8_t*)(uintptr_t)pa)[k] = 0;
    return pa;
}

void pmm_retain_frame(uint64_t pa) {
    if (!pa || (pa & (PMM_PAGE - 1))) return;
    uint64_t flags = irq_save();
    uint32_t i = (uint32_t)(pa >> 12);
    if (i < PMM_MAX_FRAMES) {
        uint8_t r = g_frame_ref[i];
        // r==0: 非本分配器交出的帧 (内核堆/恒等映射页), 忽略;
        // r==PMM_REF_RESERVED: 保留帧, 只增不减的语义不适用。
        if (r != 0 && r < PMM_REF_MAX) g_frame_ref[i] = (uint8_t)(r + 1);
    }
    irq_restore(flags);
}

void pmm_free_frame(uint64_t pa) {
    if (!pa || (pa & (PMM_PAGE - 1))) return;
    uint64_t flags = irq_save();
    uint32_t i = (uint32_t)(pa >> 12);
    if (i < PMM_MAX_FRAMES) {
        uint8_t r = g_frame_ref[i];
        if (r != 0 && r != PMM_REF_RESERVED) {
            if (r > 1) {
                g_frame_ref[i] = (uint8_t)(r - 1);
            } else {
                g_frame_ref[i] = 0;
                g_frame_bitmap[i >> 3] &= (uint8_t)~(1u << (i & 7));
                if (s_allocated >= PMM_PAGE) s_allocated -= PMM_PAGE;
                if (i < s_search_hint) s_search_hint = i;   // 低端帧可被复用
            }
        }
    }
    irq_restore(flags);
}

void pmm_set_phys_total(uint64_t total) {
    uint64_t flags = irq_save();
    s_phys_total = total;
    const uint64_t limit_phys = (uint64_t)PMM_MAX_FRAMES * PMM_PAGE;
    uint64_t usable = total < limit_phys ? total : limit_phys;
    s_alloc_ceiling = (uint32_t)(usable / PMM_PAGE);
    // 总量之上 (以及位图覆盖不到的物理内存) 的帧永不分配: pmm_alloc_frame 只在
    // [0, s_alloc_ceiling) 内搜索 —— 等价于把总量之上的帧全部标记为保留, 但不会
    // 覆盖已分配帧的引用计数 (总量可重复设置)。
    if (s_search_hint >= s_alloc_ceiling) s_search_hint = (uint32_t)(PMM_LOW_END / PMM_PAGE);
    irq_restore(flags);
    kheap_set_limit(total ? total : (256ULL * 1024 * 1024));
}

uint64_t pmm_allocated_bytes(void) {
    return s_allocated;
}

uint64_t phys_mem_total_bytes(void) {
    // 检测失败 (0) 时回退到 QEMU 默认 256MB, 保证控制中心始终有值
    return s_phys_total ? s_phys_total : (256ULL * 1024 * 1024);
}

uint64_t phys_mem_used_bytes(void) {
    uint64_t used = s_kernel_bytes;                 // 内核镜像 (代码/数据/BSS)
    used += (uint64_t)kheap_used();                 // 内核堆分配
    used += s_allocated;                            // 已交出的物理帧 (不再是堆的一部分)
    return used;
}
