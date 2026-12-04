// linux_ipc.h - System V IPC 共享内存 (B2-T3)
//
// Chrome browser/renderer 经 shmget+shmat 共享内存区域。
// 本模块维护段表 g_shm_segments[], 每段含 kernel buffer 作为共享存储。
#ifndef LINUX_IPC_H
#define LINUX_IPC_H

#include <stdint.h>

#define LINUX_SHM_MAX_SEGMENTS  32
#define LINUX_SHM_MAX_SIZE      (4 * 1024 * 1024)

#define IPC_PRIVATE   0
#define IPC_RMID      0
#define IPC_STAT      2
#define SHM_RDONLY    0x1000

#define IPC_CREAT     0x0200
#define IPC_EXCL      0x0400

typedef struct {
    int      in_use;
    int      key;
    int      size;
    int      owner_pgid;
    void*    buf;
    int      attach_count;
} linux_shm_segment_t;

int    linux_ipc_shmget(int key, int size, int shmflg);
void*  linux_ipc_shmat(int shmid, const void* addr, int shmflg);
int    linux_ipc_shmdt(const void* addr);
int    linux_ipc_shmctl(int shmid, int cmd, void* buf);

int    linux_ipc_handled(uint64_t num);
uint64_t linux_ipc_syscall(uint64_t num, uint64_t a1, uint64_t a2,
                           uint64_t a3, uint64_t a4, uint64_t a5, uint64_t a6);

void   linux_ipc_reset(void);
void   linux_ipc_cleanup_pid(int pid);

#endif // LINUX_IPC_H