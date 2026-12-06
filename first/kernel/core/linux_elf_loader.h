// linux_elf_loader.h - ELF 分段流式装载器 (chrome_browser_complete T1.2)
//
// 从 linux_blob 解析 ELF 头/程序头, 按 PT_LOAD 分段映射到目标地址空间。
// 采用 64KB 窗口流式读取, 消除 64KB 常驻缓冲与 16MB 上限, 支持数百 MB 二进制。
#ifndef LINUX_ELF_LOADER_H
#define LINUX_ELF_LOADER_H

#include <stdint.h>
#include "linux_blob.h"

typedef struct {
    uint64_t base;            // 装载基址 (ET_DYN 用 LINUX_BASE / INTERP_BASE)
    uint64_t entry;           // 入口 e_entry (相对基址)
    uint64_t interp_path_off; // PT_INTERP 在 blob 内偏移, 0=无
    uint16_t phnum;
    uint64_t phoff;
    uint64_t phdr_vaddr;      // AT_PHDR (相对基址)
    uint16_t phentsize;
    uint64_t tls_size;        // PT_TLS::p_filesz (已初始化字节)
    uint64_t tls_memsz;       // PT_TLS::p_memsz
    uint64_t tls_vaddr;       // PT_TLS::p_vaddr (相对基址)
    uint64_t tls_align;       // PT_TLS::p_align (0/1 表示无对齐约束)
    uint64_t tls_offset;      // PT_TLS 在 blob 内偏移 p_offset (供拷贝镜像)
    // S1.1: PT_DYNAMIC 位置（相对基址 vaddr / blob 内偏移 / 大小），供动态链接生产路径使用
    uint64_t dyn_vaddr;
    uint64_t dyn_off;
    uint64_t dyn_size;
} linux_elf_info_t;

// 解析头与程序头 (不映射), 成功 0 / 负错误码
int linux_elf_parse(linux_blob_t* b, linux_elf_info_t* out);
// Static PIE also has PT_DYNAMIC; only DT_NEEDED requires library loading.
int linux_elf_needs_libraries(linux_blob_t* b, const linux_elf_info_t* info);

// 装载 PT_LOAD 到目标地址空间 (调用方已切换到目标 pml4), 返回 entry 绝对地址
int linux_elf_map_segments(linux_blob_t* b, const linux_elf_info_t* info,
                           uint64_t base, uint64_t* out_entry);

#endif // LINUX_ELF_LOADER_H
