// irq_nmi.h - K2-T4 NMI 处置
#ifndef IRQ_NMI_H
#define IRQ_NMI_H

#include <stdint.h>

typedef struct {
    uint32_t vector;
    uint64_t rip;
    uint64_t cs;
    uint64_t rsp;
    uint8_t  stack_top[64];
} nmi_frame_t;

void nmi_note(const nmi_frame_t* frame);
int  nmi_count(void);
int  nmi_set_threshold(int n);
int  nmi_threshold(void);

#endif // IRQ_NMI_H