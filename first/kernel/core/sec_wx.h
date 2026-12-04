// sec_wx.h - K3-T2 内核页表层 W^X 策略
#ifndef SEC_WX_H
#define SEC_WX_H

#include <stdint.h>

int wx_init(int enable);
int wx_check(uint64_t vaddr, uint64_t flags);
int wx_enabled(void);
int wx_status(char* out, int cap);

#endif // SEC_WX_H