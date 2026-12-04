// pci.h - PCI 总线配置空间访问与设备枚举 (阶段: 联网支持)
//
// 用 0xCF8/0xCFC 配置空间机制 (PCI 兼容), 足以驱动 QEMU/VMware 的 e1000 等设备。
#ifndef PCI_H
#define PCI_H

#include <stdint.h>

#define PCI_ANY 0xFFFFu        // 通配 vendor/device

typedef struct {
    uint8_t  bus, slot, func;
    uint16_t vendor, device;
    uint8_t  revision, progif, subclass, class_code;
    uint8_t  header_type, irq;
} pci_dev_t;

uint32_t pci_read32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t off);
uint16_t pci_read16(uint8_t bus, uint8_t slot, uint8_t func, uint8_t off);
void     pci_write32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t off, uint32_t val);
void     pci_write16(uint8_t bus, uint8_t slot, uint8_t func, uint8_t off, uint16_t val);

// 遍历总线 0..255 的设备/功能; cb 返回非 0 可提前停止。返回遍历到的设备数。
int  pci_enum(int (*cb)(const pci_dev_t* dev, void* arg), void* arg);

// 查找首个匹配的设备; 返回 0 找到, -1 未找到
int  pci_find(uint16_t vendor, uint16_t device, pci_dev_t* out);

// 读第 index 个 BAR; 返回窗口基址 (IO 空间需 & ~3), *is_io 标志 IO 空间, *size 尽力探测。
// 失败返回 0。
uint64_t pci_bar(const pci_dev_t* dev, int index, int* is_io, uint32_t* size);

// 使能 Memory Space + IO Space + Bus Master (DMA)
// 返回 0 成功; -EBUSY = BAR/IRQ 与已登记设备冲突; -ENOSPC = 资源表满。
int pci_enable_device(const pci_dev_t* dev);

#endif // PCI_H
