// linux_ipc.c - System V IPC 共享内存实现 (B2-T3)
//
// 维护段表 g_shm_segments[], 每段分配 kernel buffer 作为共享存储。
// shmget 分配段, shmat 返回 buffer 指针, shmctl IPC_RMID 回收。
#include "linux_ipc.h"
#include "linux.h"
#include "kheap.h"
#include "syslog.h"
#include <stddef.h>
#include <string.h>

static linux_shm_segment_t g_shm_segments[LINUX_SHM_MAX_SEGMENTS];

static int seg_alloc(void) {
    for (int i = 0; i < LINUX_SHM_MAX_SEGMENTS; i++) {
        if (!g_shm_segments[i].in_use) return i;
    }
    return -1;
}

static linux_shm_segment_t* seg_get(int shmid) {
    if (shmid < 0 || shmid >= LINUX_SHM_MAX_SEGMENTS) return 0;
    if (!g_shm_segments[shmid].in_use) return 0;
    return &g_shm_segments[shmid];
}

int linux_ipc_shmget(int key, int size, int shmflg) {
    (void)shmflg;
    if (size <= 0 || size > LINUX_SHM_MAX_SIZE) return -22;
    if (key != IPC_PRIVATE) {
        for (int i = 0; i < LINUX_SHM_MAX_SEGMENTS; i++) {
            if (g_shm_segments[i].in_use && g_shm_segments[i].key == key) {
                if (shmflg & IPC_EXCL) return -17;
                return i;
            }
        }
    }
    int idx = seg_alloc();
    if (idx < 0) {
        syslog(SYSLOG_WARN, "[ipc] 段表已满");
        return -28;
    }
    void* buf = kmalloc((size_t)size);
    if (!buf) {
        syslog(SYSLOG_ERROR, "[ipc] kmalloc %d 失败", size);
        return -12;
    }
    memset(buf, 0, (size_t)size);
    g_shm_segments[idx].in_use = 1;
    g_shm_segments[idx].key = key;
    g_shm_segments[idx].size = size;
    g_shm_segments[idx].owner_pgid = 0;
    g_shm_segments[idx].buf = buf;
    g_shm_segments[idx].attach_count = 0;
    linux_ctx_t* ctx = linux_ctx_current();
    if (ctx) g_shm_segments[idx].owner_pgid = ctx->pid;
    return idx;
}

void* linux_ipc_shmat(int shmid, const void* addr, int shmflg) {
    (void)addr;
    linux_shm_segment_t* seg = seg_get(shmid);
    if (!seg) return (void*)(uintptr_t)-9;
    if (!(shmflg & SHM_RDONLY)) {
        linux_ctx_t* ctx = linux_ctx_current();
        if (ctx && seg->owner_pgid != 0 && ctx->pid != seg->owner_pgid) {
            syslog(SYSLOG_WARN, "[ipc] 跨族 shmat pid=%d owner=%d",
                   ctx->pid, seg->owner_pgid);
            return (void*)(uintptr_t)-13;
        }
    }
    seg->attach_count++;
    return seg->buf;
}

int linux_ipc_shmdt(const void* addr) {
    for (int i = 0; i < LINUX_SHM_MAX_SEGMENTS; i++) {
        if (g_shm_segments[i].in_use && g_shm_segments[i].buf == addr) {
            if (g_shm_segments[i].attach_count > 0)
                g_shm_segments[i].attach_count--;
            return 0;
        }
    }
    return -22;
}

int linux_ipc_shmctl(int shmid, int cmd, void* buf) {
    linux_shm_segment_t* seg = seg_get(shmid);
    if (!seg) return -9;
    switch (cmd) {
        case IPC_RMID:
            if (seg->buf) kfree(seg->buf);
            seg->in_use = 0;
            seg->buf = 0;
            seg->attach_count = 0;
            return 0;
        case IPC_STAT: {
            if (!buf) return -14;
            int* out = (int*)buf;
            out[0] = seg->key;
            out[1] = seg->size;
            out[2] = seg->attach_count;
            return 0;
        }
        default:
            return -22;
    }
}

int linux_ipc_handled(uint64_t num) {
    switch (num) {
        case 29: case 30: case 31: case 67:
            return 1;
        default:
            return 0;
    }
}

uint64_t linux_ipc_syscall(uint64_t num, uint64_t a1, uint64_t a2, uint64_t a3,
                           uint64_t a4, uint64_t a5, uint64_t a6) {
    (void)a5; (void)a6;
    switch (num) {
        case 29: { // shmget(key, size, shmflg)
            int shmid = linux_ipc_shmget((int)a1, (int)a2, (int)a3);
            return (uint64_t)(int64_t)shmid;
        }
        case 30: { // shmat(shmid, addr, shmflg)
            void* ptr = linux_ipc_shmat((int)a1, (const void*)(uintptr_t)a2, (int)a3);
            return (uint64_t)(uintptr_t)ptr;
        }
        case 31: { // shmctl(shmid, cmd, buf)
            int rc = linux_ipc_shmctl((int)a1, (int)a2, (void*)(uintptr_t)a3);
            return (uint64_t)(int64_t)rc;
        }
        case 67: { // shmdt(addr)
            int rc = linux_ipc_shmdt((const void*)(uintptr_t)a1);
            return (uint64_t)(int64_t)rc;
        }
        default:
            return (uint64_t)-38;
    }
}

void linux_ipc_reset(void) {
    for (int i = 0; i < LINUX_SHM_MAX_SEGMENTS; i++) {
        if (g_shm_segments[i].in_use && g_shm_segments[i].buf)
            kfree(g_shm_segments[i].buf);
    }
    memset(g_shm_segments, 0, sizeof(g_shm_segments));
}

void linux_ipc_cleanup_pid(int pid) {
    for (int i = 0; i < LINUX_SHM_MAX_SEGMENTS; i++) {
        if (g_shm_segments[i].in_use && g_shm_segments[i].owner_pgid == pid) {
            if (g_shm_segments[i].buf) kfree(g_shm_segments[i].buf);
            g_shm_segments[i].in_use = 0;
            g_shm_segments[i].buf = 0;
        }
    }
}