; crt0.asm - FSOS 用户态程序入口 (Phase 1: 独立用户态)
;
; 内核通过 iretq 进入 ring3 时:
;   RIP = ELF e_entry, RSP = 用户栈顶, RFLAGS = IF=1
; 这里按 System V ABI 建立调用 main 的环境, main 返回后以 SYS_EXIT 结束进程。
bits 64
section .text

global _start
extern main

_start:
    xor     rbp, rbp            ; 栈回溯终止
    and     rsp, -16            ; 16 字节对齐 (call 压栈后 main 入口满足 ABI)
    call    main                ; int main(void)
    mov     edi, eax            ; 返回值 -> 退出码
    mov     eax, 4              ; SYS_EXIT
    syscall
.hang:
    hlt                         ; SYS_EXIT 不返回; 兜底防止跑飞
    jmp     .hang
