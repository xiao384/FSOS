// legacy_fs.h - M0-T8 旧扁平区只读适配（挂载点 /mnt/legacy）
#ifndef LEGACY_FS_H
#define LEGACY_FS_H

#include <stdint.h>

#define LEGACY_MOUNT_POINT "/mnt/legacy"
#define LEGACY_EROFS       (-30)
#define LEGACY_EUCLEAN     (-117)

int legacy_mount(uint64_t dir_lba);
int legacy_unmount(void);
int legacy_mounted(void);
int legacy_read(const char* name, void* buf, int cap, int* out_len);
int legacy_list(char* out, int cap);

int legacy_write(const char* name, const void* data, int len);
int legacy_create(const char* name);
int legacy_unlink(const char* name);
int legacy_rename(const char* old_name, const char* new_name);
int legacy_mkdir(const char* name);
int legacy_write_attempts(void);

const char* legacy_mount_point(void);

#endif // LEGACY_FS_H