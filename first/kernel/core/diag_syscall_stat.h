#ifndef DIAG_SYSCALL_STAT_H
#define DIAG_SYSCALL_STAT_H

#include <stdint.h>

/* kernel_completion K0-T6: syscall 画像。
 * 512 桶 × 16B ≈8KB 静态 + overflow 桶; 分发层唯一出口记账。 */

#define SYSCALL_BUCKET_COUNT 512
#define SYSCALL_ENOSYS_VALUE ((int64_t)-38)

void syscall_stat_note(uint32_t nr, int64_t ret);
int  syscall_stat_export(char* buf, int cap);
int  syscall_unimplemented_count(void);
int  syscall_stat_overflow_calls(void);

#endif