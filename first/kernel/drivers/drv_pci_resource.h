// drv_pci_resource.h - K2-T7 PCI 资源冲突表
#ifndef DRV_PCI_RESOURCE_H
#define DRV_PCI_RESOURCE_H

#include <stdint.h>

#define PCI_RES_MAX 32

typedef enum {
    PCI_RES_MMIO = 0,
    PCI_RES_IO,
    PCI_RES_IRQ
} pci_res_kind_t;

int pci_res_reserve(uint64_t base, uint32_t size, uint8_t irq,
                    uint8_t bus, uint8_t slot, uint8_t func, uint8_t kind);
int pci_res_conflict(uint64_t base, uint32_t size, uint8_t irq, uint8_t kind);
int pci_res_count(void);

#endif // DRV_PCI_RESOURCE_H