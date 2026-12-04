// sec_kptr.h - K3-T3 内核指针打码
#ifndef SEC_KPTR_H
#define SEC_KPTR_H

#include <stdint.h>

int      kptr_set_restrict(int level);
int      kptr_restrict(void);
int      kptr_privileged(void);
uint64_t kptr_mask(uint64_t addr);
int      kptr_status(char* out, int cap);

#endif // SEC_KPTR_H