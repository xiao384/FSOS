// x11_resource.c - X11 资源 ID 分配与回收实现 (B1-T1)
//
// 维护全局资源表 g_x11_resources[], 线性扫描空闲槽分配。
// ID = X11_RESOURCE_ID_BASE | index, 通过低 28 位反查全局索引。
#include "x11_resource.h"
#include "syslog.h"
#include <stddef.h>

typedef struct {
    int      in_use;
    int      type;
    void*    data;
} x11_resource_entry_t;

static x11_resource_entry_t g_x11_resources[X11_RESOURCE_MAX];

uint32_t x11_resource_alloc(int type) {
    for (int i = 0; i < X11_RESOURCE_MAX; i++) {
        if (!g_x11_resources[i].in_use) {
            g_x11_resources[i].in_use = 1;
            g_x11_resources[i].type = type;
            g_x11_resources[i].data = 0;
            return X11_RESOURCE_ID_BASE | (uint32_t)i;
        }
    }
    syslog(SYSLOG_WARN, "[x11_res] 资源 ID 池已满");
    return 0;
}

void x11_resource_free(uint32_t id) {
    if (!X11_RESOURCE_IS_VALID_ID(id)) return;
    uint32_t idx = X11_RESOURCE_INDEX(id);
    if (!g_x11_resources[idx].in_use) return;
    g_x11_resources[idx].in_use = 0;
    g_x11_resources[idx].type = 0;
    g_x11_resources[idx].data = 0;
}

int x11_resource_valid(uint32_t id) {
    if (!X11_RESOURCE_IS_VALID_ID(id)) return 0;
    return g_x11_resources[X11_RESOURCE_INDEX(id)].in_use;
}

void x11_resource_bind(uint32_t id, void* data) {
    if (!X11_RESOURCE_IS_VALID_ID(id)) return;
    uint32_t idx = X11_RESOURCE_INDEX(id);
    if (!g_x11_resources[idx].in_use) return;
    g_x11_resources[idx].data = data;
}

void* x11_resource_get(uint32_t id) {
    if (!X11_RESOURCE_IS_VALID_ID(id)) return 0;
    uint32_t idx = X11_RESOURCE_INDEX(id);
    if (!g_x11_resources[idx].in_use) return 0;
    return g_x11_resources[idx].data;
}

int x11_resource_type(uint32_t id) {
    if (!X11_RESOURCE_IS_VALID_ID(id)) return 0;
    uint32_t idx = X11_RESOURCE_INDEX(id);
    if (!g_x11_resources[idx].in_use) return 0;
    return g_x11_resources[idx].type;
}

void x11_resource_reset(void) {
    for (int i = 0; i < X11_RESOURCE_MAX; i++) {
        g_x11_resources[i].in_use = 0;
        g_x11_resources[i].type = 0;
        g_x11_resources[i].data = 0;
    }
}