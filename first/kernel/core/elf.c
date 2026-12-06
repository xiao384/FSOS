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
#define PF_X       1
#define PF_W       2

static uint64_t seg_page_start(const elf64_phdr_t* seg) {
    return seg->p_vaddr & ~0xFFFULL;
}

/* Called only after checking p_vaddr + p_memsz against USER_SPACE_END. */
static uint64_t seg_page_end(const elf64_phdr_t* seg) {
    return (seg->p_vaddr + seg->p_memsz + 0xFFFULL) & ~0xFFFULL;
}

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
        if (!seg->p_memsz) continue;
        if ((seg->p_flags & (PF_W | PF_X)) == (PF_W | PF_X)) return -1;
        for (unsigned j = 0; j < i; j++) {
            const elf64_phdr_t* other = &ph[j];
            if (other->p_type != PT_LOAD || !other->p_memsz) continue;
            /* Reject conflicting bytes before allocating or copying anything.
             * Disjoint segments may share a page, in any program-header order. */
            if (seg->p_vaddr < other->p_vaddr + other->p_memsz &&
                other->p_vaddr < seg->p_vaddr + seg->p_memsz) return -1;
            if (seg_page_start(seg) < seg_page_end(other) &&
                seg_page_start(other) < seg_page_end(seg) &&
                ((seg->p_flags | other->p_flags) & (PF_W | PF_X)) == (PF_W | PF_X))
                return -1;
        }
        if ((seg->p_flags & PF_X) && eh->e_entry >= seg->p_vaddr &&
            eh->e_entry - seg->p_vaddr < seg->p_memsz) entry_ok = 1;
    }
    if (!entry_ok) return -1;
    return 0;
}

/* A page is allocated once even if its segments are unordered/nonadjacent.
 * Its final access is the union of all intersecting segments, checked for
 * write+execute conflicts by elf_validate before any mappings are changed. */
static int page_load_flags(const elf64_phdr_t* ph, unsigned phnum, uint64_t page,
                           uint32_t* flags) {
    int found = 0;
    uint32_t merged = 0;
    for (unsigned i = 0; i < phnum; i++) {
        const elf64_phdr_t* s = &ph[i];
        if (s->p_type != PT_LOAD || s->p_memsz == 0) continue;
        if (page >= seg_page_start(s) && page < seg_page_end(s)) {
            found = 1;
            merged |= s->p_flags;
        }
    }
    if (flags) *flags = merged;
    return found;
}

uint64_t elf_load(const void* elf_data, size_t size) {
    if (elf_validate(elf_data, size) != 0) return 0;

    const elf64_ehdr_t* eh = (const elf64_ehdr_t*)elf_data;
    const elf64_phdr_t* ph = (const elf64_phdr_t*)((const uint8_t*)elf_data + eh->e_phoff);

    // 暂存为 RW+NX, 完成所有复制后按页合并 PF_W/PF_X 并收敛权限。
    for (uint16_t i = 0; i < eh->e_phnum; i++) {
        const elf64_phdr_t* seg = &ph[i];
        if (seg->p_type != PT_LOAD || !seg->p_memsz) continue;

        /* The virtual user address is not necessarily backed by RAM (256MB
         * guests in particular). Allocate real frames before copying. */
        uint64_t end = seg_page_end(seg);
        for (uint64_t v = seg_page_start(seg); v < end; v += 0x1000) {
            if (page_load_flags(ph, i, v, 0)) continue;
            uint64_t pa = pmm_alloc_frame();
            if (!pa) return 0;
            // 第一遍统一按 RW 映射 (内核需在 WP=1 下拷贝); 权限在第二遍收敛。
            if (paging_map_4k(v, pa, PG_USER | PG_RW | PG_NX | PG_OWNED)) {
                pmm_free_frame(pa);
                return 0;
            }
        }

        // 复制 p_filesz 字节到 p_vaddr
        uint8_t* dst = (uint8_t*)(uintptr_t)seg->p_vaddr;
        const uint8_t* src = (const uint8_t*)elf_data + seg->p_offset;
        for (uint64_t j = 0; j < seg->p_filesz; j++) dst[j] = src[j];

        // BSS 区清零 (p_memsz > p_filesz 的部分)
        for (uint64_t j = seg->p_filesz; j < seg->p_memsz; j++) dst[j] = 0;

        // 新帧已清零; 不清除本段以外的共享页字节, 避免覆盖其他段的数据。
    }

    // 第二遍覆盖所有唯一页, 不设置固定页数上限。只读数据保持 NX。
    for (uint16_t i = 0; i < eh->e_phnum; i++) {
        const elf64_phdr_t* seg = &ph[i];
        if (seg->p_type != PT_LOAD || !seg->p_memsz) continue;
        for (uint64_t v = seg_page_start(seg); v < seg_page_end(seg); v += 0x1000) {
            if (page_load_flags(ph, i, v, 0)) continue;
            uint32_t merged;
            page_load_flags(ph, eh->e_phnum, v, &merged);
            uint64_t flags = PG_PRESENT | PG_USER;
            if (merged & PF_W) flags |= PG_RW;
            if (!(merged & PF_X)) flags |= PG_NX;
            if (paging_set_4k_flags(v, flags) != 0) return 0;
        }
    }

    return eh->e_entry;
}
