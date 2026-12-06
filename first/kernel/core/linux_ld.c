// linux_ld.c - ld-linux 递归装载与重定位实现 (B2-T1)
//
// 维护全局装载上下文 g_ld_ctx, 递归装载 DT_NEEDED 依赖,
// 处理 R_X86_64_* 重定位类型, 聚合 PT_TLS 段。
#include "linux_ld.h"
#include "linux_blob.h"
#include "linux_elf_loader.h"
#include "syslog.h"
#include <stddef.h>
#include <string.h>

static linux_ld_ctx_t g_ld_ctx;

static const char* g_default_paths[] = {
    "/lib/x86_64-linux-gnu/",
    "/usr/lib/x86_64-linux-gnu/",
    // Debian 的 ld-linux 与 libselinux 等位于 /lib64; OpenSSH 必需。
    "/lib64/",
    "/usr/lib64/",
    "/lib/",
    "/usr/lib/",
    0
};

linux_ld_ctx_t* linux_ld_get_ctx(void) {
    return &g_ld_ctx;
}

void linux_ld_reset(void) {
    memset(&g_ld_ctx, 0, sizeof(g_ld_ctx));
}

void linux_ld_add_search_path(const char* path) {
    if (!path || g_ld_ctx.search_count >= LINUX_LD_MAX_SEARCH) return;
    int idx = g_ld_ctx.search_count++;
    int i = 0;
    for (; i < LINUX_LD_MAX_PATH - 1 && path[i]; i++)
        g_ld_ctx.search_paths[idx][i] = path[i];
    g_ld_ctx.search_paths[idx][i] = 0;
}

// T1.9: 解析冒号分隔的路径列表 (如 LD_LIBRARY_PATH), 逐段叠加到搜索路径。
void linux_ld_add_search_paths(const char* colon_list) {
    if (!colon_list) return;
    char seg[LINUX_LD_MAX_PATH];
    int si = 0;
    const char* p = colon_list;
    for (;; p++) {
        if (*p == ':' || *p == 0) {
            if (si > 0) {
                seg[si] = 0;
                if (seg[si - 1] != '/' && si < LINUX_LD_MAX_PATH - 1) seg[si++] = '/';
                seg[si] = 0;
                linux_ld_add_search_path(seg);
            }
            si = 0;
            if (*p == 0) break;
        } else if (si < LINUX_LD_MAX_PATH - 1) {
            seg[si++] = *p;
        }
    }
}

int linux_ld_find_so(const char* soname, char* out_path, int path_cap) {
    if (!soname || !out_path || path_cap <= 0) return -22;
    for (int i = 0; i < g_ld_ctx.search_count; i++) {
        int n = 0;
        const char* p = g_ld_ctx.search_paths[i];
        while (p[n] && n < path_cap - 1) { out_path[n] = p[n]; n++; }
        int j = 0;
        while (soname[j] && n < path_cap - 1) { out_path[n] = soname[j]; n++; j++; }
        out_path[n] = 0;
        if (linux_blob_exists(out_path)) return 0;
    }
    for (int i = 0; g_default_paths[i]; i++) {
        int n = 0;
        const char* p = g_default_paths[i];
        while (p[n] && n < path_cap - 1) { out_path[n] = p[n]; n++; }
        int j = 0;
        while (soname[j] && n < path_cap - 1) { out_path[n] = soname[j]; n++; j++; }
        out_path[n] = 0;
        if (linux_blob_exists(out_path)) return 0;
    }
    return -2;
}

int linux_ld_find_dep(const char* soname) {
    if (!soname) return -1;
    for (int i = 0; i < LINUX_LD_MAX_DEPS; i++) {
        if (g_ld_ctx.deps[i].in_use && strcmp(g_ld_ctx.deps[i].soname, soname) == 0)
            return i;
    }
    return -1;
}

int linux_ld_add_dep(const char* soname, uint64_t base, uint64_t size) {
    if (!soname) return -22;
    if (linux_ld_find_dep(soname) >= 0) return -17;  // EEXIST
    if (g_ld_ctx.count >= LINUX_LD_MAX_DEPS) {
        syslog(SYSLOG_WARN, "[ld] 依赖表已满 (%d)", LINUX_LD_MAX_DEPS);
        return -28;
    }
    for (int i = 0; i < LINUX_LD_MAX_DEPS; i++) {
        if (!g_ld_ctx.deps[i].in_use) {
            g_ld_ctx.deps[i].in_use = 1;
            int j = 0;
            for (; j < LINUX_LD_MAX_SONAME - 1 && soname[j]; j++)
                g_ld_ctx.deps[i].soname[j] = soname[j];
            g_ld_ctx.deps[i].soname[j] = 0;
            g_ld_ctx.deps[i].base = base;
            g_ld_ctx.deps[i].size = size;
            g_ld_ctx.deps[i].tls_size = 0;
            g_ld_ctx.count++;
            return i;
        }
    }
    return -28;
}


int linux_ld_relocate(uint64_t base, void* image_base,
                      linux_ld_rela_t* rela, int count,
                      const uint64_t* symtab, int sym_count) {
    if (!rela || count <= 0) return 0;
    for (int i = 0; i < count; i++) {
        uint64_t* loc = (uint64_t*)((uint8_t*)image_base + rela[i].r_offset);
        uint32_t type = rela[i].r_type;
        uint32_t sym = rela[i].r_sym;
        int64_t addend = rela[i].r_addend;
        uint64_t sym_val = 0;
        if (sym > 0 && sym < (uint32_t)sym_count && symtab)
            sym_val = symtab[sym];
        switch (type) {
            case R_X86_64_RELATIVE:
                *loc = base + (uint64_t)addend;
                break;
            case R_X86_64_64:
            case R_X86_64_GLOB_DAT:
                *loc = sym_val + (uint64_t)addend;
                break;
            case R_X86_64_JUMP_SLOT:
                *loc = sym_val;
                break;
            case R_X86_64_32:
                *(uint32_t*)loc = (uint32_t)(sym_val + (uint64_t)addend);
                break;
            case R_X86_64_COPY: {
                // 简化 API 用 symtab 存符号值, 无 st_size; 复制 8 字节 (指针/常见标量)。
                uint64_t size = addend > 0 && addend <= 64 ? (uint64_t)addend : 8;
                memcpy(loc, (const void*)sym_val, (size_t)size);
                break;
            }
            default:
                syslog(SYSLOG_WARN, "[ld] 未知重定位类型 %u", type);
                break;
        }
    }
    return 0;
}

int linux_ld_resolve_plt(uint64_t* got_entry, uint64_t resolver) {
    if (!got_entry) return -22;
    if (*got_entry == resolver) return -11;  // EAGAIN: 需要解析
    return 0;
}

int linux_ld_load_tls_image(uint64_t* out_tls_base, uint64_t* out_tls_size) {
    uint64_t total = 0;
    for (int i = 0; i < LINUX_LD_MAX_DEPS; i++) {
        if (g_ld_ctx.deps[i].in_use)
            total += g_ld_ctx.deps[i].tls_size;
    }
    if (out_tls_base) *out_tls_base = 0;
    if (out_tls_size) *out_tls_size = total;
    return 0;
}

#ifdef LINUX_LD_HOST
extern void ld_hook_mem_read(uint64_t vaddr, void* buf, int len);
#define LD_MEM_READ(vaddr, buf, len) ld_hook_mem_read((vaddr), (buf), (len))
#else
static void ld_mem_read(uint64_t vaddr, void* buf, int len) {
    const uint8_t* s = (const uint8_t*)vaddr;
    uint8_t* d = (uint8_t*)buf;
    for (int i = 0; i < len; i++) d[i] = s[i];
}
#define LD_MEM_READ(vaddr, buf, len) ld_mem_read((vaddr), (buf), (len))
#endif

#define LD_SYM_SIZE   24
#define LD_MAX_SYMS   65536
#define LD_STB_WEAK   2
#define LD_SHN_UNDEF  0

static uint32_t ld_rd_u32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint64_t ld_rd_u64(const uint8_t* p) {
    return (uint64_t)ld_rd_u32(p) | ((uint64_t)ld_rd_u32(p + 4) << 32);
}
static int ld_streq(const char* a, const char* b) {
    int i = 0;
    for (; a[i] && b[i]; i++) if (a[i] != b[i]) return 0;
    return a[i] == b[i];
}
static uint32_t ld_gnu_hash(const char* s) {
    uint32_t h = 5381;
    for (; *s; s++) h = h * 33 + (uint32_t)(uint8_t)*s;
    return h;
}

static int ld_read_sym_name(linux_ld_dep_t* dep, uint32_t st_name,
                            char* out, int out_cap) {
    if (st_name >= dep->strtab_size) { out[0] = 0; return -1; }
    int n = 0;
    for (; n < out_cap - 1 && st_name + (uint32_t)n < dep->strtab_size; n++) {
        uint8_t c;
        LD_MEM_READ(dep->strtab_vaddr + st_name + (uint64_t)n, &c, 1);
        out[n] = (char)c;
        if (c == 0) return n;
    }
    out[n] = 0;
    return n;
}

static int ld_symtab_linear_lookup(linux_ld_dep_t* dep, const char* name) {
    uint32_t syment = dep->syment ? dep->syment : LD_SYM_SIZE;
    for (int i = 0; i < LD_MAX_SYMS; i++) {
        uint8_t sym[LD_SYM_SIZE];
        LD_MEM_READ(dep->symtab_vaddr + (uint64_t)i * syment, sym, LD_SYM_SIZE);
        uint32_t st_name = ld_rd_u32(sym);
        if (st_name == 0 && i > 0) {
            uint16_t st_shndx = (uint16_t)(sym[6] | (sym[7] << 8));
            uint64_t st_value = ld_rd_u64(sym + 8);
            if (st_shndx == 0 && st_value == 0) break;
        }
        char sym_name[256];
        if (ld_read_sym_name(dep, st_name, sym_name, 256) < 0) continue;
        if (sym_name[0] == 0) continue;
        if (ld_streq(sym_name, name)) return i;
    }
    return -1;
}

static int ld_gnu_hash_lookup(linux_ld_dep_t* dep, const char* name) {
    uint8_t hdr[16];
    LD_MEM_READ(dep->gnu_hash_vaddr, hdr, 16);
    uint32_t nbuckets   = ld_rd_u32(hdr);
    uint32_t symoffset  = ld_rd_u32(hdr + 4);
    uint32_t bloom_size = ld_rd_u32(hdr + 8);
    uint32_t bloom_shift= ld_rd_u32(hdr + 12);
    if (nbuckets == 0 || bloom_size == 0) return -1;

    uint32_t h = ld_gnu_hash(name);
    uint32_t bloom_idx = (h / 64u) % bloom_size;
    uint8_t bloom_buf[8];
    LD_MEM_READ(dep->gnu_hash_vaddr + 16 + (uint64_t)bloom_idx * 8, bloom_buf, 8);
    uint64_t bloom_word = ld_rd_u64(bloom_buf);
    uint64_t mask = (1ULL << (h % 64)) | (1ULL << ((h >> bloom_shift) % 64));
    if ((bloom_word & mask) != mask) return -1;

    uint32_t bucket_idx = h % nbuckets;
    uint8_t bucket_buf[4];
    LD_MEM_READ(dep->gnu_hash_vaddr + 16 + (uint64_t)bloom_size * 8 +
                (uint64_t)bucket_idx * 4, bucket_buf, 4);
    uint32_t bucket_val = ld_rd_u32(bucket_buf);
    if (bucket_val < symoffset) return -1;

    uint64_t chain_base = dep->gnu_hash_vaddr + 16 +
                          (uint64_t)bloom_size * 8 + (uint64_t)nbuckets * 4;
    uint32_t syment = dep->syment ? dep->syment : LD_SYM_SIZE;
    uint32_t i = bucket_val;
    for (;;) {
        uint8_t chain_buf[4];
        LD_MEM_READ(chain_base + (uint64_t)(i - symoffset) * 4, chain_buf, 4);
        uint32_t chain_val = ld_rd_u32(chain_buf);
        if ((chain_val & ~1u) == (h & ~1u)) {
            uint8_t sym[LD_SYM_SIZE];
            LD_MEM_READ(dep->symtab_vaddr + (uint64_t)i * syment, sym, LD_SYM_SIZE);
            uint32_t st_name = ld_rd_u32(sym);
            char sym_name[256];
            if (ld_read_sym_name(dep, st_name, sym_name, 256) >= 0 &&
                ld_streq(sym_name, name)) return (int)i;
        }
        if (chain_val & 1u) break;
        i++;
        if (i >= symoffset + LD_MAX_SYMS) break;
    }
    return -1;
}

uint64_t linux_ld_resolve_symbol(const char* name, int* out_defined) {
    if (out_defined) *out_defined = 0;
    if (!name) return 0;

    char clean[256];
    int ci = 0;
    for (; ci < 255 && name[ci] && name[ci] != '@'; ci++) clean[ci] = name[ci];
    clean[ci] = 0;

    for (int d = 0; d < LINUX_LD_MAX_DEPS; d++) {
        linux_ld_dep_t* dep = &g_ld_ctx.deps[d];
        if (!dep->in_use || !dep->loaded) continue;
        if (dep->symtab_vaddr == 0 || dep->strtab_vaddr == 0) continue;

        int sym_idx = -1;
        if (dep->gnu_hash_vaddr != 0)
            sym_idx = ld_gnu_hash_lookup(dep, clean);
        if (sym_idx < 0)
            sym_idx = ld_symtab_linear_lookup(dep, clean);
        if (sym_idx < 0) continue;

        uint32_t syment = dep->syment ? dep->syment : LD_SYM_SIZE;
        uint8_t sym[LD_SYM_SIZE];
        LD_MEM_READ(dep->symtab_vaddr + (uint64_t)sym_idx * syment, sym, LD_SYM_SIZE);
        uint8_t  st_info  = sym[4];
        uint16_t st_shndx = (uint16_t)(sym[6] | (sym[7] << 8));
        uint64_t st_value = ld_rd_u64(sym + 8);

        if (st_shndx == LD_SHN_UNDEF) {
            if ((st_info >> 4) == LD_STB_WEAK) {
                if (out_defined) *out_defined = 0;
                return 0;
            }
            continue;
        }
        if (out_defined) *out_defined = 1;
        return dep->base + st_value;
    }
    return 0;
}
#ifdef LINUX_LD_HOST
extern void ld_hook_mem_write(uint64_t vaddr, const void* buf, int len);
#define LD_MEM_WRITE(vaddr, buf, len) ld_hook_mem_write((vaddr), (buf), (len))
#else
static void ld_mem_write(uint64_t vaddr, const void* buf, int len) {
    uint8_t* d = (uint8_t*)vaddr; const uint8_t* s = (const uint8_t*)buf;
    for (int i = 0; i < len; i++) d[i] = s[i];
}
#define LD_MEM_WRITE(vaddr, buf, len) ld_mem_write((vaddr), (buf), (len))
#endif

#define DT_NULL      0
#define DT_PLTRELSZ  2
#define DT_STRTAB    5
#define DT_SYMTAB    6
#define DT_RELA      7
#define DT_RELASZ    8
#define DT_RELAENT   9
#define DT_JMPREL    23
#define LD_MAX_DYN   1024

static void ld_wr_u64(uint64_t vaddr, uint64_t v) {
    uint8_t b[8];
    for (int i = 0; i < 8; i++) b[i] = (uint8_t)(v >> (i * 8));
    LD_MEM_WRITE(vaddr, b, 8);
}
static void ld_wr_u32(uint64_t vaddr, uint32_t v) {
    uint8_t b[4];
    for (int i = 0; i < 4; i++) b[i] = (uint8_t)(v >> (i * 8));
    LD_MEM_WRITE(vaddr, b, 4);
}

// TLS 区域起始 (TCB 地址, 即 fs_base); TPOFF32 重定位需要模块在 TLS 区的偏移。
static uint64_t g_tls_area;

// ---- x86-64 TLS 初始化 (glibc variant I) ----
// 布局: [TCB 16B][module0 TLS][align pad][module1 TLS]...
// TCB 起始处写自身地址 (fs:0 = TCB self pointer), fs_base 指向 TCB。
// 各模块 PT_TLS 初始化数据从已映射模块的 base+tls_vaddr 拷贝, bss 尾部清零。
// 调用方负责映射 [tls_area, tls_area+span) 的用户页; span 由 linux_ld_tls_span() 给出。
uint64_t linux_ld_tls_span(void) {
    uint64_t cur = 0;  // TLS 块从区域起始; TCB(16B) 追加在末尾
    for (int i = 0; i < LINUX_LD_MAX_DEPS; i++) {
        linux_ld_dep_t* d = &g_ld_ctx.deps[i];
        if (!d->in_use || !d->loaded || d->tls_memsz == 0) continue;
        uint64_t a = d->tls_align > 16 ? d->tls_align : 16;
        cur = (cur + a - 1) & ~(a - 1);
        cur += d->tls_memsz;
    }
    return cur ? cur + 16 : 0;   // 末尾 TCB
}

uint64_t linux_ld_init_tls(uint64_t tls_area) {
    // glibc x86-64: TLS 块在低地址, TCB(16B) 在末尾, fs 指向 TCB,
    // 变量用 fs 负偏移访问 (TPOFF = var_addr - fs_base < 0)。
    uint64_t span = linux_ld_tls_span();
    uint64_t tcb = tls_area + span - 16;
    g_tls_area = tcb;
    uint64_t cur = tls_area;
    for (int i = 0; i < LINUX_LD_MAX_DEPS; i++) {
        linux_ld_dep_t* d = &g_ld_ctx.deps[i];
        if (!d->in_use || !d->loaded || d->tls_memsz == 0) continue;
        uint64_t a = d->tls_align > 16 ? d->tls_align : 16;
        cur = (cur + a - 1) & ~(a - 1);
        d->tls_base = cur;
        uint64_t src = d->base + d->tls_vaddr;
        for (uint64_t k = 0; k < d->tls_size; k++) {
            uint8_t b;
            LD_MEM_READ(src + k, &b, 1);
            LD_MEM_WRITE(cur + k, &b, 1);
        }
        uint8_t zero = 0;
        for (uint64_t k = d->tls_size; k < d->tls_memsz; k++)
            LD_MEM_WRITE(cur + k, &zero, 1);
        cur += d->tls_memsz;
    }
    ld_wr_u64(tcb, tcb);   // TCB: fs:0 = 自身
    return tcb;            // fs_base = TCB (TLS 区末尾)
}

static int ld_relocate_table(linux_ld_object_t* obj,
                             uint64_t tbl_vaddr, uint64_t tbl_size, int ent_size,
                             uint64_t symtab_vaddr, uint64_t strtab_vaddr) {
    if (tbl_vaddr == 0 || tbl_size == 0) return 0;
    if (ent_size <= 0) ent_size = 24;
    int count = (int)(tbl_size / (uint64_t)ent_size);
    if (count > LD_MAX_SYMS) count = LD_MAX_SYMS;

    for (int i = 0; i < count; i++) {
        uint8_t rela[24];
        LD_MEM_READ(tbl_vaddr + (uint64_t)i * ent_size, rela, 24);
        uint64_t r_offset = ld_rd_u64(rela);
        uint64_t r_info   = ld_rd_u64(rela + 8);
        int64_t  r_addend = (int64_t)ld_rd_u64(rela + 16);
        uint32_t r_type   = (uint32_t)(r_info & 0xFFFFFFFFu);
        uint32_t r_sym    = (uint32_t)(r_info >> 32);

        uint64_t loc_vaddr = obj->base + r_offset;
        uint64_t sym_val   = 0;
        uint64_t sym_size  = 0;

        if (r_sym > 0 && symtab_vaddr > 0 && strtab_vaddr > 0) {
            uint8_t sym[LD_SYM_SIZE];
            LD_MEM_READ(symtab_vaddr + (uint64_t)r_sym * LD_SYM_SIZE, sym, LD_SYM_SIZE);
            uint32_t st_name = ld_rd_u32(sym);
            sym_size = ld_rd_u64(sym + 16);       // Elf64_Sym::st_size
            char name[256];
            int n = 0;
            for (; n < 255; n++) {
                uint8_t c;
                LD_MEM_READ(strtab_vaddr + st_name + (uint64_t)n, &c, 1);
                name[n] = (char)c;
                if (c == 0) break;
            }
            name[n] = 0;
            if (name[0] == 0) {
                sym_val = 0;
            } else {
                int defined = 0;
                sym_val = linux_ld_resolve_symbol(name, &defined);
                if (!defined && sym_val == 0) {
                    syslog(SYSLOG_WARN, "[ld] 未解析符号: %s (offset=0x%lx)",
                           name, (unsigned long)r_offset);
                    return -2;
                }
            }
        }

        switch (r_type) {
            case R_X86_64_RELATIVE:
                ld_wr_u64(loc_vaddr, obj->base + (uint64_t)r_addend);
                break;
            case R_X86_64_64:
            case R_X86_64_GLOB_DAT:
                ld_wr_u64(loc_vaddr, sym_val + (uint64_t)r_addend);
                break;
            case R_X86_64_JUMP_SLOT:
                ld_wr_u64(loc_vaddr, sym_val);
                break;
            case R_X86_64_32:
                ld_wr_u32(loc_vaddr, (uint32_t)(sym_val + (uint64_t)r_addend));
                break;
            case R_X86_64_TPOFF32: {
                // x86-64 glibc: fs 指向 TCB(=TLS 区末尾), 变量在 fs 负偏移。
                // TPOFF = var_addr - fs_base = (obj->tls_base + addend) - g_tls_area。
                uint64_t var_addr = obj->tls_base + (uint64_t)r_addend;
                int64_t off = g_tls_area ? (int64_t)(var_addr - g_tls_area)
                                         : r_addend;  // 无 TLS 时退化为链接期值
                ld_wr_u32(loc_vaddr, (uint32_t)(int32_t)off);
                break;
            }
            case R_X86_64_IRELATIVE: {
                // IFUNC: 调用解析器 (base+addend) 得到最终函数地址。
                // 解析器签名 uint64_t (*)(void), 按 SysV ABI 无参数调用。
                uint64_t resolver = obj->base + (uint64_t)r_addend;
                uint64_t (*resolve)(void) = (uint64_t (*)(void))resolver;
                ld_wr_u64(loc_vaddr, resolve());
                break;
            }
            case R_X86_64_COPY:
                // 可执行文件里的全局数据副本必须从共享库定义处按 st_size 复制。
                // 上界防止损坏的符号表导致越界写。
                if (sym_size == 0 || sym_size > 4096) {
                    syslog(SYSLOG_WARN, "[ld] COPY 符号长度非法: %llu",
                           (unsigned long long)sym_size);
                    return -2;
                }
                for (uint64_t k = 0; k < sym_size; k++) {
                    uint8_t byte;
                    LD_MEM_READ(sym_val + k, &byte, 1);
                    LD_MEM_WRITE(loc_vaddr + k, &byte, 1);
                }
                break;
            default:
                syslog(SYSLOG_WARN, "[ld] 未知重定位类型 %u at offset 0x%lx",
                       r_type, (unsigned long)r_offset);
                break;
        }
    }
    return 0;
}

int linux_ld_relocate_object(linux_ld_object_t* obj) {
    if (!obj || !obj->in_use || !obj->loaded) return -22;
    if (obj->relocated) return 0;
    if (obj->dyn_vaddr == 0) { obj->relocated = 1; return 0; }

    uint64_t rela_vaddr = 0, relasz = 0, jmprel_vaddr = 0, pltrelsz = 0;
    uint64_t symtab_vaddr = 0, strtab_vaddr = 0;
    int relaent = 24;

    for (int i = 0; i < LD_MAX_DYN; i++) {
        uint8_t dyn[16];
        LD_MEM_READ(obj->dyn_vaddr + (uint64_t)i * 16, dyn, 16);
        int64_t  tag = (int64_t)ld_rd_u64(dyn);
        uint64_t val = ld_rd_u64(dyn + 8);
        if (tag == DT_NULL) break;
        switch (tag) {
            case DT_RELA:      rela_vaddr    = val; break;
            case DT_RELASZ:    relasz        = val; break;
            case DT_RELAENT:   relaent       = (int)val; break;
            case DT_JMPREL:    jmprel_vaddr  = val; break;
            case DT_PLTRELSZ:  pltrelsz      = val; break;
            case DT_SYMTAB:    symtab_vaddr  = val; break;
            case DT_STRTAB:    strtab_vaddr  = val; break;
            default: break;
        }
    }

    if (symtab_vaddr == 0) symtab_vaddr = obj->symtab_vaddr;
    if (strtab_vaddr == 0) strtab_vaddr = obj->strtab_vaddr;

    int rc = ld_relocate_table(obj, rela_vaddr, relasz, relaent,
                               symtab_vaddr, strtab_vaddr);
    if (rc < 0) return rc;

    rc = ld_relocate_table(obj, jmprel_vaddr, pltrelsz, relaent,
                           symtab_vaddr, strtab_vaddr);
    if (rc < 0) return rc;

    obj->relocated = 1;
    return 0;
}
// S1.7: 生产实现始终生效（不再有替换式 hook）。测试经 LINUX_BLOB_MEM + LD_MEM_READ 地址翻译。
static int ld_map_object(const char* path, uint64_t base, linux_ld_object_t* obj) {
    linux_blob_t blob;
    int rc = linux_blob_open(path, &blob);
    if (rc < 0) return rc;
    linux_elf_info_t info;
    rc = linux_elf_parse(&blob, &info);
    if (rc < 0) { linux_blob_close(&blob); return rc; }
    uint64_t entry;
    rc = linux_elf_map_segments(&blob, &info, base, &entry);
    if (rc < 0) { linux_blob_close(&blob); return rc; }
    obj->size = linux_blob_size(&blob);
    obj->tls_size  = info.tls_size;
    obj->tls_memsz = info.tls_memsz;
    obj->tls_vaddr = info.tls_vaddr;
    obj->tls_align = info.tls_align;
    obj->tls_offset = info.tls_offset;
    obj->tls_base = 0;
    // S1.2: 填充动态链接元数据（dyn_vaddr 存绝对地址）。无 PT_DYNAMIC 时为静态 ELF。
    obj->dyn_vaddr = info.dyn_vaddr ? (base + info.dyn_vaddr) : 0;
    obj->symtab_vaddr = 0;
    obj->strtab_vaddr = 0;
    obj->strtab_size = 0;
    obj->syment = 0;
    obj->gnu_hash_vaddr = 0;
    obj->hash_vaddr = 0;
    if (obj->dyn_vaddr) {
        for (int i = 0; i < 1024; i++) {
            uint8_t dyn[16];
            LD_MEM_READ(obj->dyn_vaddr + (uint64_t)i * 16, dyn, 16);
            int64_t tag = (int64_t)ld_rd_u64(dyn);
            uint64_t val = ld_rd_u64(dyn + 8);
            if (tag == 0) break;                       // DT_NULL
            switch (tag) {
                case 6:  obj->symtab_vaddr = base + val; break;   // DT_SYMTAB
                case 5:  obj->strtab_vaddr = base + val; break;   // DT_STRTAB
                case 10: obj->strtab_size = val; break;           // DT_STRSZ
                case 11: obj->syment = (uint32_t)val; break;      // DT_SYMENT
                case 4:  obj->hash_vaddr = base + val; break;     // DT_HASH
                case 0x6ffffef5: obj->gnu_hash_vaddr = base + val; break; // DT_GNU_HASH
                default: break;
            }
        }
    }
    linux_blob_close(&blob);
    return 0;
}

// S1.3: 生产路径真实解析 DT_NEEDED（依赖名来自 DT_STRTAB）
static int ld_get_needed(linux_ld_object_t* obj,
                         char out[][LINUX_LD_MAX_SONAME], int max) {
    if (!obj || !obj->dyn_vaddr || !obj->strtab_vaddr || max <= 0) return 0;
    int n = 0;
    for (int i = 0; i < 1024 && n < max; i++) {
        uint8_t dyn[16];
        LD_MEM_READ(obj->dyn_vaddr + (uint64_t)i * 16, dyn, 16);
        int64_t tag = (int64_t)ld_rd_u64(dyn);
        uint64_t val = ld_rd_u64(dyn + 8);
        if (tag == 0) break;
        if (tag != 1) continue;                        // DT_NEEDED
        uint32_t name_off = (uint32_t)val;
        char name[LINUX_LD_MAX_SONAME];
        int j = 0;
        for (; j < LINUX_LD_MAX_SONAME - 1; j++) {
            uint8_t c;
            LD_MEM_READ(obj->strtab_vaddr + name_off + (uint64_t)j, &c, 1);
            name[j] = (char)c;
            if (c == 0) break;
        }
        name[j] = 0;
        if (!name[0]) continue;
        int k = 0;
        for (; k < LINUX_LD_MAX_SONAME - 1 && name[k]; k++) out[n][k] = name[k];
        out[n][k] = 0;
        n++;
    }
    return n;
}
#define LD_MAP_OBJECT(path, base, obj)  ld_map_object(path, base, obj)
#define LD_GET_NEEDED(obj, out, max)    ld_get_needed(obj, out, max)


#define LD_NEEDED_MAX  32
static uint64_t g_ld_next_base;

static void ld_extract_soname(const char* path, char* out) {
    int last = -1, i = 0;
    for (; path[i]; i++) if (path[i] == '/') last = i;
    int s = last + 1, j = 0;
    for (; j < LINUX_LD_MAX_SONAME - 1 && path[s]; j++, s++) out[j] = path[s];
    out[j] = 0;
}

static int ld_load_recursive(const char* path) {
    char soname[LINUX_LD_MAX_SONAME];
    ld_extract_soname(path, soname);
    if (soname[0] == 0) return -22;
    if (linux_ld_find_dep(soname) >= 0) return 0;

    uint64_t base = g_ld_next_base;
    // 旧实现固定步进 1MB, 但 libcrypto.so.3 达 4.7MB / libc.so.6 1.9MB,
    // 后续库会覆盖已映射库的页 -> ssh 动态链接静默崩溃。
    // 先预留 1MB, 映射成功后按 obj->size 页对齐推进到该库末尾 + 4KB 间隙。
    g_ld_next_base += 0x100000;

    int idx = linux_ld_add_dep(soname, base, 0);
    if (idx < 0) return idx;
    linux_ld_object_t* obj = &g_ld_ctx.deps[idx];
    int j = 0;
    for (; j < LINUX_LD_MAX_PATH - 1 && path[j]; j++) obj->path[j] = path[j];
    obj->path[j] = 0;

    int rc = LD_MAP_OBJECT(path, base, obj);
    if (rc < 0) {
        syslog(SYSLOG_WARN, "[ld] 映射失败: %s (rc=%d)", path, rc);
        obj->in_use = 0;
        g_ld_ctx.count--;
        return rc;
    }
    obj->loaded = 1;
    // 按实际映射大小推进: 库末尾页对齐 + 4KB 间隙, 避免大库互相覆盖。
    uint64_t used = obj->size ? obj->size : 0x100000;
    uint64_t nxt = base + ((used + 0x1FFF) & ~0xFFFULL) + 0x1000;
    if (nxt > g_ld_next_base) g_ld_next_base = nxt;

    char needed[LD_NEEDED_MAX][LINUX_LD_MAX_SONAME];
    int n = LD_GET_NEEDED(obj, needed, LD_NEEDED_MAX);
    for (int i = 0; i < n; i++) {
        if (linux_ld_find_dep(needed[i]) >= 0) continue;
        char child_path[LINUX_LD_MAX_PATH];
        int rc2 = linux_ld_find_so(needed[i], child_path, sizeof(child_path));
        if (rc2 < 0) {
            syslog(SYSLOG_ERROR, "[ld] 缺失依赖: %s (needed by %s)", needed[i], soname);
            return -2;
        }
        rc2 = ld_load_recursive(child_path);
        if (rc2 < 0) return rc2;
    }
    return idx;
}

int linux_ld_load_object(const char* path, uint64_t base, linux_ld_object_t** out) {
    if (!path || !out) return -22;
    char soname[LINUX_LD_MAX_SONAME];
    ld_extract_soname(path, soname);
    int idx = linux_ld_add_dep(soname, base, 0);
    if (idx < 0) return idx;
    linux_ld_object_t* obj = &g_ld_ctx.deps[idx];
    int j = 0;
    for (; j < LINUX_LD_MAX_PATH - 1 && path[j]; j++) obj->path[j] = path[j];
    obj->path[j] = 0;
    int rc = LD_MAP_OBJECT(path, base, obj);
    if (rc < 0) return rc;
    obj->loaded = 1;
    *out = obj;
    return 0;
}

// root 已由调用方映射到 root_base 时, 只递归加载它的 DT_NEEDED。
// 旧 linux_ld_load_deps_blob 会重复映射 root (base=0x400000), 与已映射的
// LINUX_BASE 冲突并返回 -EISDIR; ssh 等动态 ELF 因此永远装载失败。
int linux_ld_load_deps_at(const linux_blob_t* root, uint64_t root_base) {
    if (!root) return -22;
    linux_elf_info_t info;
    int rc = linux_elf_parse((linux_blob_t*)root, &info);
    if (rc < 0) return rc;
    if (!info.dyn_vaddr) return 0;                 // 静态 ELF 无依赖
    g_ld_next_base = 0x400000;

    // 把已映射的 root 作为 dep[0] 登记: 它自身的 .rela.plt (JUMP_SLOT/COPY/
    // TPOFF32) 也必须重定位, 否则 PLT 跳到链接期 stub (0x100xxx) 而 #PF。
    char root_soname[LINUX_LD_MAX_SONAME];
    ld_extract_soname(root->path, root_soname);
    int ridx = linux_ld_add_dep(root_soname, root_base, 0);
    if (ridx < 0) return ridx;
    linux_ld_object_t* robj = &g_ld_ctx.deps[ridx];
    robj->loaded = 1;
    robj->size = linux_blob_size(root);
    robj->dyn_vaddr = root_base + info.dyn_vaddr;
    robj->symtab_vaddr = 0; robj->strtab_vaddr = 0; robj->strtab_size = 0;
    robj->gnu_hash_vaddr = 0; robj->hash_vaddr = 0;
    for (int i = 0; i < LD_MAX_DYN; i++) {
        uint8_t dyn[16];
        LD_MEM_READ(robj->dyn_vaddr + (uint64_t)i * 16, dyn, 16);
        int64_t tag = (int64_t)ld_rd_u64(dyn);
        uint64_t val = ld_rd_u64(dyn + 8);
        if (tag == 0) break;
        switch (tag) {
            case 5:  robj->strtab_vaddr = root_base + val; break;      // DT_STRTAB
            case 6:  robj->symtab_vaddr = root_base + val; break;      // DT_SYMTAB
            case 10: robj->strtab_size = val; break;                   // DT_STRSZ
            case 11: robj->syment = (uint32_t)val; break;              // DT_SYMENT
            case 0x6ffffef5: robj->gnu_hash_vaddr = root_base + val; break;
            default: break;
        }
    }
    char needed[LD_NEEDED_MAX][LINUX_LD_MAX_SONAME];
    int n = LD_GET_NEEDED(robj, needed, LD_NEEDED_MAX);
    for (int i = 0; i < n; i++) {
        char child_path[LINUX_LD_MAX_PATH];
        if (linux_ld_find_so(needed[i], child_path, sizeof(child_path)) < 0) {
            syslog(SYSLOG_ERROR, "[ld] 缺失依赖: %s", needed[i]);
            return -2;
        }
        rc = ld_load_recursive(child_path);
        if (rc < 0) return rc;
    }
    // 重定位延后到 TLS 布局完成后 (TPOFF32 依赖 obj->tls_base/g_tls_area)。
    return 0;
}

int linux_ld_relocate_loaded(void) {
    for (int i = g_ld_ctx.count - 1; i >= 0; i--) {
        if (g_ld_ctx.deps[i].in_use && g_ld_ctx.deps[i].loaded &&
            !g_ld_ctx.deps[i].relocated) {
            int rc = linux_ld_relocate_object(&g_ld_ctx.deps[i]);
            if (rc < 0) return rc;
        }
    }
    return 0;
}

int linux_ld_load_deps_blob(const linux_blob_t* root, uint64_t* out_base) {
    if (!root) return -22;
    g_ld_next_base = 0x400000;
    int idx = ld_load_recursive(root->path);
    if (idx < 0) return idx;

    for (int i = g_ld_ctx.count - 1; i >= 0; i--) {
        if (g_ld_ctx.deps[i].in_use && g_ld_ctx.deps[i].loaded &&
            !g_ld_ctx.deps[i].relocated) {
            int rc = linux_ld_relocate_object(&g_ld_ctx.deps[i]);
            if (rc < 0) return rc;
        }
    }
    if (out_base) *out_base = g_ld_ctx.deps[idx].base;
    return 0;
}

int linux_ld_load_deps(const char* root_elf_path, uint64_t* out_base) {
    if (!root_elf_path) return -22;
    if (out_base) *out_base = 0;
    linux_blob_t root;
    int rc = linux_blob_open(root_elf_path, &root);
    if (rc < 0) return rc;
    rc = linux_ld_load_deps_blob(&root, out_base);
    linux_blob_close(&root);
    return rc;
}

void linux_ld_reset_objects(void) {
    for (int i = 0; i < LINUX_LD_MAX_DEPS; i++) {
        g_ld_ctx.deps[i].in_use = 0;
        g_ld_ctx.deps[i].loaded = 0;
        g_ld_ctx.deps[i].relocated = 0;
    }
    g_ld_ctx.count = 0;
}