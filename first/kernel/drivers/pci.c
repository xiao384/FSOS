// pci.c - PCI 配置空间访问 + 设备枚举 (0xCF8/0xCFC)
#include "pci.h"
#include "io.h"
#include "serial.h"

#define PCI_CFG_ADDR 0xCF8
#define PCI_CFG_DATA 0xCFC

static uint32_t cfg_addr(uint8_t bus, uint8_t slot, uint8_t func, uint8_t off) {
    return 0x80000000u | ((uint32_t)bus << 16) | ((uint32_t)(slot & 0x1F) << 11) |
           ((uint32_t)(func & 0x07) << 8) | (uint32_t)(off & 0xFC);
}

uint32_t pci_read32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t off) {
    outl(PCI_CFG_ADDR, cfg_addr(bus, slot, func, off));
    return inl(PCI_CFG_DATA);
}
void pci_write32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t off, uint32_t val) {
    outl(PCI_CFG_ADDR, cfg_addr(bus, slot, func, off));
    outl(PCI_CFG_DATA, val);
}
uint16_t pci_read16(uint8_t bus, uint8_t slot, uint8_t func, uint8_t off) {
    uint32_t v = pci_read32(bus, slot, func, (uint8_t)(off & 0xFC));
    return (uint16_t)((v >> ((off & 2) * 8)) & 0xFFFFu);
}
void pci_write16(uint8_t bus, uint8_t slot, uint8_t func, uint8_t off, uint16_t val) {
    uint8_t dword = (uint8_t)(off & 0xFC);
    int sh = (off & 2) * 8;
    uint32_t v = pci_read32(bus, slot, func, dword);
    v = (v & ~(0xFFFFu << sh)) | ((uint32_t)val << sh);
    pci_write32(bus, slot, func, dword, v);
}

int pci_enum(int (*cb)(const pci_dev_t* dev, void* arg), void* arg) {
    int n = 0;
    for (int bus = 0; bus < 256; bus++) {
        int any = 0;
        for (int slot = 0; slot < 32; slot++) {
            if (pci_read16((uint8_t)bus, (uint8_t)slot, 0, 0) == 0xFFFF) continue;
            any = 1;
            uint8_t hdr = (uint8_t)(pci_read32((uint8_t)bus, (uint8_t)slot, 0, 0x0C) >> 16);
            int nfunc = (hdr & 0x80) ? 8 : 1;
            for (int f = 0; f < nfunc; f++) {
                uint16_t v = pci_read16((uint8_t)bus, (uint8_t)slot, (uint8_t)f, 0);
                if (v == 0xFFFF) continue;
                pci_dev_t d;
                d.bus = (uint8_t)bus; d.slot = (uint8_t)slot; d.func = (uint8_t)f;
                d.vendor = v;
                d.device = (uint16_t)(pci_read32((uint8_t)bus, (uint8_t)slot, (uint8_t)f, 0) >> 16);
                uint32_t cc = pci_read32((uint8_t)bus, (uint8_t)slot, (uint8_t)f, 0x08);
                d.revision   = (uint8_t)cc;
                d.progif     = (uint8_t)(cc >> 8);
                d.subclass   = (uint8_t)(cc >> 16);
                d.class_code = (uint8_t)(cc >> 24);
                d.header_type = (uint8_t)(pci_read32((uint8_t)bus, (uint8_t)slot, (uint8_t)f, 0x0C) >> 16);
                d.irq = (uint8_t)(pci_read32((uint8_t)bus, (uint8_t)slot, (uint8_t)f, 0x3C) & 0xFF);
                n++;
                if (cb && cb(&d, arg)) return n;
            }
        }
        (void)any;
    }
    return n;
}

typedef struct { uint16_t vendor, device; pci_dev_t* out; int found; } find_ctx_t;
static int find_cb(const pci_dev_t* d, void* arg) {
    find_ctx_t* c = (find_ctx_t*)arg;
    if (c->vendor != PCI_ANY && d->vendor != c->vendor) return 0;
    if (c->device != PCI_ANY && d->device != c->device) return 0;
    *c->out = *d; c->found = 1; return 1;
}
int pci_find(uint16_t vendor, uint16_t device, pci_dev_t* out) {
    find_ctx_t c; c.vendor = vendor; c.device = device; c.out = out; c.found = 0;
    pci_enum(find_cb, &c);
    return c.found ? 0 : -1;
}

uint64_t pci_bar(const pci_dev_t* dev, int index, int* is_io, uint32_t* size) {
    uint8_t off = (uint8_t)(0x10 + index * 4);
    uint32_t orig = pci_read32(dev->bus, dev->slot, dev->func, off);
    if (orig == 0) return 0;
    int io = (orig & 1) ? 1 : 0;
    uint64_t base = (uint64_t)(orig & ~0xFu);
    if (!io && ((orig >> 1) & 3) == 2) {                 // 64 位 MMIO BAR
        uint32_t hi = pci_read32(dev->bus, dev->slot, dev->func, (uint8_t)(off + 4));
        base |= ((uint64_t)hi) << 32;
    }
    pci_write32(dev->bus, dev->slot, dev->func, off, 0xFFFFFFFFu);
    uint32_t mask = pci_read32(dev->bus, dev->slot, dev->func, off);
    pci_write32(dev->bus, dev->slot, dev->func, off, orig);
    if (io) mask &= 0xFFFFu;
    mask &= ~0xFu;
    uint32_t sz = mask ? (~mask + 1u) : 0;
    if (is_io) *is_io = io;
    if (size) *size = sz;
    serial_debug_putc('[');
    return base;
}

#include "drv_pci_resource.h"

int pci_enable_device(const pci_dev_t* dev) {
    for (int i = 0; i < 6; i++) {
        int is_io = 0;
        uint32_t size = 0;
        uint64_t base = pci_bar(dev, i, &is_io, &size);
        if (!base || !size) continue;
        if (pci_res_reserve(base, size, 0, dev->bus, dev->slot, dev->func,
                            is_io ? PCI_RES_IO : PCI_RES_MMIO) != 0) {
            serial_debug_puts("\r\n[pci] resource conflict\r\n");
            return -16;   /* -EBUSY */
        }
    }
    uint32_t irq_reg = pci_read32(dev->bus, dev->slot, dev->func, 0x3C);
    uint8_t irq = (uint8_t)(irq_reg & 0xFF);
    if (irq && irq != 0xFF) {
        if (pci_res_reserve(irq, 1, irq, dev->bus, dev->slot, dev->func,
                            PCI_RES_IRQ) != 0) {
            serial_debug_puts("\r\n[pci] irq conflict\r\n");
            return -16;
        }
    }
    uint16_t cmd = pci_read16(dev->bus, dev->slot, dev->func, 0x04);
    cmd |= 0x0001 | 0x0002 | 0x0004;      // IO Space | Memory Space | Bus Master
    pci_write16(dev->bus, dev->slot, dev->func, 0x04, cmd);
    return 0;
}
