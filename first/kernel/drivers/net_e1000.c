// net_e1000.c - Intel 82540EM/82545EM/82574L (e1000) 网卡驱动 (轮询模式)
//
// VMware 与 QEMU 都提供 e1000, 因此选它作为 FSOS 的默认网卡。
// MMIO BAR0 位于物理地址空间, 内核恒等映射 (0~4GB supervisor) 可直接访问。
// 收发缓冲用 kmalloc (内核堆同样恒等映射) -> 虚拟地址即 DMA 物理地址。
#include "net.h"
#include "pci.h"
#include "kheap.h"
#include "serial.h"
#include "io.h"
#include "paging.h"
#include "cpu.h"

// ---- 寄存器 (相对 BAR0) ----
#define R_CTRL      0x0000
#define R_STATUS    0x0008
#define R_EERD      0x0014
#define R_IMC       0x00D8
#define R_RCTL      0x0100
#define R_TCTL      0x0400
#define R_TIPG      0x0410
#define R_TDBAL     0x3800
#define R_TDBAH     0x3804
#define R_TDLEN     0x3808
#define R_TDH       0x3810
#define R_TDT       0x3818
#define R_RDBAL     0x2800
#define R_RDBAH     0x2804
#define R_RDLEN     0x2808
#define R_RDH       0x2810
#define R_RDT       0x2818
#define R_MTA       0x5200
#define R_RAL       0x5400
#define R_RAH       0x5404

#define CTRL_RST    0x04000000u
#define CTRL_SLU    0x00000040u
#define CTRL_ASDE   0x00000020u
#define TCTL_EN     0x00000002u
#define TCTL_PSP    0x00000008u
#define RCTL_EN     0x00000002u
#define RCTL_BAM    0x00008000u
#define RCTL_SECRC  0x04000000u
#define RCTL_UPE    0x00000008u
#define RCTL_MPE    0x00000010u
#define TX_CMD_EOP  0x01
#define TX_CMD_IFCS 0x02
#define TX_CMD_RS   0x08
#define DD          0x01u
#define EOP         0x02u

#define NRX 32
#define NTX 8
#define RXBUF_SZ 2048
#define TXBUF_SZ 2048

typedef struct { uint64_t addr; uint16_t len; uint8_t cso, cmd, status, css; uint16_t special; } __attribute__((packed)) e1000_txd_t;
typedef struct { uint64_t addr; uint16_t len; uint16_t csum; uint8_t status, errors; uint16_t special; } __attribute__((packed)) e1000_rxd_t;

static volatile uint32_t* g_mmio;
static volatile e1000_txd_t* g_tx;  static uint8_t* g_txbuf;
static volatile e1000_rxd_t* g_rx;  static uint8_t* g_rxbuf;
static int g_tx_cur, g_rx_cur;
static netdev_t g_dev;

static inline uint32_t mm_r(uint32_t off) { return g_mmio[off / 4]; }
static inline void     mm_w(uint32_t off, uint32_t v) { g_mmio[off / 4] = v; }

// 初始化发生在开中断之前，不能 sleep_ms。使用 PIT 通道 2 的硬件计时，
// 不再假设固定次数的 CPU 空循环等于网卡需要的复位时间。
static int e1000_delay_ms(unsigned ms) {
    if (!ms || ms > 50) return -1;
    uint16_t count=(uint16_t)((1193182u*ms+999u)/1000u);
    uint8_t saved=inb(0x61);
    outb(0x61,(uint8_t)(saved & ~3u));
    outb(0x43,0xB0); // channel 2, lo/hi, one-shot, binary
    outb(0x42,(uint8_t)count); outb(0x42,(uint8_t)(count>>8));
    outb(0x61,(uint8_t)((saved & ~2u)|1u));
    int done=0;
    for (unsigned i=0;i<10000000u;i++) {
        if (inb(0x61)&0x20) { done=1; break; }
        __asm__ volatile("pause");
    }
    outb(0x61,saved); // 保持扬声器开关，不启动声音
    return done ? 0 : -1;
}

static int e1000_mac_valid(const uint8_t mac[6]) {
    if (mac[0]&1) return 0;
    unsigned any=0; for (int i=0;i<6;i++) any|=mac[i];
    return any != 0;
}

static int e1000_read_mac(uint16_t device) {
    uint32_t ral=mm_r(R_RAL), rah=mm_r(R_RAH);
    for (int i=0;i<4;i++) g_dev.mac[i]=(uint8_t)(ral>>(8*i));
    g_dev.mac[4]=(uint8_t)rah; g_dev.mac[5]=(uint8_t)(rah>>8);
    if (e1000_mac_valid(g_dev.mac)) return 0;
    // 某些固件未把永久地址留在 RAL/RAH；读取 EEPROM 的前三个字。
    unsigned shift=device==0x10D3 ? 2u : 8u;
    uint32_t done=device==0x10D3 ? 2u : 0x10u;
    for (unsigned word=0;word<3;word++) {
        mm_w(R_EERD,1u|(word<<shift));
        uint32_t value=0;
        for (int attempt=0;attempt<20;attempt++) {
            value=mm_r(R_EERD); if (value&done) break;
            if (e1000_delay_ms(1)) return -1;
        }
        if (!(value&done)) return -1;
        g_dev.mac[word*2]=(uint8_t)(value>>16); g_dev.mac[word*2+1]=(uint8_t)(value>>24);
    }
    return e1000_mac_valid(g_dev.mac) ? 0 : -1;
}

static int e1000_send(const void* frame, int len) {
    if (!g_mmio || !frame || len <= 0 || len > TXBUF_SZ || !(mm_r(R_STATUS) & 0x02u)) return -1;
    int i = g_tx_cur;
    // 上一个使用者是否已完成 (DD)
    for (int spin = 0; spin < 200000 && !(g_tx[i].status & DD); spin++) { }
    if (!(g_tx[i].status & DD)) return -1;  // DMA 仍占用该槽，不能覆盖未发送的数据
    uint64_t irq=irq_save();
    i=g_tx_cur;
    if (!(g_tx[i].status & DD)) { irq_restore(irq); return -1; }
    for (int k = 0; k < len; k++) g_txbuf[i * TXBUF_SZ + k] = ((const uint8_t*)frame)[k];
    g_tx[i].addr   = (uint64_t)(uintptr_t)&g_txbuf[i * TXBUF_SZ];
    g_tx[i].len    = (uint16_t)len;
    g_tx[i].cso    = 0;
    g_tx[i].cmd    = TX_CMD_EOP | TX_CMD_IFCS | TX_CMD_RS;
    g_tx[i].status = 0;
    __asm__ volatile("" ::: "memory");
    g_tx_cur = (i + 1) % NTX;
    mm_w(R_TDT, (uint32_t)g_tx_cur);
    irq_restore(irq);
    return 0;
}

static int e1000_poll(void) {
    if (!g_mmio) return 0;
    g_dev.link_up = (mm_r(R_STATUS) & 0x02u) ? 1 : 0;
    int done = 0;
    for (int guard = 0; guard < NRX; guard++) {
        volatile e1000_rxd_t* d = &g_rx[g_rx_cur];
        if (!(d->status & DD)) break;
        int len = d->len;
        if ((d->status & EOP) && !d->errors && len >= 14 && len <= RXBUF_SZ)
            net_rx_frame(&g_rxbuf[g_rx_cur * RXBUF_SZ], len);
        d->status = 0;
        __asm__ volatile("" ::: "memory");
        g_rx_cur = (g_rx_cur + 1) % NRX;
        mm_w(R_RDT, (uint32_t)((g_rx_cur + NRX - 1) % NRX));
        done++;
    }
    return done;
}

// I217 (153A) requires a different PHY/NVM initialization path; do not claim it.
static const uint16_t k_e1000_ids[] = { 0x100E, 0x100F, 0x10D3, 0x1010, 0x1004 };

int net_e1000_init(void) {
    if (g_dev.present) return 0; // 不能在 DMA 运行时重新分配并泄漏描述符
    pci_dev_t dev; int found = -1;
    for (unsigned k = 0; k < sizeof(k_e1000_ids) / sizeof(k_e1000_ids[0]); k++) {
        if (pci_find(0x8086, k_e1000_ids[k], &dev) == 0) { found = (int)k; break; }
    }
    if (found < 0) { serial_debug_putc('N'); return -1; }

    // 探测 BAR 大小时暂停地址译码和总线主控，避免探测值被当成真实映射。
    uint16_t command=pci_read16(dev.bus,dev.slot,dev.func,0x04);
    pci_write32(dev.bus,dev.slot,dev.func,0x04,command & ~7u);
    int is_io = 0; uint32_t bar_sz = 0;
    uint64_t bar = pci_bar(&dev, 0, &is_io, &bar_sz);
    pci_write32(dev.bus,dev.slot,dev.func,0x04,command);
    if (bar == 0 || is_io || bar > 0xFFFF0000ULL || (bar_sz && bar_sz<0x6000u)) return -2;
    // MMIO 必须不可缓存。覆盖寄存器所在的大页；不依赖固件 MTRR 恰好配置正确。
    uint64_t mm_base=bar & ~0x1FFFFFULL;
    if (paging_map_2m(mm_base,mm_base,PG_PRESENT | PG_RW | 0x18u) != 0) return -2;
    uint64_t mm_last=(bar+0xFFFFu) & ~0x1FFFFFULL;
    if (mm_last!=mm_base && paging_map_2m(mm_last,mm_last,PG_PRESENT | PG_RW | 0x18u) != 0) return -2;
    g_mmio = (volatile uint32_t*)(uintptr_t)(bar & ~0xFu);
    (void)pci_enable_device(&dev);
    if ((pci_read16(dev.bus,dev.slot,dev.func,0x04)&6u)!=6u) { g_mmio=0; return -2; }

    mm_w(R_IMC, 0xFFFFFFFFu);                 // 屏蔽全部中断 (纯轮询)
    mm_w(R_RCTL,0); mm_w(R_TCTL,0); (void)mm_r(R_STATUS);
    if (e1000_delay_ms(10)) { g_mmio=0; return -2; }
    mm_w(R_CTRL, mm_r(R_CTRL) | CTRL_RST);
    (void)mm_r(R_STATUS); // flush posted MMIO writes
    if (e1000_delay_ms(10) || (mm_r(R_CTRL) & CTRL_RST)) { g_mmio=0; return -2; }

    mm_w(R_IMC, 0xFFFFFFFFu);
    mm_w(R_CTRL, (mm_r(R_CTRL) & ~(0x00001800u | 0x80000000u)) | CTRL_SLU | CTRL_ASDE);
    for (int i = 0; i < 128; i++) mm_w(R_MTA + i * 4, 0);

    if (e1000_read_mac(dev.device)) { g_mmio=0; return -4; }
    uint32_t ral=(uint32_t)g_dev.mac[0]|((uint32_t)g_dev.mac[1]<<8)|((uint32_t)g_dev.mac[2]<<16)|((uint32_t)g_dev.mac[3]<<24);
    uint32_t rah=(uint32_t)g_dev.mac[4]|((uint32_t)g_dev.mac[5]<<8);
    mm_w(R_RAL, ral); mm_w(R_RAH, (rah & 0xFFFFu) | 0x80000000u);   // AV=1

    g_tx = (e1000_txd_t*)kmalloc(sizeof(e1000_txd_t) * NTX);
    g_rx = (e1000_rxd_t*)kmalloc(sizeof(e1000_rxd_t) * NRX);
    g_txbuf = (uint8_t*)kmalloc(TXBUF_SZ * NTX);
    g_rxbuf = (uint8_t*)kmalloc(RXBUF_SZ * NRX);
    if (!g_tx || !g_rx || !g_txbuf || !g_rxbuf || ((uintptr_t)g_tx & 15) || ((uintptr_t)g_rx & 15)) {
        kfree((void*)g_tx); kfree((void*)g_rx); kfree(g_txbuf); kfree(g_rxbuf);
        g_tx=0;g_rx=0;g_txbuf=0;g_rxbuf=0;g_mmio=0; return -3;
    }
    for (int i = 0; i < NTX; i++) { g_tx[i].addr = 0; g_tx[i].len=0; g_tx[i].cso=0; g_tx[i].css=0; g_tx[i].special=0; g_tx[i].status = DD; g_tx[i].cmd = 0; }
    for (int i = 0; i < NRX; i++) {
        g_rx[i].addr = (uint64_t)(uintptr_t)&g_rxbuf[i * RXBUF_SZ];
        g_rx[i].status = 0; g_rx[i].len = 0; g_rx[i].errors=0; g_rx[i].csum=0; g_rx[i].special=0;
    }
    g_tx_cur = 0; g_rx_cur = 0;

    mm_w(R_TDBAL, (uint32_t)(uintptr_t)g_tx);
    mm_w(R_TDBAH, (uint32_t)((uint64_t)(uintptr_t)g_tx >> 32));
    mm_w(R_TDLEN, sizeof(e1000_txd_t) * NTX);
    mm_w(R_TDH, 0); mm_w(R_TDT, 0);
    mm_w(R_TIPG, 10u | (8u << 10) | (6u << 20)); // 铜缆以太网帧间间隔
    mm_w(R_TCTL, TCTL_EN | TCTL_PSP | (0x10u << 4) | (0x40u << 12));

    mm_w(R_RDBAL, (uint32_t)(uintptr_t)g_rx);
    mm_w(R_RDBAH, (uint32_t)((uint64_t)(uintptr_t)g_rx >> 32));
    mm_w(R_RDLEN, sizeof(e1000_rxd_t) * NRX);
    mm_w(R_RDH, 0); mm_w(R_RDT, NRX - 1);
    mm_w(R_RCTL, RCTL_EN | RCTL_BAM | RCTL_SECRC);

    { const char* nm = "e1000"; int i = 0; for (; nm[i] && i < (int)sizeof(g_dev.name) - 1; i++) g_dev.name[i] = nm[i]; g_dev.name[i] = 0; }
    g_dev.present = 1;
    g_dev.wireless = 0;                            // 明确标记为有线网卡
    g_dev.link_up = (mm_r(R_STATUS) & 0x02u) ? 1 : 0;
    g_dev.send = e1000_send;
    g_dev.poll = e1000_poll;
    netdev_register(&g_dev);
    serial_debug_putc('E');
    return 0;
}
