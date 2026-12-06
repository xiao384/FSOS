// linux_elf_loader.c - ELF 分段流式装载器实现 (chrome_browser_complete T1.2)
//
// 分段映射 + 64KB 窗口流式写; freestanding 约束下手写内存拷贝 (不依赖 libc)。
#include "linux_elf_loader.h"
#include "paging.h"
#include "pmm.h"
#include "kheap.h"
#include "serial.h"

/* 解析失败诊断: ssh/busybox 等真实 ELF 被拒时, 串口打印具体拒绝原因
 * (用户报告只见到折叠后的 -ENOEXEC, 无法定位是哪个校验分支)。 */
#define ELFDBG(s) serial_debug_puts("[elf] reject: " s "\r\n")

#define LINUX_ELF_WIN 65536
#define ELF_PT_LOAD   1
#define ELF_PT_DYNAMIC 2
#define ELF_PT_INTERP 3
#define ELF_PT_TLS    7
#define ELF_ET_DYN    3
#define ELF_ET_EXEC   2
#define ELF_EM_X86_64 62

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
} elf64_ehdr_t;

typedef struct {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} elf64_phdr_t;

// S1.7: 存储实现始终是真实 memcpy（生产/测试同路径）。
// 测试环境仅提供 vaddr -> 宿主可写指针的地址翻译（LINUX_ELF_HOST），不替换实现。
static void elf_memcpy(void* d, const void* s, uint64_t n) {
    uint8_t* dd = (uint8_t*)d; const uint8_t* ss = (const uint8_t*)s;
    for (uint64_t i = 0; i < n; i++) dd[i] = ss[i];
}
static void elf_memset(void* d, uint64_t n) {
    uint8_t* dd = (uint8_t*)d;
    for (uint64_t i = 0; i < n; i++) dd[i] = 0;
}
#ifdef LINUX_ELF_HOST
extern void* elf_host_ptr(uint64_t vaddr);
#define ELF_STORE(v, s, n) elf_memcpy(elf_host_ptr((v)), (s), (n))
#define ELF_ZERO(v, n)     elf_memset(elf_host_ptr((v)), (n))
#else
#define ELF_STORE(v, s, n) elf_memcpy((void*)(uintptr_t)(v), (s), (n))
#define ELF_ZERO(v, n)     elf_memset((void*)(uintptr_t)(v), (n))
#endif

int linux_elf_parse(linux_blob_t* b, linux_elf_info_t* out) {
    if (!b || !out) return -22;
    elf64_ehdr_t eh;
    if (linux_blob_read(b, 0, &eh, (int)sizeof(eh)) != (int)sizeof(eh)) return -5;
    if (eh.e_ident[0] != 0x7F || eh.e_ident[1] != 'E' ||
        eh.e_ident[2] != 'L' || eh.e_ident[3] != 'F') { ELFDBG("magic"); return -8; }
    if (eh.e_ident[4] != 2) { ELFDBG("class"); return -8; }        // ELFCLASS64
    if (eh.e_machine != ELF_EM_X86_64) { ELFDBG("machine"); return -8; }
    if (eh.e_type != ELF_ET_DYN && eh.e_type != ELF_ET_EXEC) { ELFDBG("etype"); return -8; }
    if (eh.e_phentsize < sizeof(elf64_phdr_t)) { ELFDBG("phentsize"); return -8; }

    out->entry = eh.e_entry;
    out->phnum = eh.e_phnum;
    out->phoff = eh.e_phoff;
    out->phentsize = eh.e_phentsize;
out->interp_path_off = 0;
    out->tls_size = 0;
    out->tls_memsz = 0;
    out->tls_vaddr = 0;
    out->tls_align = 0;
    out->tls_offset = 0;
    out->phdr_vaddr = 0;
    out->dyn_vaddr = 0;
    out->dyn_off = 0;
    out->dyn_size = 0;

    for (uint16_t i = 0; i < eh.e_phnum; i++) {
        elf64_phdr_t ph;
        uint64_t off = eh.e_phoff + (uint64_t)i * eh.e_phentsize;
        if (linux_blob_read(b, off, &ph, (int)sizeof(ph)) != (int)sizeof(ph)) { ELFDBG("phdr read"); return -5; }
        if (ph.p_type == ELF_PT_INTERP) out->interp_path_off = ph.p_offset;
        else if (ph.p_type == ELF_PT_TLS) {
            out->tls_size  = ph.p_filesz;
            out->tls_memsz = ph.p_memsz;
            out->tls_vaddr = ph.p_vaddr;
            out->tls_align = ph.p_align;
            out->tls_offset = ph.p_offset;
        } else if (ph.p_type == ELF_PT_DYNAMIC) {
            // S1.1: 记录动态段, 供 ld 生产路径填充 dyn_vaddr/symtab/strtab
            out->dyn_vaddr = ph.p_vaddr;
            out->dyn_off = ph.p_offset;
            out->dyn_size = ph.p_memsz;
        } else if (ph.p_type == ELF_PT_LOAD && ph.p_offset == 0 && out->phdr_vaddr == 0) {
            out->phdr_vaddr = ph.p_vaddr;
        }
    }
    return 0;
}


int linux_elf_needs_libraries(linux_blob_t* b, const linux_elf_info_t* info) {
    if (!b || !info) return -22;
    if (!info->dyn_size) return 0;
    for (uint64_t off=0; off+16<=info->dyn_size; off+=16) {
        uint64_t entry[2];
        if (info->dyn_off+off<info->dyn_off ||
            linux_blob_read(b,info->dyn_off+off,entry,16)!=16) return -8;
        if (entry[0]==0) return 0;
        if (entry[0]==1) return 1;
    }
    return -8;
}

// W^X: Linux ELF 段先统一按 RW|NX 映射 (内核在 CR0.WP=1 下可写),
// 拷贝完成后对可执行段去掉 NX (允许取指)。与 elf.c 的两遍加载同构。
static int elf_map_one(linux_blob_t* b, const elf64_phdr_t* ph, uint64_t base, uint8_t* win) {
    uint64_t vstart = (base + ph->p_vaddr) & ~0xFFFULL;
    uint64_t vend = (base + ph->p_vaddr + ph->p_memsz + 0xFFF) & ~0xFFFULL;
    for (uint64_t v = vstart; v < vend; v += 0x1000) {
        uint64_t pa = pmm_alloc_frame();
        if (!pa) return -12;
        if (paging_map_4k(v, pa, PG_USER | PG_RW | PG_OWNED | PG_NX)) {
            pmm_free_frame(pa); return -6;
        }
    }
    uint64_t done = 0;
    while (done < ph->p_filesz) {
        int chunk = (int)(ph->p_filesz - done);
        if (chunk > LINUX_ELF_WIN) chunk = LINUX_ELF_WIN;
        if (linux_blob_read(b, ph->p_offset + done, win, chunk) != chunk) return -5;
        ELF_STORE(base + ph->p_vaddr + done, win, chunk);
        done += (uint64_t)chunk;
    }
    if (ph->p_memsz > ph->p_filesz)
        ELF_ZERO(base + ph->p_vaddr + ph->p_filesz, ph->p_memsz - ph->p_filesz);

    // 第二遍: 可执行段 (PF_X=1) 去掉 NX, 让 CPU 能取指。同 pa 重映射不释放帧。
    if (ph->p_flags & 1) {
        for (uint64_t v = vstart; v < vend; v += 0x1000) {
            uint64_t flags = 0;
            int64_t pa = paging_query(v, &flags);
            // W^X: 代码页必须"可执行且不可写" —— 清 RW 且清 NX。
            // 只清 NX 保留 RW 会被 wx_check 拒绝 (-13), 导致取指仍 #PF。
            if (pa > 0) paging_map_4k(v, (uint64_t)pa, PG_USER | PG_OWNED);
        }
    }
    return 0;
}

int linux_elf_map_segments(linux_blob_t* b, const linux_elf_info_t* info,
                           uint64_t base, uint64_t* out_entry) {
    if (!b || !info) return -22;
    uint8_t* win = (uint8_t*)kmalloc(LINUX_ELF_WIN);
    if (!win) return -12;
    int rc = 0;
    for (uint16_t i = 0; i < info->phnum; i++) {
        elf64_phdr_t ph;
        uint64_t off = info->phoff + (uint64_t)i * info->phentsize;
        if (linux_blob_read(b, off, &ph, (int)sizeof(ph)) != (int)sizeof(ph)) { rc = -5; break; }
        if (ph.p_type != ELF_PT_LOAD) continue;
        rc = elf_map_one(b, &ph, base, win);
        if (rc) break;
    }
    kfree(win);
    if (rc == 0 && out_entry) *out_entry = base + info->entry;
    return rc;
}
