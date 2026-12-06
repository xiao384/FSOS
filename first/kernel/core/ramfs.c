// ramfs.c - 内存文件系统实现 (阶段 4)
#include "ramfs.h"
#include "kheap.h"
#include "sched.h"      // sched_current_pid / sched_is_dead (fd 表按进程归属)
#include <stdint.h>
#include <stddef.h>

typedef struct {
    char    name[RAMFS_MAX_NAME];
    uint8_t data[RAMFS_FILE_SIZE];
    int     size;
    int     in_use;
} ramfs_file_t;

typedef struct {
    int file_idx;   // 指向 g_files 的索引, -1=空闲
    int pos;        // 当前读写位置
} ramfs_fd_t;

// 每个进程一张 fd 表 (按 pid 归属): 旧实现只有一张全局表, 两个进程会互相
// 关闭/复用对方的 fd。最后一个 fd 关闭时释放槽位; 已终止拥有者的槽位也可回收。
typedef struct {
    int        used;
    int        pid;
    ramfs_fd_t fd[RAMFS_MAX_FDS];
} ramfs_fdtab_t;

static ramfs_file_t  g_files[RAMFS_MAX_FILES];
static ramfs_fdtab_t g_fdtabs[RAMFS_MAX_OWNERS];
static int           g_inited = 0;

// 取当前进程的 fd 表: create=1 时按需分配槽位, 失败返回 0
static ramfs_fdtab_t* fdtab_cur(int create) {
    int pid = sched_current_pid();
    ramfs_fdtab_t* slot = 0;
    for (int i = 0; i < RAMFS_MAX_OWNERS; i++) {
        if (g_fdtabs[i].used && g_fdtabs[i].pid == pid) return &g_fdtabs[i];
        // 空闲槽, 或拥有者已退出 (sched_is_dead 对未知 pid 也返回 1)
        if (!slot && (!g_fdtabs[i].used || sched_is_dead(g_fdtabs[i].pid)))
            slot = &g_fdtabs[i];
    }
    if (!create || !slot) return 0;
    slot->used = 1;
    slot->pid = pid;
    for (int k = 0; k < RAMFS_MAX_FDS; k++) slot->fd[k].file_idx = -1;
    return slot;
}

// 按 fd 取当前进程的 fd 项 (不存在/不属于本进程 -> 0)
static ramfs_fd_t* fd_get(int fd) {
    int idx = fd - RAMFS_FD_BASE;
    if (idx < 0 || idx >= RAMFS_MAX_FDS) return 0;
    ramfs_fdtab_t* t = fdtab_cur(0);
    if (!t || t->fd[idx].file_idx < 0) return 0;
    return &t->fd[idx];
}

// 定长文件名比较: 遇首个不同字节立即返回, 遇共同的 NUL 才判相等;
// 32 字节内都没有 NUL 视为不等。绝不越过任一字符串的 NUL 继续读
// (调用方现在传入的是内核侧缓冲, 见 syscall.c SYS_OPEN/SYS_SPAWN)。
static int str_eq(const char* a, const char* b) {
    int i;
    for (i = 0; i < RAMFS_MAX_NAME; i++) {
        if (a[i] != b[i]) return 0;
        if (a[i] == 0) return 1;
    }
    return 0;
}
// 拷贝文件名: 始终 NUL 结尾; src 超长则截断到 RAMFS_MAX_NAME-1 字节
static void str_copy(char* dst, const char* src) {
    int i = 0;
    for (; i < RAMFS_MAX_NAME - 1 && src[i]; i++) dst[i] = src[i];
    dst[i] = 0;
    dst[RAMFS_MAX_NAME - 1] = 0;   // 双保险: 目标末字节恒为 NUL
}

void ramfs_init(void) {
    if (g_inited) return;
    g_inited = 1;

    for (int i = 0; i < RAMFS_MAX_FILES; i++) g_files[i].in_use = 0;
    for (int i = 0; i < RAMFS_MAX_OWNERS; i++) {
        g_fdtabs[i].used = 0;
        g_fdtabs[i].pid = -1;
        for (int k = 0; k < RAMFS_MAX_FDS; k++) g_fdtabs[i].fd[k].file_idx = -1;
    }

    // 预置测试文件
    // hello.txt
    {
        ramfs_file_t* f = &g_files[0];
        str_copy(f->name, "hello.txt");
        const char* msg = "Hello from ramfs!\n";
        int i; for (i = 0; msg[i]; i++) f->data[i] = (uint8_t)msg[i];
        f->size = i;
        f->in_use = 1;
    }
    // version.txt
    {
        ramfs_file_t* f = &g_files[1];
        str_copy(f->name, "version.txt");
        const char* msg = "FSOS v0.2 stage 4\n";
        int i; for (i = 0; msg[i]; i++) f->data[i] = (uint8_t)msg[i];
        f->size = i;
        f->in_use = 1;
    }
}

int ramfs_open(const char* name) {
    if (!g_inited) return -1;
    // 查找文件
    int fi = -1;
    for (int i = 0; i < RAMFS_MAX_FILES; i++) {
        if (g_files[i].in_use && str_eq(g_files[i].name, name)) { fi = i; break; }
    }
    if (fi < 0) return -1;
    // 在本进程的 fd 表里分配 fd
    ramfs_fdtab_t* t = fdtab_cur(1);
    if (!t) return -2;                      // fd 表槽位耗尽 (同时打开的进程过多)
    for (int i = 0; i < RAMFS_MAX_FDS; i++) {
        if (t->fd[i].file_idx < 0) {
            t->fd[i].file_idx = fi;
            t->fd[i].pos = 0;
            return RAMFS_FD_BASE + i;
        }
    }
    return -2;
}

int ramfs_read(int fd, void* buf, int len) {
    if (!g_inited) return -1;
    ramfs_fd_t* e = fd_get(fd);
    if (!e) return -1;

    ramfs_file_t* f = &g_files[e->file_idx];
    int avail = f->size - e->pos;
    if (avail <= 0) return 0;
    if (len > avail) len = avail;
    uint8_t* dst = (uint8_t*)buf;
    for (int i = 0; i < len; i++) dst[i] = f->data[e->pos + i];
    e->pos += len;
    return len;
}

// 注意: 当前【没有任何系统调用会走到这里】—— SYS_WRITE 是写串口, 不是写文件
// (syscall.c: SYS_WRITE -> ser_putc)。函数保留供内核侧/将来的写系统调用使用,
// 一旦接入写系统调用, 请同时更新 ramfs.h 与 syscall.h 的注释。
int ramfs_write(int fd, const void* buf, int len) {
    if (!g_inited) return -1;
    ramfs_fd_t* e = fd_get(fd);
    if (!e) return -1;

    ramfs_file_t* f = &g_files[e->file_idx];
    int avail = RAMFS_FILE_SIZE - e->pos;
    if (avail <= 0) return 0;
    if (len > avail) len = avail;
    const uint8_t* src = (const uint8_t*)buf;
    for (int i = 0; i < len; i++) f->data[e->pos + i] = src[i];
    e->pos += len;
    if (e->pos > f->size) f->size = e->pos;
    return len;
}

int ramfs_close(int fd) {
    if (!g_inited) return -1;
    ramfs_fd_t* e = fd_get(fd);
    if (!e) return -1;
    e->file_idx = -1;                       // 只影响当前进程的 fd 表
    ramfs_fdtab_t* t = fdtab_cur(0);         // fd_get 已确认本进程的表存在
    for (int i = 0; i < RAMFS_MAX_FDS; i++)
        if (t->fd[i].file_idx >= 0) return 0;
    // 存活进程没有打开的文件时也必须归还所有者槽位。
    t->used = 0;
    t->pid = -1;
    return 0;
}

int ramfs_create(const char* name) {
    if (!g_inited) return -1;
    // 检查是否已存在
    for (int i = 0; i < RAMFS_MAX_FILES; i++) {
        if (g_files[i].in_use && str_eq(g_files[i].name, name)) return -2;
    }
    // 分配新文件
    for (int i = 0; i < RAMFS_MAX_FILES; i++) {
        if (!g_files[i].in_use) {
            str_copy(g_files[i].name, name);
            g_files[i].size = 0;
            g_files[i].in_use = 1;
            return 0;
        }
    }
    return -1;
}

int ramfs_lseek(int fd, int offset, int whence) {
    if (!g_inited) return -1;
    ramfs_fd_t* e = fd_get(fd);
    if (!e) return -1;
    ramfs_file_t* f = &g_files[e->file_idx];
    int newpos;
    switch (whence) {
        case 0: newpos = offset; break;              // SEEK_SET
        case 1: newpos = e->pos + offset; break;     // SEEK_CUR
        case 2: newpos = f->size + offset; break;    // SEEK_END
        default: return -1;
    }
    if (newpos < 0 || newpos > f->size) return -1;
    e->pos = newpos;
    return newpos;
}

int ramfs_size(int fd) {
    if (!g_inited) return -1;
    ramfs_fd_t* e = fd_get(fd);
    if (!e) return -1;
    return g_files[e->file_idx].size;
}

int ramfs_list(char* buf, int buf_len) {
    if (!g_inited || buf_len <= 0) return -1;
    int pos = 0;
    for (int i = 0; i < RAMFS_MAX_FILES; i++) {
        if (!g_files[i].in_use) continue;
        const char* nm = g_files[i].name;
        int j;
        for (j = 0; nm[j]; j++) {
            if (pos + j >= buf_len - 1) return -1;
            buf[pos + j] = nm[j];
        }
        pos += j;
        if (pos >= buf_len - 1) return -1;
        buf[pos++] = '\n';
    }
    if (pos < buf_len) buf[pos] = 0;
    return pos;
}

int ramfs_load(const char* name, const void* data, int size) {
    if (!g_inited || size > RAMFS_FILE_SIZE) return -1;
    int fi = -1;
    for (int i = 0; i < RAMFS_MAX_FILES; i++) {
        if (g_files[i].in_use && str_eq(g_files[i].name, name)) { fi = i; break; }
    }
    if (fi < 0) {
        for (int i = 0; i < RAMFS_MAX_FILES; i++) {
            if (!g_files[i].in_use) { fi = i; break; }
        }
    }
    if (fi < 0) return -1;
    str_copy(g_files[fi].name, name);
    const uint8_t* src = (const uint8_t*)data;
    for (int i = 0; i < size; i++) g_files[fi].data[i] = src[i];
    g_files[fi].size = size;
    g_files[fi].in_use = 1;
    return 0;
}
