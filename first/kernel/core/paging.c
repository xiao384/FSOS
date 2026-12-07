// paging.c - 虚拟内存 / 页表抽象层实现
//
// 4 级页表: PML4 -> PDPT -> PD -> PT
// 每级 512 项, 每项 8 字节, 页表大小 4KB
// 2MB 大页在 PD 级, 4KB 页在 PT 级
#include <stdint.h>
#include "paging.h"
#include "pmm.h"
#include "cpu.h"
#include "kheap.h"    // kmalloc/kfree
#include "serial.h"
#include "io.h"       // 串口调试

// 页表项: 64 位
// [0] P, [1] R/W, [2] U/S, [6] D, [7] PS, [8] G, [12:51] 物理地址, [63] NX
typedef uint64_t pte_t;

// 当前页表基址 (CR3)
static uint64_t s_cr3 = 0;
#define PAGE_ADDR_MASK 0x000FFFFFFFFFF000ULL

static uint64_t s_table_bytes = 0;
static wx_policy_fn s_wx_policy;

void paging_set_wx_policy(wx_policy_fn fn) { s_wx_policy = fn; }

static uint64_t* alloc_table(void) {
    uintptr_t raw = (uintptr_t)kmalloc(8192);
    if (!raw) return 0;
    uint64_t* p = (uint64_t*)((raw + sizeof(uintptr_t) + 0xFFF) & ~0xFFFULL);
    ((uintptr_t*)p)[-1] = raw;
    for (int i = 0; i < 512; i++) p[i] = 0;
    s_table_bytes += 4096;
    return p;
}

static uint64_t s_owned_released = 0;
static uint64_t s_table_released = 0;

static void free_table_node(uint64_t* table) {
    kfree((void*)((uintptr_t*)table)[-1]);
    s_table_released++;
    if (s_table_bytes >= 4096) s_table_bytes -= 4096;
}

static void free_table(uint64_t* table, int level) {
    for (int i = 0; i < 512; i++) {
        uint64_t e = table[i];
        if ((e & PG_PRESENT) && level < 3 && !(e & PG_PS))
            free_table((uint64_t*)(uintptr_t)(e & PAGE_ADDR_MASK), level + 1);
        else if (level == 3 && (e & PG_OWNED)) {
            // PROT_NONE disables access, but the leaf still owns its frame.
            pmm_free_frame(e & PAGE_ADDR_MASK);
            s_owned_released++;
        }
    }
    free_table_node(table);
}

/* Page-table nodes must be private: replacing a mapping in a child must not
 * overwrite a PDE/PTE still used by the desktop or another process.
 *
 * 4KB 私有用户叶子 (PG_USER|PG_OWNED, 含 PROT_NONE) 必须逐页复制: 克隆结果属于
 * 另一个进程, 共享可写用户页会让子进程看到/改写父进程的内存 (隔离漏洞)。
 * 其余叶子保持共享 —— PG_OWNED 的非用户叶子 (模块窗口) 沿用 retain 语义;
 * 非 PG_OWNED 的叶子是内核堆共享映射 (sysgui 表面缓冲) 或引导期恒等映射, 它们
 * 本来就不属于某个进程, 复制反而会破坏共享语义并凭空消耗大量物理帧。 */
static uint64_t* clone_table(const uint64_t* src, int level) {
    uint64_t* dst = alloc_table();
    if (!dst) return 0;
    for (int i = 0; i < 512; i++) {
        uint64_t e = src[i];
        if ((e & PG_PRESENT) && level < 3 && !(e & PG_PS)) {
            uint64_t* child = clone_table((uint64_t*)(uintptr_t)(e & PAGE_ADDR_MASK), level + 1);
            if (!child) { free_table(dst, level); return 0; }
            e = (e & ~PAGE_ADDR_MASK) | (uint64_t)(uintptr_t)child;
        }
        if (level == 3 && (e & PG_OWNED)) {
            if (e & PG_USER) {
                // 私有用户页: 新帧 + 拷贝内容; 旧帧仍归父地址空间 (不 retain)
                uint64_t nf = pmm_alloc_frame();
                if (!nf) { free_table(dst, level); return 0; }
                const uint8_t* s = (const uint8_t*)(uintptr_t)(e & PAGE_ADDR_MASK);
                uint8_t* d = (uint8_t*)(uintptr_t)nf;
                for (int k = 0; k < 4096; k++) d[k] = s[k];
                e = (e & ~PAGE_ADDR_MASK) | nf;
            } else {
                pmm_retain_frame(e & PAGE_ADDR_MASK);
            }
        }
        dst[i] = e;
    }
    return dst;
}

// 串口调试
static void ser_putc(char c) {
    serial_debug_putc(c);
}
static void ser_puts(const char* s) {
    for (; *s; ++s) ser_putc(*s);
}

void paging_init(void) {
    s_cr3 = cpu_read_cr3();
    ser_puts("paging_init: CR3=0x");
    // 简单 hex 输出
    uint64_t v = s_cr3;
    for (int i = 60; i >= 0; i -= 4) {
        uint64_t d = (v >> i) & 0xF;
        ser_putc(d < 10 ? '0' + (char)d : 'A' + (char)(d - 10));
    }
    ser_puts("\r\n");
}

uint64_t paging_get_cr3(void) {
    s_cr3 = cpu_read_cr3();
    return s_cr3;
}

void paging_switch(uint64_t cr3) {
    s_cr3 = cr3;
    cpu_write_cr3(cr3);
}

uint64_t paging_clone_kernel(void) {
    uint64_t flags = irq_save();
    uint64_t old_cr3 = paging_get_cr3();
    uint64_t* old_pml4 = (uint64_t*)(uintptr_t)(old_cr3 & ~0xFFFULL);
    uint64_t result = (uint64_t)(uintptr_t)clone_table(old_pml4, 0);
    irq_restore(flags);
    return result;
}

// execve/ELF 装载用: 克隆当前页表但只保留内核映射(跳过所有用户叶子),
// 得到不含调用方库映射的干净地址空间。与 paging_clone_kernel (fork 用,
// 复制整个地址空间) 语义不同。用户中间表保留为空壳, map 时按需填充。
static uint64_t* clone_table_no_user(const uint64_t* src, int level) {
    uint64_t* dst = alloc_table();
    if (!dst) return 0;
    for (int i = 0; i < 512; i++) {
        uint64_t e = src[i];
        if (!(e & PG_PRESENT)) { dst[i] = 0; continue; }
        if ((e & PG_USER) && (level == 3 || (e & PG_PS))) { dst[i] = 0; continue; }
        if (level < 3 && !(e & PG_PS)) {
            uint64_t* child = clone_table_no_user(
                (uint64_t*)(uintptr_t)(e & PAGE_ADDR_MASK), level + 1);
            if (!child) { free_table(dst, level); return 0; }
            e = (e & ~PAGE_ADDR_MASK) | (uint64_t)(uintptr_t)child;
        }
        dst[i] = e;
    }
    return dst;
}

uint64_t paging_clone_kernel_space(void) {
    uint64_t flags = irq_save();
    uint64_t* pml4 = (uint64_t*)(uintptr_t)(paging_get_cr3() & ~0xFFFULL);
    uint64_t result = (uint64_t)(uintptr_t)clone_table_no_user(pml4, 0);
    irq_restore(flags);
    return result;
}

void paging_destroy(uint64_t cr3) {
    uint64_t flags = irq_save();
    if (cr3 && cr3 != paging_get_cr3())
        free_table((uint64_t*)(uintptr_t)(cr3 & PAGE_ADDR_MASK), 0);
    irq_restore(flags);
}

// 获取页表项指针, 自动创建中间级页表 (用 kmalloc 分配 4KB)
// level: 要获取哪一级的表, vaddr 对应的索引
static pte_t* walk_pt(uint64_t vaddr, pt_level_t target_level, int create) {
    uint64_t* table = (uint64_t*)(uintptr_t)(paging_get_cr3() & PAGE_ADDR_MASK);
    int shifts[] = {39, 30, 21, 12};  // 各级索引的位移
    /* A failed walk must not leave new tables, split large pages, or relaxed
     * ancestor permissions behind. There are at most three ancestors. */
    pte_t* changed[3];
    pte_t previous[3];
    uint64_t* allocated[3] = {0};
    int count = 0;

    for (int lvl = 0; lvl < (int)target_level; lvl++) {
        int idx = (int)((vaddr >> shifts[lvl]) & 0x1FF);
        pte_t entry = table[idx];
        if (create) {
            changed[count] = &table[idx];
            previous[count++] = entry;
        }
        if (!(entry & PG_PRESENT)) {
            if (!create) return 0;
            // 分配新页表 (4KB, 物理地址 = 虚拟地址, 当前全映射)
            // kmalloc 仅保证 16 字节对齐, 而页表必须 4KB 对齐, 否则写入 CR3
            // 的基址会偏移到错误的内存页 -> 新建中间页表时页故障/错映射。
            // 多分配一页并在块内向上对齐 (与 paging_clone_kernel 一致)。
            uint64_t* p = alloc_table();
            if (!p) goto failed;
            allocated[count - 1] = p;
            uint64_t new_table_va = (uint64_t)(uintptr_t)p;
            // 设置表项: present + rw + user + 物理地址
            table[idx] = new_table_va | PG_PRESENT | PG_RW | PG_USER;
            entry = table[idx];
        }
        if (entry & PG_PS) {
            if (!create || lvl == 0) goto failed;
            uint64_t* child = alloc_table();
            if (!child) goto failed;
            allocated[count - 1] = child;
            uint64_t span = 1ULL << shifts[lvl];
            uint64_t base = (entry & PAGE_ADDR_MASK) & ~(span - 1);
            uint64_t step = span / 512;
            uint64_t leaf_flags = entry & ~PAGE_ADDR_MASK;
            if (lvl == 2) {
                leaf_flags &= ~PG_PS;
                /* Large-page PAT is bit 12; 4KB PAT is bit 7. */
                if (entry & 0x1000) leaf_flags |= 0x80;
            } else if (entry & 0x1000) {
                leaf_flags |= 0x1000;
            }
            for (int j = 0; j < 512; j++) child[j] = (base + j * step) | leaf_flags;
            table[idx] = (uint64_t)(uintptr_t)child | PG_PRESENT | PG_RW | PG_USER;
            entry = table[idx];
        }
        /* UEFI starts with supervisor-only upper levels. A new mapping may
         * need USER/RW ancestors, but unmapping must preserve restrictions
         * that still protect other leaves in the same subtree. */
        if (create) table[idx] |= PG_RW | PG_USER;
        table = (uint64_t*)(uintptr_t)(entry & PAGE_ADDR_MASK);
    }
    int idx = (int)((vaddr >> shifts[(int)target_level]) & 0x1FF);
    return (pte_t*)(uintptr_t)&table[idx];

failed:
    for (int i = count - 1; i >= 0; i--) *changed[i] = previous[i];
    if (count) paging_switch(s_cr3);
    /* Split tables only borrowed the old leaf mappings; rollback must not
     * release any existing physical-frame references through those leaves. */
    for (int i = count - 1; i >= 0; i--)
        if (allocated[i]) free_table_node(allocated[i]);
    return 0;
}

int paging_map_4k(uint64_t vaddr, uint64_t paddr, uint64_t flags) {
    if (vaddr & 0xFFF) return -1;  // 必须 4KB 对齐
    if (paddr & 0xFFF) return -1;
    if (s_wx_policy) {
        int wx = s_wx_policy(vaddr, flags);
        if (wx) return wx;
    }
    uint64_t irq = irq_save();
    pte_t* entry = walk_pt(vaddr, PT_L1, 1);
    if (!entry) { irq_restore(irq); return -1; }
    uint64_t old = *entry;
    *entry = (paddr & ~0xFFFULL) | (flags & ~PG_PROTNONE) | PG_PRESENT;
    paging_switch(s_cr3);  // Also invalidate any former large-page translation.
    if ((old & PG_OWNED) &&
        (old & PAGE_ADDR_MASK) != paddr) { pmm_free_frame(old & PAGE_ADDR_MASK); s_owned_released++; }
    irq_restore(irq);
    return 0;
}

int paging_unmap_4k(uint64_t vaddr) {
    if (vaddr & 0xFFF) return -1;
    uint64_t irq = irq_save();
    pte_t* entry = walk_pt(vaddr, PT_L1, 0);
    if (!entry) { irq_restore(irq); return -1; }
    uint64_t old = *entry;
    *entry = 0;
    paging_switch(s_cr3);
    if (old & PG_OWNED) {
        pmm_free_frame(old & PAGE_ADDR_MASK);
        s_owned_released++;
    }
    irq_restore(irq);
    return 0;
}

int paging_map_2m(uint64_t vaddr, uint64_t paddr, uint64_t flags) {
    if (vaddr & 0x1FFFFF) return -1;  // 必须 2MB 对齐
    if (paddr & 0x1FFFFF) return -1;
    if (s_wx_policy) {
        int wx = s_wx_policy(vaddr, flags);
        if (wx) return wx;
    }
    uint64_t irq = irq_save();        // 与 paging_map_4k 一致: 改页表期间关中断
    pte_t* entry = walk_pt(vaddr, PT_L2, 1);
    if (!entry) { irq_restore(irq); return -1; }
    uint64_t old = *entry;
    *entry = (paddr & ~0xFFFULL) | (flags & ~PG_PROTNONE) | PG_PRESENT | PG_PS;
    paging_switch(s_cr3);
    /* A split large page may already own a PT and private 4KB leaves.
     * Remove the active translation before releasing that displaced tree. */
    if ((old & PG_PRESENT) && !(old & PG_PS))
        free_table((uint64_t*)(uintptr_t)(old & PAGE_ADDR_MASK), 3);
    irq_restore(irq);
    return 0;
}

int64_t paging_query(uint64_t vaddr, uint64_t* flags) {
    uint64_t* table = (uint64_t*)(uintptr_t)(paging_get_cr3() & PAGE_ADDR_MASK);
    int shifts[] = {39, 30, 21, 12};

    uint64_t access = PG_RW | PG_USER;
    uint64_t nx = 0;
    for (int lvl = 0; lvl < 4; lvl++) {
        int idx = (int)((vaddr >> shifts[lvl]) & 0x1FF);
        pte_t entry = table[idx];
        if (!(entry & PG_PRESENT)) return -1;
        /* USER and RW must be allowed at every level; NX at any level
         * forbids execution. Returning only leaf bits overstates access. */
        access &= entry;
        nx |= entry & PG_NX;
        if (lvl == 0 && (entry & PG_PS)) return -1; // No PML4 large pages.
        if (lvl == 3 || (entry & PG_PS)) {
            // 叶子所在层级决定页大小: 1GB / 2MB / 4KB。
            if (flags) *flags = (entry & 0xFFF & ~(PG_RW | PG_USER)) | access | nx;
            uint64_t off = (1ULL << shifts[lvl]) - 1;  // 该级页大小 - 1
            uint64_t paddr = (entry & PAGE_ADDR_MASK) & ~off;
            paddr += vaddr & off;
            return (int64_t)paddr;
        }
        table = (uint64_t*)(uintptr_t)(entry & PAGE_ADDR_MASK);
    }
    return -1;
}

// ============================================================
// 复制当前整个地址空间 (内核映射 + 所有用户页) —— 供 fork 使用 (阶段3)
// 返回新 PML4 物理地址 (CR3), 0 = 失败。
// 私有 4KB 用户页 (PG_OWNED) 已由 clone_table 逐页复制到新帧, 因此没有页数上限
// —— 旧实现用 1024 页 (4MB) 的静态表暂存, 更大的地址空间会静默 fork 失败。
// 非 PG_OWNED 的用户叶子 (sysgui 共享表面 / 引导期恒等映射) 与 2MB 大页按设计
// 保持共享: 它们不是进程私有帧, 复制会破坏共享语义, 且每次 fork 白耗数 MB 帧。
// 失败回滚: clone_table 出错时已用 free_table 释放本表及其子表所持有的帧。
// ============================================================
uint64_t paging_clone_full(void) {
    uint64_t dst = paging_clone_kernel();
    if (!dst) return 0;
    return dst;
}


void paging_release_reset_stats(void) {
    s_owned_released = 0;
    s_table_released = 0;
}

void paging_release_stats(uint64_t* owned_pages, uint64_t* tables) {
    if (owned_pages) *owned_pages = s_owned_released;
    if (tables) *tables = s_table_released;
}

uint64_t paging_table_bytes(void) { return s_table_bytes; }
uint64_t paging_user_bytes(uint64_t pml4_phys) {
    uint64_t total = 0;
    if (!pml4_phys) return 0;
    const uint64_t* pml4 = (const uint64_t*)(uintptr_t)pml4_phys;
    for (int i4 = 0; i4 < 512; i4++) {
        uint64_t e4 = pml4[i4];
        if (!(e4 & PG_PRESENT)) continue;
        const uint64_t* pdpt = (const uint64_t*)(uintptr_t)(e4 & PAGE_ADDR_MASK);
        for (int i3 = 0; i3 < 512; i3++) {
            uint64_t e3 = pdpt[i3];
            if (!(e3 & PG_PRESENT)) continue;
            if (e3 & PG_PS) {
                if (e3 & PG_USER) total += 1ULL << 30;
                continue;
            }
            const uint64_t* pd = (const uint64_t*)(uintptr_t)(e3 & PAGE_ADDR_MASK);
            for (int i2 = 0; i2 < 512; i2++) {
                uint64_t e2 = pd[i2];
                if (!(e2 & PG_PRESENT)) continue;
                if (e2 & PG_PS) {
                    if (e2 & PG_USER) total += 1ULL << 21;
                    continue;
                }
                const uint64_t* pt = (const uint64_t*)(uintptr_t)(e2 & PAGE_ADDR_MASK);
                for (int i1 = 0; i1 < 512; i1++) {
                    uint64_t e1 = pt[i1];
                    if ((e1 & PG_USER) && (e1 & (PG_PRESENT | PG_PROTNONE)))
                        total += 4096;
                }
            }
        }
    }
    return total;
}
int paging_set_4k_flags(uint64_t vaddr, uint64_t flags) {
    if (vaddr & 0xFFFULL) return -1;
    // Permission changes enforce the same policy as new mappings, before
    // allocating split tables or relaxing any ancestor permissions.
    if (s_wx_policy) {
        int wx = s_wx_policy(vaddr, flags);
        if (wx) return wx;
    }
    uint64_t irq = irq_save();
    /* A non-creating walk can find an inaccessible resident 4KB leaf. Only
     * existing large pages need the creating walk to split their mapping. */
    pte_t* existing = walk_pt(vaddr, PT_L1, 0);
    if (existing ? !(*existing & (PG_PRESENT | PG_PROTNONE)) :
                   paging_query(vaddr, 0) < 0) {
        irq_restore(irq);
        return -1;
    }
    pte_t* entry = walk_pt(vaddr, PT_L1, 1);   /* 必要时拆分 2MB 大页 */
    if (!entry) {
        irq_restore(irq);
        return -1;
    }
    uint64_t old = *entry;
    uint64_t addr = old & PAGE_ADDR_MASK;
    if (!(old & (PG_PRESENT | PG_PROTNONE))) {
        irq_restore(irq);
        return -1;
    }
    uint64_t protection = flags & (PG_PRESENT | PG_RW | PG_USER | PG_NX);
    if (!(protection & PG_PRESENT)) {
        // Keep private-user classification for fork even when flags == 0.
        // The software marker also distinguishes physical page zero from
        // an empty PTE and makes repeated PROT_NONE/restore well-defined.
        protection |= PG_PROTNONE | (old & PG_USER);
    }
    *entry = addr | (old & PG_OWNED) | protection;
    paging_switch(s_cr3);
    irq_restore(irq);
    return 0;
}
