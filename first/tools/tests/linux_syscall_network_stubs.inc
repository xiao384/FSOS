/* Strict adapters for unrelated syscall branches. Every invocation fails the
 * network dispatcher test instead of supplying a fabricated success result. */
int copy_from_user(void* dst, const void* user_src, unsigned long len) { assert(!"unexpected copy_from_user"); abort(); }
int  devfs_getrandom(void* buf, int len, int flags) { assert(!"unexpected devfs_getrandom"); abort(); }
const char* env_get(const char* name) { assert(!"unexpected env_get"); abort(); }
int  fs_read_bin(const char* name, char* buf, int cap) { assert(!"unexpected fs_read_bin"); abort(); }
int  fs_size(const char* name) { assert(!"unexpected fs_size"); abort(); }
int  fs_write_bin(const char* name, const char* data, int len) { assert(!"unexpected fs_write_bin"); abort(); }
uint32_t get_ticks(void) { assert(!"unexpected get_ticks"); abort(); }
int kb_poll(void) { assert(!"unexpected kb_poll"); abort(); }
uint64_t linux_ipc_syscall(uint64_t num, uint64_t a1, uint64_t a2,
                           uint64_t a3, uint64_t a4, uint64_t a5, uint64_t a6) { assert(!"unexpected linux_ipc_syscall"); abort(); }
uint64_t paging_clone_kernel(void) { assert(!"unexpected paging_clone_kernel"); abort(); }
void paging_destroy(uint64_t cr3) { assert(!"unexpected paging_destroy"); abort(); }
uint64_t paging_get_cr3(void) { assert(!"unexpected paging_get_cr3"); abort(); }
int paging_map_4k(uint64_t vaddr, uint64_t paddr, uint64_t flags) { assert(!"unexpected paging_map_4k"); abort(); }
void paging_switch(uint64_t cr3) { assert(!"unexpected paging_switch"); abort(); }
int paging_unmap_4k(uint64_t vaddr) { assert(!"unexpected paging_unmap_4k"); abort(); }
uint64_t pmm_alloc_frame(void) { assert(!"unexpected pmm_alloc_frame"); abort(); }
void     pmm_free_frame(uint64_t pa) { assert(!"unexpected pmm_free_frame"); abort(); }
void sched_exit(void) { assert(!"unexpected sched_exit"); abort(); }
void sched_futex_wait(uint64_t addr) { assert(!"unexpected sched_futex_wait"); abort(); }
int  sched_futex_wake(uint64_t addr, int max) { assert(!"unexpected sched_futex_wake"); abort(); }
int  sched_is_dead(int pid) { assert(!"unexpected sched_is_dead"); abort(); }
void sched_replace_current_image(uint64_t pml4, uint64_t entry, uint64_t user_rsp) { assert(!"unexpected sched_replace_current_image"); abort(); }
void     sched_set_fs_base(uint64_t base) { assert(!"unexpected sched_set_fs_base"); abort(); }
long strnlen_user(const char* user_s, unsigned long max) { assert(!"unexpected strnlen_user"); abort(); }
int      vfs_chdir(const char* cwd, char* newcwd, size_t cwdcap, const char* path) { assert(!"unexpected vfs_chdir"); abort(); }
int      vfs_chmod(const char* cwd, const char* path, int mode) { assert(!"unexpected vfs_chmod"); abort(); }
int      vfs_fstat(int ofd, vfs_stat_t* st) { assert(!"unexpected vfs_fstat"); abort(); }
int      vfs_getdents(const char* cwd, const char* path, void* buf, size_t len) { assert(!"unexpected vfs_getdents"); abort(); }
int      vfs_getdents_ofd(int ofd, void* buf, size_t len) { assert(!"unexpected vfs_getdents_ofd"); abort(); }
off_t    vfs_lseek(int ofd, off_t off, int whence) { assert(!"unexpected vfs_lseek"); abort(); }
int      vfs_mkdir(const char* cwd, const char* path, int mode) { assert(!"unexpected vfs_mkdir"); abort(); }
int      vfs_open(const char* cwd, const char* path, int flags, int mode) { assert(!"unexpected vfs_open"); abort(); }
ssize_t  vfs_read(int ofd, void* buf, size_t len) { assert(!"unexpected vfs_read"); abort(); }
int      vfs_rename(const char* cwd, const char* oldp, const char* newp) { assert(!"unexpected vfs_rename"); abort(); }
int      vfs_rmdir(const char* cwd, const char* path) { assert(!"unexpected vfs_rmdir"); abort(); }
int      vfs_stat(const char* cwd, const char* path, vfs_stat_t* st) { assert(!"unexpected vfs_stat"); abort(); }
int      vfs_unlink(const char* cwd, const char* path) { assert(!"unexpected vfs_unlink"); abort(); }
ssize_t  vfs_write(int ofd, const void* buf, size_t len) { assert(!"unexpected vfs_write"); abort(); }
