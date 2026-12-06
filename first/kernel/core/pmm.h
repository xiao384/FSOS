// pmm.h - 物理页帧分配器 (4KB 帧, 位图 + 引用计数, 真实低端物理内存)
//
// 帧与内核堆完全分离: pmm_alloc_frame 返回的是真实物理页, 绝不会与 kmalloc
// 的内存重叠, 因此可以安全地以 PG_USER 映射进 ring3 地址空间。
// 使用顺序: pmm_init() -> pmm_set_phys_total(e820 检测值) -> 之后才可分配。
#ifndef PMM_H
#define PMM_H

#include <stdint.h>

// 物理帧分配区 (4KB 页)
#define PMM_PAGE  0x1000ULL

void    pmm_init(void);
// 分配一页物理内存 (4KB 对齐, 内容已清零), 返回物理地址; 0=耗尽/总量未知
uint64_t pmm_alloc_frame(void);
// 释放由 pmm_alloc_frame 返回的页
void     pmm_free_frame(uint64_t pa);
// Shared mappings retain/release the same physical allocation. Invalid physical
// addresses are ignored. More than 254 references permanently pin the frame:
// once the count overflows, releases cannot safely determine the last owner.
void     pmm_retain_frame(uint64_t pa);

// 真实物理内存总量/已用 (e820 检测, 由 kernel_main 设置总量)
// 只有低于该总量的帧会被分配; 未设置 (0) 前 pmm_alloc_frame 一律返回 0。
void     pmm_set_phys_total(uint64_t total);
uint64_t phys_mem_total_bytes(void);   // 真实 RAM 总量 (检测失败回退 256MB)
uint64_t phys_mem_used_bytes(void);    // 内核镜像 + 堆 + 已分配物理帧
uint64_t pmm_allocated_bytes(void);    // 已分配给用户进程的物理帧字节数

uint64_t pmm_total_frames(void);   /* K0-T10: 可分配帧总数 (ceiling) */
uint64_t pmm_free_frames(void);    /* K0-T10: 当前空闲帧数 (ref==0 且非保留窗口) */
uint64_t pmm_pagetable_frames(void);        /* K1-T6: 页表节点占用的帧数 */
uint64_t pmm_alloc_frames_since_boot(void); /* K1-T6: 启动以来交出的帧数 */

#endif // PMM_H
