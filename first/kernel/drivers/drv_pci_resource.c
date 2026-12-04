// drv_pci_resource.c - K2-T7 32 项 PCI 资源表 (MMIO/IO 区间 + IRQ 线)。
#include "drv_pci_resource.h"

typedef struct {
    uint64_t base;
    uint32_t size;
    uint8_t  irq;
    uint8_t  bus;
    uint8_t  slot;
    uint8_t  func;
    uint8_t  kind;
    uint8_t  used;
} pci_res_t;

static pci_res_t g_res[PCI_RES_MAX];

static int overlap(uint64_t a, uint32_t asz, uint64_t b, uint32_t bsz) {
    if (!asz) asz = 1;
    if (!bsz) bsz = 1;
    return a < b + bsz && b < a + asz;
}

int pci_res_conflict(uint64_t base, uint32_t size, uint8_t irq, uint8_t kind) {
    for (int i = 0; i < PCI_RES_MAX; i++) {
        const pci_res_t* r = &g_res[i];
        if (!r->used) continue;
        if (kind == PCI_RES_IRQ) {
            if (r->kind == PCI_RES_IRQ && r->irq == irq) return 1;
            continue;
        }
        if (r->kind == PCI_RES_IRQ) continue;
        if (overlap(base, size, r->base, r->size)) return 1;
    }
    return 0;
}

int pci_res_reserve(uint64_t base, uint32_t size, uint8_t irq,
                    uint8_t bus, uint8_t slot, uint8_t func, uint8_t kind) {
    if (kind == PCI_RES_IRQ) {
        if (irq == 0 || irq == 0xFF) return -22;
    } else if (!base || !size) {
        return -22;
    }
    if (pci_res_conflict(base, size, irq, kind)) return -16;   /* -EBUSY */
    for (int i = 0; i < PCI_RES_MAX; i++) {
        if (g_res[i].used) continue;
        g_res[i].base = base;
        g_res[i].size = size ? size : 1;
        g_res[i].irq = irq;
        g_res[i].bus = bus;
        g_res[i].slot = slot;
        g_res[i].func = func;
        g_res[i].kind = kind;
        g_res[i].used = 1;
        return 0;
    }
    return -28;   /* -ENOSPC */
}

int pci_res_count(void) {
    int n = 0;
    for (int i = 0; i < PCI_RES_MAX; i++) if (g_res[i].used) n++;
    return n;
}