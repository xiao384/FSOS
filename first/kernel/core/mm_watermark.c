// mm_watermark.c - K1-T2 内存水位与 OOM 处置
//
// 水位默认取总帧数的 5%；OOM 只终止"最大 RSS、pid!=0、is_user=1"的进程。
// 当前内核没有页缓存/交换，mm_reclaim() 明确返回 0，不伪造回收量。
#include "mm_watermark.h"
#include "config.h"
#include "pmm.h"
#include "sched.h"
#include "syslog.h"

#define MM_DEFAULT_DIVISOR 20
#define MM_KILL_STREAK_MAX 3

static uint64_t g_total_frames;
static uint64_t g_watermark;
static uint64_t g_oom_count;
static uint64_t g_reclaim_count;
static int      g_last_killed;
static int      g_same_kill_streak;
static int      g_nokill_logged;

void mm_watermark_init(uint64_t total_frames) {
    g_total_frames = total_frames;
    g_watermark = total_frames / MM_DEFAULT_DIVISOR;
    g_oom_count = 0;
    g_reclaim_count = 0;
    g_last_killed = -1;
    g_same_kill_streak = 0;
    g_nokill_logged = 0;
}

void mm_watermark_reload(void) {
    int want = config_get_int("mem_watermark_frames", 0);
    if (want <= 0 || (uint64_t)want >= g_total_frames) {
        if (want != 0) syslog(SYSLOG_WARN, "[degrade] feature=memwater reason=invalid");
        g_watermark = g_total_frames / MM_DEFAULT_DIVISOR;
        return;
    }
    g_watermark = (uint64_t)want;
}

uint64_t mm_watermark_frames(void) { return g_watermark; }

int mm_watermark_set(uint64_t frames) {
    if (frames >= g_total_frames) return -22;   /* -EINVAL */
    g_watermark = frames;
    return 0;
}

int mm_should_reclaim(void) {
    if (!g_watermark) return 0;
    return pmm_free_frames() < g_watermark;
}

uint64_t mm_reclaim(uint64_t budget) {
    (void)budget;
    g_reclaim_count++;
    return 0;   /* 无页缓存/交换: 明确返回 0, 不伪造回收量 */
}

uint64_t mm_oom_count(void) { return g_oom_count; }
uint64_t mm_reclaim_count(void) { return g_reclaim_count; }

int mm_oom_handle(uint64_t free_frames) {
    int pid = -1;
    uint64_t rss = 0;

    if (!sched_oom_select(&pid, &rss)) {
        g_oom_count++;
        if (!g_nokill_logged) {
            g_nokill_logged = 1;
            syslog(SYSLOG_SECURITY, "[oom] nokill");
        }
        return 0;
    }
    if (pid == g_last_killed) {
        if (++g_same_kill_streak >= MM_KILL_STREAK_MAX) {
            g_oom_count++;
            if (!g_nokill_logged) {
                g_nokill_logged = 1;
                syslog(SYSLOG_SECURITY, "[oom] nokill streak");
            }
            return 0;
        }
    } else {
        g_last_killed = pid;
        g_same_kill_streak = 1;
    }
    if (!sched_terminate(pid)) {
        g_oom_count++;
        if (!g_nokill_logged) {
            g_nokill_logged = 1;
            syslog(SYSLOG_SECURITY, "[oom] nokill");
        }
        return 0;
    }
    g_oom_count++;
    syslog(SYSLOG_SECURITY, "[oom] frames=%u water=%u killed=%d rss_kb=%u",
           (unsigned)free_frames, (unsigned)g_watermark, pid,
           (unsigned)(rss / 1024));
    return 1;
}