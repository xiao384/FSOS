// diag_dump_read.h - K4-T1 panic 转储读回（serial-only）
#ifndef DIAG_DUMP_READ_H
#define DIAG_DUMP_READ_H

#include "diag_dump.h"

int  dump_scan(void);
int  dump_read_latest(crash_dump_t* out, int cap);
int  dump_is_corrupt(void);

#endif // DIAG_DUMP_READ_H