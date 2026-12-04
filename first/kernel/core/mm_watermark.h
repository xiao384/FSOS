// mm_watermark.h - K1-T2 内存水位与 OOM 处置
#ifndef MM_WATERMARK_H
#define MM_WATERMARK_H

#include <stdint.h>

void     mm_watermark_init(uint64_t total_frames);
void     mm_watermark_reload(void);      /* config_init 之后读取 /etc/fsos.conf */
uint64_t mm_watermark_frames(void);
int      mm_watermark_set(uint64_t frames);
int      mm_should_reclaim(void);
uint64_t mm_reclaim(uint64_t budget);
int      mm_oom_handle(uint64_t free_frames);
uint64_t mm_oom_count(void);
uint64_t mm_reclaim_count(void);

#endif // MM_WATERMARK_H