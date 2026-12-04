// uaccess.h - 用户态指针校验 / 安全拷贝 (内核与 ring3 的边界)
//
// 凡接受用户态指针的系统调用都必须先经这里校验: ring3 传进来的野指针
// 绝不能让内核直接解引用 (未启用 SMAP, 校验是唯一防线)。
//
// 校验规则 (区间 [ptr, ptr+len)):
//   1) 必须完全落在 [USER_SPACE_START, USER_SPACE_END) 内, 且 ptr+len 不回绕;
//   2) 区间覆盖的每一页在当前页表中 present 且带 PG_USER;
//   3) 写入用户空间还要求每页带 PG_RW (包括 copy_to_user)。
//
// 局限 (诚实说明, 不要当成完整沙箱):
//   * 本模块检查数据读写权限，不验证指令执行权限 (NX)。CR0.WP 未置位时
//     也必须在写入前执行 uaccess_write_ok，不能只依赖硬件页故障。
//   * 校验与随后的访问之间存在理论 TOCTOU 窗口; 本内核为单核, syscall 期间
//     中断被 SFMASK 关闭, 用户态无法并发改页表, 故当前不构成实际问题。
//   * MinGW(LLP64) 下 unsigned long 是 32 位, 长度上限 4GB-1; 内核内所有调用方
//     的长度都远小于此, 内部一律按 64 位计算。
#ifndef UACCESS_H
#define UACCESS_H

#include <stdint.h>

// 校验用户区间 [ptr, ptr+len) 可访问: 1=可访问, 0=非法 (越界/回绕/未映射/非用户页)
int uaccess_ok(const void* ptr, unsigned long len);

// 校验输出区间可写: 所有页均须具备有效 PG_PRESENT | PG_USER | PG_RW。
int uaccess_write_ok(const void* ptr, unsigned long len);

// 从用户态拷入内核 (dst 为内核地址): 0=成功, -1=指针非法 (此时一个字节都不写)
int copy_from_user(void* dst, const void* user_src, unsigned long len);

// 从内核拷到用户态: 0=成功, -1=指针非法 (此时一个字节都不写)
int copy_to_user(void* user_dst, const void* src, unsigned long len);

// 量取用户字符串长度 (不含结尾 NUL), 最多走 max 字节:
//   成功返回 0..max-1; 非法指针 / 走出用户空间 / max 内没有 NUL 一律返回 -1。
// 按页校验 (跨页才查页表), 绝不越过 max 或用户空间上界, 也不会读越 NUL。
long strnlen_user(const char* user_s, unsigned long max);

#endif // UACCESS_H
