// paging.h - 虚拟内存 / 页表抽象层
//
// 阶段 1: 提供页表操作 API, 为阶段 2 (进程) 的独立地址空间做准备。
// 当前页表由 loader.asm 静态构建 (4 级页表, 2MB 大页), 本模块在内核启动后
// 提供动态映射 / 查询 / 地址空间创建与切换能力。
#ifndef PAGING_H
#define PAGING_H

#include <stdint.h>

// 页表项标志位
#define PG_PRESENT  0x001
#define PG_RW       0x002
#define PG_USER     0x004
#define PG_PS       0x080   // 大页 (2MB, PD 级)
#define PG_OWNED    0x200   // Software bit: 4KB leaf owns a PMM reference.
#define PG_PROTNONE 0x400   // Software bit: resident 4KB leaf with access disabled.
#define PG_NX      (1ULL << 63)

// 内存区域划分 (与三条引导路径 loader.asm / iso_boot.asm / uefi/main.c 的页表一致):
//   0x00000000 - 0x1FFFFFFF (0-512MB)    : supervisor, 0x83 (内核代码/堆/栈)
//   0x20000000 - 0x3FFFFFFF (512MB-1GB)  : user,       0x87 (ring3 用户代码区, 唯一带 US 的段)
//   0x40000000 - 0xBFFFFFFF (1GB-3GB)    : supervisor, 0x83 (解释器模块窗口)
//   0xC0000000 - 0xFFFFFFFF (3GB-4GB)    : supervisor, 0x83 (设备/MMIO, 如 VBE LFB)
// 注意: USER_SPACE_* 是"内核认可的合法用户虚拟地址范围", 比硬件上真正带 US 位的
// 512MB-1GB 更宽 —— 用户页由 paging_map_4k 在该范围内按需建立并显式设置 US 位,
// 未映射处访问会得到 #PF。不要把本注释误读为"512MB-3GB 都已在页表里标为 user"。
#define KERNEL_SPACE_END   0x20000000ULL   // 512MB
#define USER_SPACE_START   0x20000000ULL   // 512MB
#define USER_SPACE_END     0xC0000000ULL   // 3GB
#define USER_STACK_TOP     0x20010000ULL   // 用户栈顶 (512MB+64KB)
#define USER_CODE_BASE     0x20020000ULL   // 用户代码加载地址 (512MB+128KB)
// 用户堆 (SYS_BRK): 位于代码/栈之上, 供用户态 libc 的 malloc 使用 (上限 16MB)
#define USER_HEAP_BASE     0x22000000ULL   // 512MB+32MB
#define USER_HEAP_END      0x23000000ULL   // 512MB+48MB
// ring3 图形服务器共享表面映射区 (Phase 2, sysgui): 每个窗口槽位间隔 128KB
#define USER_SURFACE_BASE  0x24000000ULL   // 512MB+64MB
#define USER_SURFACE_STEP  0x20000ULL

// 4 级页表层级
typedef enum {
    PT_L4 = 0,   // PML4
    PT_L3 = 1,   // PDPT
    PT_L2 = 2,   // PD (2MB 大页在此级)
    PT_L1 = 3,   // PT (4KB 页在此级)
} pt_level_t;

// 初始化: 读取当前 CR3, 记算页表布局
void paging_init(void);

// 获取当前 CR3 (页表基址)
uint64_t paging_get_cr3(void);

// 切换地址空间 (加载新 CR3)
void paging_switch(uint64_t cr3);

// 克隆当前页表 (内核映射 + 用户页): 所有页表节点独立; 私有 4KB 用户页
// (PG_OWNED) 复制到新帧 —— 父子进程不共享可写用户内存; 内核堆共享映射
// (非 PG_OWNED) 与 2MB 大页仍共享。
// 返回新 PML4 物理地址 (CR3 值), 0=失败
uint64_t paging_clone_kernel(void);
// execve/ELF 装载用: 克隆当前页表但跳过用户映射, 得到干净内核地址空间。
uint64_t paging_clone_kernel_space(void);
// fork 用: 复制当前整个地址空间 (内核映射 + 全部私有用户页); 返回新 CR3, 0=失败
uint64_t paging_clone_full(void);
// Release a cloned (inactive) address space and its owned leaf references.
void paging_destroy(uint64_t cr3);
int paging_unmap_4k(uint64_t vaddr);

// 映射一个 4KB 页: vaddr -> paddr, flags 为 PG_* 组合
// 自动创建中间页表 (PML4/PDPT/PD), 使用内核堆分配
int paging_map_4k(uint64_t vaddr, uint64_t paddr, uint64_t flags);

// 映射一个 2MB 大页: vaddr -> paddr, flags 为 PG_* 组合
int paging_map_2m(uint64_t vaddr, uint64_t paddr, uint64_t flags);

// 查询虚拟地址的映射: 返回物理地址, 未映射返回 -1。
// *flags 保留叶子低 12 位, USER/RW 为逐级权限交集, NX 为逐级权限并集。
int64_t paging_query(uint64_t vaddr, uint64_t* flags);

// 判断地址是否在用户空间
static inline int paging_is_user(uint64_t vaddr) {
    return vaddr >= USER_SPACE_START && vaddr < USER_SPACE_END;
}

// 判断地址是否在内核空间
static inline int paging_is_kernel(uint64_t vaddr) {
    return vaddr < KERNEL_SPACE_END;
}

#endif // PAGING_H

/* K0-T8 (KRN-MEM-01): 只读释放计数, 不改变映射语义。 */
void paging_release_reset_stats(void);
void paging_release_stats(uint64_t* owned_pages, uint64_t* tables);

uint64_t paging_table_bytes(void);   /* K0-T10: 当前存活页表节点字节数 */
uint64_t paging_user_bytes(uint64_t pml4_phys);  /* K1-T2: 用户页 RSS 近似 */
int paging_set_4k_flags(uint64_t vaddr, uint64_t flags);  /* K1-T3: 改已有 4KB 页属性 */
/* K3-T2: W^X 策略注入点。paging 不反向 include sec_wx; NULL = 直接放行。 */
typedef int (*wx_policy_fn)(uint64_t vaddr, uint64_t flags);
void paging_set_wx_policy(wx_policy_fn fn);
