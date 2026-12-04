// x11_resource.h - X11 资源 ID 分配与回收 (B1-T1)
//
// X11 协议中 Window/GC/Pixmap/Atom/Font 等资源用 32 位 ID 标识。
// 本模块维护全局资源表, 提供 ID 分配/回收/查询/绑定接口。
// ID 格式: ID = X11_RESOURCE_ID_BASE | index (index 为全局表下标)
// 基址 0x40000000 确保 ID 非 0 (X11 协议中 0 = None), 且与 client_mask<<29 兼容。
#ifndef X11_RESOURCE_H
#define X11_RESOURCE_H

#include <stdint.h>

// X11 资源类型
enum {
    X11_RES_WINDOW  = 1,
    X11_RES_GC      = 2,
    X11_RES_PIXMAP  = 3,
    X11_RES_ATOM    = 4,
    X11_RES_FONT    = 5
};

// 资源 ID 基址与容量
#define X11_RESOURCE_ID_BASE   0x40000000u
#define X11_RESOURCE_MAX       4096

// ID <-> index 转换宏
#define X11_RESOURCE_INDEX(id)     ((id) & 0x0FFFFFFFu)
#define X11_RESOURCE_IS_VALID_ID(id) \
    ((id) >= X11_RESOURCE_ID_BASE && \
     (id) < (X11_RESOURCE_ID_BASE + X11_RESOURCE_MAX))

// 分配一个指定类型的资源 ID, 返回 0 表示失败 (池满)
uint32_t x11_resource_alloc(int type);

// 回收资源 ID, 无效 ID 静默忽略
void x11_resource_free(uint32_t id);

// 查询 ID 是否在用
int x11_resource_valid(uint32_t id);

// 绑定/查询内部数据指针
void  x11_resource_bind(uint32_t id, void* data);
void* x11_resource_get(uint32_t id);

// 查询资源类型 (无效返回 0)
int x11_resource_type(uint32_t id);

// 重置全部资源 (测试/初始化用)
void x11_resource_reset(void);

#endif // X11_RESOURCE_H