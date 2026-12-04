// vfs.h - FSOS Linux 风格路径化虚拟文件系统 (Linuxulator 的存储底座)
//
// 设计:
//   * 在现有扁平磁盘 FS (filesys.c, 按 dir_lba 导航) 之上叠加一颗以 '/' 为根的
//     路径树, 提供 Linux 语义的 open/read/write/stat/getdents/chdir/getcwd/
//     access/chmod/mkdir/unlink/rmdir/rename。
//   * 每个节点带 uid/gid/mode 字段, 但当前【没有任何身份模型去比对它们】: 内核态
//     与 ring3 用户态一律以 root 身份运行, access()/open()/write() 都不检查权限位。
//     权限位只是如实存储并由 stat() 回显 (ls -l 能看到), 不代表被强制执行。
//   * 磁盘目录惰性枚举: 首次访问某目录时通过 fs_list_in 把磁盘项物化为内存节点。
//   * 标准 Linux 目录树在 vfs_init() 创建: /bin /etc /home/root /tmp /var /usr
//     /proc /dev /sys。/dev/null /dev/zero 作为字符设备 sink 节点。
//
// 文件写入使用精确长度格式，保留 NUL 和 seek 空洞；兼容读取旧文本格式。
// 当前磁盘单文件写入上限为 FS_MAX_SIZE - 4（长度前缀占 4 字节）。
#ifndef VFS_H
#define VFS_H

#include <stdint.h>
#include <stddef.h>

// 自由内核无 <sys/types.h>, 此处定义常用类型
typedef int64_t off_t;
typedef int64_t ssize_t;

#define VFS_NAME_MAX   64
#define VFS_PATH_MAX   256

#define VN_FILE 0
#define VN_DIR  1
#define VN_DEV  2   // 字符设备 (如 /dev/null)

// ---- 权限位 (与 Linux 一致) ----
#define VFS_S_IFMT   0170000
#define VFS_S_IFREG  0100000
#define VFS_S_IFDIR  0040000
#define VFS_S_IFCHR  0020000
#define VFS_S_IRWXU  00700
#define VFS_S_IRUSR  00400
#define VFS_S_IWUSR  00200
#define VFS_S_IXUSR  00100
#define VFS_S_IRWXG  00070
#define VFS_S_IRGRP  00040
#define VFS_S_IWGRP  00020
#define VFS_S_IXGRP  00010
#define VFS_S_IRWXO  00007
#define VFS_S_IROTH  00004
#define VFS_S_IWOTH  00002
#define VFS_S_IXOTH  00001

// ---- open 标志 (子集) ----
#define VFS_O_RDONLY    0
#define VFS_O_WRONLY    1
#define VFS_O_RDWR      2
#define VFS_O_CREAT     00000100
#define VFS_O_EXCL      00000200
#define VFS_O_TRUNC     00001000
#define VFS_O_APPEND    00002000
#define VFS_O_DIRECTORY 00020000

// ---- access() ----
#define VFS_R_OK 4
#define VFS_W_OK 2
#define VFS_X_OK 1
#define VFS_F_OK 0

// ---- 错误码 (Linux 负值) ----
#define VFS_ENOENT  -2
#define VFS_EACCES  -13
#define VFS_EEXIST  -17
#define VFS_EXDEV   -18
#define VFS_ENOTDIR -20
#define VFS_EISDIR  -21
#define VFS_EBADF   -9
#define VFS_EINVAL  -22
#define VFS_ENOSPC  -28
#define VFS_EMFILE  -24
#define VFS_EIO     -5
#define VFS_EFBIG   -27
#define VFS_ENOTEMPTY -39
#define VFS_ENAMETOOLONG -36

// ---- musl x86-64 struct stat 布局 (120 字节, 与静态 busybox 期望一致) ----
typedef struct {
    uint64_t st_dev;
    uint64_t st_ino;
    uint64_t st_nlink;
    uint32_t st_mode;
    uint32_t st_uid;
    uint32_t st_gid;
    uint32_t __pad0;
    uint64_t st_rdev;
    uint64_t st_size;
    uint64_t st_blksize;
    uint64_t st_blocks;
    uint64_t st_atim_sec; uint64_t st_atim_nsec;
    uint64_t st_mtim_sec; uint64_t st_mtim_nsec;
    uint64_t st_ctim_sec; uint64_t st_ctim_nsec;
    uint64_t __reserved[3];            // musl/glibc struct stat 尾部保留 (总 144 字节)
} vfs_stat_t;   // 144 bytes (与 Linux x86-64 struct stat 一致)

// ---- dirent 类型 ----
#define VFS_DT_UNKNOWN 0
#define VFS_DT_REG     8
#define VFS_DT_DIR     4
#define VFS_DT_CHR     2

void vfs_init(void);

// 打开文件: 成功返回 vfs 打开句柄 (>=0), 失败返回负 VFS_* 错误码
int      vfs_open(const char* cwd, const char* path, int flags, int mode);
ssize_t  vfs_read(int ofd, void* buf, size_t len);
ssize_t  vfs_write(int ofd, const void* buf, size_t len);
int      vfs_close(int ofd);
off_t    vfs_lseek(int ofd, off_t off, int whence);
int      vfs_stat(const char* cwd, const char* path, vfs_stat_t* st);
int      vfs_lstat(const char* cwd, const char* path, vfs_stat_t* st);
int      vfs_fstat(int ofd, vfs_stat_t* st);
int      vfs_getdents_ofd(int ofd, void* buf, size_t len);
// getdents64: 向 buf 填入 linux_dirent64 记录, 返回填入字节数或负错误码
int      vfs_getdents(const char* cwd, const char* path, void* buf, size_t len);
int      vfs_mkdir(const char* cwd, const char* path, int mode);
int      vfs_chmod(const char* cwd, const char* path, int mode);
// access(): 仅检查路径是否存在 (0 / VFS_ENOENT)。mode 参数被忽略 —— 见文件头
// 关于"权限位未强制执行"的说明。当前内核内无调用者。
int      vfs_access(const char* cwd, const char* path, int mode);
int      vfs_unlink(const char* cwd, const char* path);
int      vfs_rmdir(const char* cwd, const char* path);
// Cross-directory rename currently returns VFS_EXDEV without changing either directory.
int      vfs_rename(const char* cwd, const char* oldp, const char* newp);
// 改变当前目录: 成功把新绝对路径写入 newcwd(容量 cwdcap), 返回 0
int      vfs_chdir(const char* cwd, char* newcwd, size_t cwdcap, const char* path);
// 取节点的绝对路径 (供 getcwd / chdir 使用); 返回 0 成功
int      vfs_abs_path(const char* cwd, const char* path, char* out, size_t outsz);

#endif // VFS_H
