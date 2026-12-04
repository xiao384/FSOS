// elf.c - ELF64 加载器实现 (阶段 3)
#include "elf.h"
#include "paging.h"
#include "pmm.h"
#include <stdint.h>
#include <stddef.h>

// ELF64 数据结构
typedef struct {
    uint8_t  e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} __attribute__((packed)) elf64_ehdr_t;

typedef struct {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} __attribute__((packed)) elf64_phdr_t;

#define ET_EXEC   2
#define EM_X86_64 0x3E
#define PT_LOAD   1
#define PT_INTERP 3    // P1: 动态链接器路径 (ld-linux)
#define PT_DYNAMIC 2   // P1: 动态段

int elf_validate(const void* elf_data, size_t size) {
    if (!elf_data || size < sizeof(elf64_ehdr_t)) return -1;
    const uint8_t* p = (const uint8_t*)elf_data;
    // magic: 0x7F 'E' 'L' 'F'
    if (p[0] != 0x7F || p[1] != 'E' || p[2] != 'L' || p[3] != 'F') return -1;
    // ELFCLASS64 = 2
    if (p[4] != 2) return -1;
    // ELFDATA2LSB = 1
    if (p[5] != 1) return -1;

    const elf64_ehdr_t* eh = (const elf64_ehdr_t*)elf_data;
    if (eh->e_type != ET_EXEC) return -1;
    if (eh->e_machine != EM_X86_64) return -1;
    if (eh->e_phnum == 0 || eh->e_phoff == 0) return -1;
    if (eh->e_phentsize != sizeof(elf64_phdr_t) || eh->e_phoff > size ||
        eh->e_phnum > (size - eh->e_phoff) / sizeof(elf64_phdr_t)) return -1;
    const elf64_phdr_t* ph = (const elf64_phdr_t*)(p + eh->e_phoff);
    int entry_ok = 0;
    for (unsigned i = 0; i < eh->e_phnum; i++) {
        const elf64_phdr_t* seg = &ph[i];
        if (seg->p_type != PT_LOAD) continue;
        if (seg->p_filesz > seg->p_memsz || seg->p_offset > size ||
            seg->p_filesz > size - seg->p_offset ||
            !paging_is_user(seg->p_vaddr) ||
            seg->p_memsz > USER_SPACE_END - seg->p_vaddr) return -1;
        if ((seg->p_flags & 1) && eh->e_entry >= seg->p_vaddr &&
            eh->e_entry - seg->p_vaddr < seg->p_memsz) entry_ok = 1;
    }
    if (!entry_ok) return -1;
    return 0;
}

// 区间 [from, to) 是否落在除 skip 之外的其他 PT_LOAD 段的数据区内
static int seg_range_taken(const elf64_phdr_t* ph, unsigned phnum, unsigned skip,
                           uint64_t from, uint64_t to) {
    for (unsigned i = 0; i < phnum; i++) {
        if (i == skip) continue;
        const elf64_phdr_t* s = &ph[i];
        if (s->p_type != PT_LOAD || s->p_memsz == 0) continue;
        uint64_t lo = s->p_vaddr, hi = s->p_vaddr + s->p_memsz;
        if (from < hi && lo < to) return 1;
    }
    return 0;
}

uint64_t elf_load(const void* elf_data, size_t size) {
    if (elf_validate(elf_data, size) != 0) return 0;

    const elf64_ehdr_t* eh = (const elf64_ehdr_t*)elf_data;
    const elf64_phdr_t* ph = (const elf64_phdr_t*)((const uint8_t*)elf_data + eh->e_phoff);

    // 上一段实际映射过的页区间 [prev_lo, prev_hi)。相邻 PT_LOAD 段可能共享同一个
    // 4KB 页 (例如 .text 尾与 .rodata 头同页): 这些页已经有帧, 不能再分配/映射一次
    // —— paging_map_4k 会释放旧帧, 前一段的数据随之丢失并泄漏一帧。
    // 只复用"上一段确实映射过"的页; 段序异常或起始页在区间之外时一律自己映射,
    // 避免写向未映射地址 (内核 #PF)。
    uint64_t prev_lo = 0, prev_hi = 0;

    // W^X 两遍加载: 第一遍全部按 RW 映射以便内核在 CR0.WP=1 下写入用户页;
    // 第二遍把只读段 (无 PF_W) 重映射为 不可写+可执行 (清 PG_RW, 保持无 PG_NX)。
    // 记录只读段的页范围 (最多 8 段, 与典型 ELF 一致; 超限时放弃加固保持 RW)。
    uint64_t ro_pages[16][2];
    int ro_count = 0;

    for (uint16_t i = 0; i < eh->e_phnum; i++) {
        const elf64_phdr_t* seg = &ph[i];
        if (seg->p_type != PT_LOAD) continue;

        // 边界检查: 用减法形式避免 p_offset + p_filesz 溢出 (与 elf_validate 一致)
        if (seg->p_filesz > size || seg->p_offset > size - seg->p_filesz) return 0;
        // 用户段地址 0 非法 (elf_validate 也会拒绝): 静默跳过会让程序缺段运行,
        // 直接拒绝整个文件更安全。
        if (seg->p_vaddr == 0) return 0;

        /* The virtual user address is not necessarily backed by RAM (256MB
         * guests in particular). Allocate real frames before copying. */
        uint64_t first = seg->p_vaddr & ~0xFFFULL;      // 本段首页 (页对齐)
        uint64_t page_start = first;
        if (page_start >= prev_lo && page_start < prev_hi)
            page_start = prev_hi;                       // 共享页: 从上一段终点之后接着映射
        uint64_t end = (seg->p_vaddr + seg->p_memsz + 0xFFF) & ~0xFFFULL;

        for (uint64_t v = page_start; v < end; v += 0x1000) {
            uint64_t pa = pmm_alloc_frame();
            if (!pa) return 0;
            // 第一遍统一按 RW 映射 (内核需在 WP=1 下拷贝); 权限在第二遍收敛。
            // 历史单段 p_flags=7 全程 RW (兼容), 交付镜像用 RX(5)+RW(6) 双段。
            if (paging_map_4k(v, pa, PG_USER | PG_RW | PG_NX | PG_OWNED)) {
                pmm_free_frame(pa);
                return 0;
            }
            if (!(seg->p_flags & 2) && ro_count < 16)
                ro_pages[ro_count][0] = v, ro_pages[ro_count][1] = pa, ro_count++;
        }
        // 记录本段涉及且已映射的页区间 (复用来的页 + 新映射的页)。
        // 循环没有执行时 end <= page_start, 区间退化为复用页的终点。
        uint64_t mapped_hi = end > page_start ? end : page_start;
        if (mapped_hi > first) { prev_lo = first; prev_hi = mapped_hi; }

        // 复制 p_filesz 字节到 p_vaddr
        uint8_t* dst = (uint8_t*)(uintptr_t)seg->p_vaddr;
        const uint8_t* src = (const uint8_t*)elf_data + seg->p_offset;
        for (uint64_t j = 0; j < seg->p_filesz; j++) dst[j] = src[j];

        // BSS 区清零 (p_memsz > p_filesz 的部分)
        for (uint64_t j = seg->p_filesz; j < seg->p_memsz; j++) dst[j] = 0;

        // 末页 p_memsz 之后的字节清零: 新帧已是全零, 但复用的共享页可能残留数据。
        // 若该区间属于本镜像另一个 PT_LOAD 段的数据区 (段重叠的 ELF), 则不清零
        // —— 那是同一程序的数据, 清零会破坏它。
        uint64_t zfrom = seg->p_vaddr + seg->p_memsz;
        if (zfrom < end && !seg_range_taken(ph, eh->e_phnum, i, zfrom, end)) {
            uint8_t* zd = (uint8_t*)(uintptr_t)zfrom;
            for (uint64_t j = 0; j < end - zfrom; j++) zd[j] = 0;
        }

    }

    // 第二遍: 只读段收敛为 RX (清 PG_RW 防写, 清 PG_NX 允许执行)。
    // paging_map_4k 同 pa 重映射不会释放帧 (paging.c:201), 安全。
    for (int i = 0; i < ro_count; i++) {
        paging_map_4k(ro_pages[i][0], ro_pages[i][1], PG_USER | PG_OWNED);
    }

    return eh->e_entry;
}
