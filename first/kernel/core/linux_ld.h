// linux_ld.h - ld-linux 递归装载与重定位 (B2-T1)
//
// Chrome 依赖数百个 .so 库。本模块递归装载 DT_NEEDED 依赖,
// 处理 5 种重定位类型, 聚合 TLS image。
#ifndef LINUX_LD_H
#define LINUX_LD_H

#include <stdint.h>
#include "linux_blob.h"

#define LINUX_LD_MAX_DEPS     128
#define LINUX_LD_MAX_SONAME   256
#define LINUX_LD_MAX_PATH     512
#define LINUX_LD_MAX_SEARCH   8

#define R_X86_64_RELATIVE     8
#define R_X86_64_GLOB_DAT     6
#define R_X86_64_JUMP_SLOT    7
#define R_X_86_64_64          1
#define R_X86_64_64           1
#define R_X86_64_32           10
#define R_X86_64_COPY         5   // 从共享库复制符号到可执行文件的可写数据
#define R_X86_64_TPOFF32      18  // local-exec TLS: fs 相对偏移
#define R_X86_64_IRELATIVE    37  // IFUNC: 调用解析器 results

typedef struct {
    int      in_use;
    char     soname[LINUX_LD_MAX_SONAME];
    uint64_t base;
    uint64_t size;
    uint64_t tls_size;        // PT_TLS::p_filesz
    uint64_t tls_memsz;       // PT_TLS::p_memsz
    uint64_t tls_vaddr;       // PT_TLS::p_vaddr (相对 base)
    uint64_t tls_align;       // PT_TLS::p_align
    uint64_t tls_offset;      // PT_TLS::p_offset (blob 内, 供拷贝初始化镜像)
    uint64_t tls_base;        // 本模块 TLS 块在运行时的目的地址 (布局和拷贝用)
    char     path[LINUX_LD_MAX_PATH];
    uint64_t dyn_vaddr;
    uint64_t symtab_vaddr;
    uint64_t strtab_vaddr;
    uint64_t strtab_size;
    uint32_t syment;
    uint64_t gnu_hash_vaddr;
    uint64_t hash_vaddr;
    int      loaded;
    int      relocated;
} linux_ld_dep_t;

typedef linux_ld_dep_t linux_ld_object_t;

typedef struct {
    linux_ld_dep_t deps[LINUX_LD_MAX_DEPS];
    int count;
    char search_paths[LINUX_LD_MAX_SEARCH][LINUX_LD_MAX_PATH];
    int search_count;
} linux_ld_ctx_t;

typedef struct {
    uint64_t r_offset;
    uint32_t r_type;
    uint32_t r_sym;
    int64_t  r_addend;
} linux_ld_rela_t;

int  linux_ld_find_so(const char* soname, char* out_path, int path_cap);
int  linux_ld_load_deps(const char* root_elf_path, uint64_t* out_base);
int  linux_ld_relocate(uint64_t base, void* image_base,
                       linux_ld_rela_t* rela, int count,
                       const uint64_t* symtab, int sym_count);
int  linux_ld_resolve_plt(uint64_t* got_entry, uint64_t resolver);
int  linux_ld_load_tls_image(uint64_t* out_tls_base, uint64_t* out_tls_size);
// x86-64 TLS: 计算布局跨度 / 在已映射页上初始化镜像 (返回 fs_base=TCB 地址)。
uint64_t linux_ld_tls_span(void);
uint64_t linux_ld_init_tls(uint64_t tls_area);
int  linux_ld_add_dep(const char* soname, uint64_t base, uint64_t size);
int  linux_ld_find_dep(const char* soname);
void linux_ld_add_search_path(const char* path);
void linux_ld_add_search_paths(const char* colon_list);
void linux_ld_reset(void);
linux_ld_ctx_t* linux_ld_get_ctx(void);
uint64_t linux_ld_resolve_symbol(const char* name, int* out_defined);
int linux_ld_relocate_object(linux_ld_object_t* obj);
int linux_ld_load_deps_blob(const linux_blob_t* root, uint64_t* out_base);
// root 已映射到 root_base 时, 只递归加载其 DT_NEEDED (避免重复映射 root)。
// 注: 本函数不重定位; 调用方完成 TLS 布局后调用 linux_ld_relocate_loaded()。
int linux_ld_load_deps_at(const linux_blob_t* root, uint64_t root_base);
// 对所有已加载依赖做重定位 (须在 linux_ld_init_tls 之后, TPOFF32 依赖 TLS 布局)。
int linux_ld_relocate_loaded(void);
int linux_ld_load_object(const char* path, uint64_t base, linux_ld_object_t** out);
void linux_ld_reset_objects(void);

#endif // LINUX_LD_H