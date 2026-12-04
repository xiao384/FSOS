; idt_asm.asm - ISR / IRQ 桩 (64 位长模式)
;
; 符号约定: x86_64-w64-mingw32 的 C 符号不加前导下划线,
;           ELF64 也不加, 故 IDT_DISPATCH 直接用 idt_dispatch。
bits 64
section .text

extern idt_dispatch
extern g_exc_cr2
extern g_exc_frame
extern g_exc_gpr
extern g_iret_dbg
extern sched_tick_isr          ; 阶段 2: 调度钩子
extern lapic_timer_handler     ; LAPIC 周期定时器 C 入口

; 宏: 无错误码的异常/IRQ (64 位异常栈: [RIP, CS, RFLAGS, RSP, SS])
; 入栈后: [vector, dummy, RIP, CS, RFLAGS, RSP, SS]
%macro ISR_NOERR 1
global isr%1
isr%1:
    push 0          ; dummy error code
    push %1         ; vector
    jmp isr_common
%endmacro

; 宏: 有错误码的异常
%macro ISR_ERR 1
global isr%1
isr%1:
    push %1         ; vector (error code 已在栈上, 位于其下)
    jmp isr_common
%endmacro

; 宏: IRQ (无错误码)
%macro IRQ 1
global irq%1
irq%1:
    push 0          ; dummy error code
    push %1 + 32    ; vector = irq + 32
    jmp isr_common
%endmacro

; 异常 0-31
ISR_NOERR 0
ISR_NOERR 1
ISR_NOERR 2
ISR_NOERR 3
ISR_NOERR 4
ISR_NOERR 5
ISR_NOERR 6
ISR_NOERR 7
ISR_ERR   8
ISR_NOERR 9
ISR_ERR   10
ISR_ERR   11
ISR_ERR   12
ISR_ERR   13
ISR_ERR   14
ISR_NOERR 15
ISR_NOERR 16
ISR_NOERR 17
ISR_NOERR 18
ISR_NOERR 19
ISR_NOERR 20
ISR_NOERR 21
ISR_NOERR 22
ISR_NOERR 23
ISR_NOERR 24
ISR_NOERR 25
ISR_NOERR 26
ISR_NOERR 27
ISR_NOERR 28
ISR_NOERR 29
ISR_NOERR 30
ISR_NOERR 31

; IRQ 0-15
IRQ 0
IRQ 1
IRQ 2
IRQ 3
IRQ 4
IRQ 5
IRQ 6
IRQ 7
IRQ 8
IRQ 9
IRQ 10
IRQ 11
IRQ 12
IRQ 13
IRQ 14
IRQ 15

; LAPIC 定时器向量 0xF0: 不经过 PIC, 直接调 C handler 后 iretq。
; 保存/恢复全部通用寄存器, 与 isr_common 的 ABI 一致。
global lapic_timer_isr
lapic_timer_isr:
    push rax
    push rcx
    push rdx
    push rbx
    push rbp
    push rsi
    push rdi
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15
    call lapic_timer_handler
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rdi
    pop rsi
    pop rbp
    pop rbx
    pop rdx
    pop rcx
    pop rax
    iretq

isr_common:
    ; 保存全部通用寄存器 (15 个)
    push rax
    push rcx
    push rdx
    push rbx
    push rbp
    push rsi
    push rdi
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15

    ; 栈: [r15..rax (15*8=120), vector, dummy/err, RIP, CS, RFLAGS, RSP, SS]
    ; vector 在 [rsp+120], RIP 在 [rsp+136], CS 在 [rsp+144], RFLAGS 在 [rsp+152]
    ; ---- 故障诊断捕获: 必须在装载 idt_dispatch 参数之前, 否则会破坏寄存器 ----
    ; 捕获完整中断帧 (vector/err/rip/cs/rflags/rsp/ss)。
    ; 注意: ring3 中断帧含 RSP/SS; ring0 中断无, 故这两项仅 ring3 有意义。
    lea r10, [rel g_exc_frame]
    mov rax, [rsp + 120]
    mov [r10 + 0], rax
    mov rax, [rsp + 128]
    mov [r10 + 8], rax
    mov rax, [rsp + 136]
    mov [r10 + 16], rax
    mov rax, [rsp + 144]
    mov [r10 + 24], rax
    mov rax, [rsp + 152]
    mov [r10 + 32], rax
    mov rax, [rsp + 160]
    mov [r10 + 40], rax
    mov rax, [rsp + 168]
    mov [r10 + 48], rax
    ; 捕获全部 15 个通用寄存器 (定位故障指令的操作数)
    lea r10, [rel g_exc_gpr]
    xor r11d, r11d
.gcopy:
    mov rax, [rsp + r11*8]
    mov [r10 + r11*8], rax
    inc r11d
    cmp r11d, 15
    jb .gcopy
    ; 捕获 #PF 故障线性地址 (CR2), 供 exception_dump 打印
    mov rax, cr2
    mov [rel g_exc_cr2], rax
    ; ---- 装载 idt_dispatch 参数 ----
    ; 注意: MinGW x64 使用 MS x64 ABI, 前 4 参数在 rcx/rdx/r8/r9 (不是 System V 的 rdi/rsi/rdx/rcx!)
    cld
    mov rbp, rsp
%ifdef MINGW64
    mov rcx, [rsp + 120]   ; 1st arg: vector
    mov rdx, [rsp + 136]   ; 2nd arg: eip (RIP)
    mov r8,  [rsp + 144]   ; 3rd arg: cs
    mov r9,  [rsp + 152]   ; 4th arg: eflags
%else
    mov rdi, [rsp+120]
    mov rsi, [rsp+136]
    mov rdx, [rsp+144]
    mov rcx, [rsp+152]
%endif
    ; 16 字节栈对齐 + 32 字节 shadow space (MS x64 ABI 要求)
    and rsp, ~0xF
    sub rsp, 32
    call idt_dispatch
    mov rsp, rbp

    ; ---- 阶段 2 调度钩子 ----
    ; sched_tick_isr(cur_rsp) -> 新栈帧 rsp (0=不切换)
    ; 此时 rsp=rbp=中断栈帧指针, 保存到 rcx 作参数
%ifdef MINGW64
    mov rcx, rbp
%else
    mov rdi, rbp
%endif
    and rsp, -16              ; 16 字节对齐
    sub rsp, 32               ; shadow space
    call sched_tick_isr
    mov rsp, rbp              ; 先恢复到当前中断栈帧
    test rax, rax
    jz  .no_sched
    mov rsp, rax              ; 切到新线程的栈帧
.no_sched:
    ; ---- 调度钩子结束 ----

    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rdi
    pop rsi
    pop rbp
    pop rbx
    pop rdx
    pop rcx
    pop rax

    add rsp, 16      ; 清理 vector + dummy/error code
    ; 捕获 iretq 目标帧 (供异常诊断): [rsp+0]=RIP [rsp+8]=CS [rsp+16]=RFLAGS [rsp+24]=RSP [rsp+32]=SS
    ; 注意 1: NASM 中分号是注释起始, 每条语句必须单独成行。
    ; 注意 2: 此处 15 个通用寄存器已全部弹回, 它们都属于被中断的上下文, 一个都不能破坏!
    ;         因此必须先把 rax 压栈保护, 用它做临时寄存器时按 +8 修正偏移, 最后 pop 还原。
    ;         否则每次中断返回都会覆盖被中断代码的 RAX —— 典型后果: 目标地址寄存器
    ;         被反复打回小值, 清零/拷贝循环耗时从毫秒级膨胀到分钟级 (表现为"卡死")。
    push rax
    mov rax, [rsp + 8]      ; 原 [rsp+0] = RIP
    mov [rel g_iret_dbg + 0], rax
    mov rax, [rsp + 16]     ; 原 [rsp+8] = CS
    mov [rel g_iret_dbg + 8], rax
    mov rax, [rsp + 24]     ; 原 [rsp+16] = RFLAGS
    mov [rel g_iret_dbg + 16], rax
    mov rax, [rsp + 32]     ; 原 [rsp+24] = RSP
    mov [rel g_iret_dbg + 24], rax
    mov rax, [rsp + 40]     ; 原 [rsp+32] = SS
    mov [rel g_iret_dbg + 32], rax
    pop rax
    iretq
