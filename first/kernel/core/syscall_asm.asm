; syscall_asm.asm - syscall 入口 (64 位长模式)
;
; 用户态执行 syscall 指令后 CPU 跳到此处:
;   进入时: rax = 系统调用号 (System V)
;           rdi/rsi = 前两个参数
;           rcx  = 用户返回 RIP (syscall 指令自动保存)
;           r11  = 用户 RFLAGS
;           rsp  = 用户栈 (syscall 不自动切换栈!)
;   因此这里必须手动切到内核栈, 返回前再切回并用 sysretq 返回 ring3。
;
; 参数映射 (System V -> MS x64 ABI):
;   num = rax -> rcx    a1 = rdi -> rdx    a2 = rsi -> r8
bits 64
section .text

    extern handle_syscall
    extern g_syscall_kernel_rsp

    global syscall_entry
syscall_entry:
    ; IF is masked by SFMASK. This scratch slot is consumed before C can
    ; re-enable interrupts; persistent state lives on each process kernel stack.
    mov [rel syscall_user_rsp], rsp
    mov rsp, [rel g_syscall_kernel_rsp]
    push qword [rel syscall_user_rsp]
    push r11
    push rcx
    ; fork/clone must preserve the caller's callee-saved register state.
    push rbx
    push rbp
    push r12
    push r13
    push r14
    push r15
    push r9
    push r8
    push r10
    push rdx
    push rsi
    push rdi
    cld
%ifdef MINGW64
    ; Seven C arguments: four registers, three stack slots, 32-byte shadow.
    ; Fifteen saved words leave RSP%16=8, so reserve 56 bytes before CALL.
    mov rcx, rax
    mov rdx, [rsp]
    mov r8, [rsp+8]
    mov r9, [rsp+16]
    sub rsp, 56
    mov rax, [rsp+80]
    mov [rsp+32], rax
    mov rax, [rsp+88]
    mov [rsp+40], rax
    mov rax, [rsp+96]
    mov [rsp+48], rax
    call handle_syscall
    add rsp, 56
%else
    mov rdi, rax
    mov rsi, [rsp]
    mov rdx, [rsp+8]
    mov rcx, [rsp+16]
    mov r8, [rsp+24]
    mov r9, [rsp+32]
    sub rsp, 8
    mov rax, [rsp+48]
    mov [rsp], rax
    call handle_syscall
    add rsp, 8
%endif
    pop rdi
    pop rsi
    pop rdx
    pop r10
    pop r8
    pop r9
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbp
    pop rbx
    pop rcx
    pop r11
    pop rsp
    o64 sysret

section .bss
align 8
syscall_user_rsp: resq 1
section .text

; ============================================================
; 位置无关的用户态代码模板 (ring3 执行)
; 复制到 USER_CODE_BASE (0x20020000) 后执行, 不依赖任何绝对地址。
; 触发 SYS_WRITE_MSG(0) 输出消息后 pause 死循环。
; ============================================================
align 16
global user_code_template
user_code_template:
    xor rax, rax            ; num = 0 (SYS_NULL)
    syscall
.spin:
    pause
    jmp .spin
global user_code_template_end
user_code_template_end:

; ============================================================
; enter_ring3_test - 从 ring0 切换到 ring3 执行用户态代码
; 1. 把 user_code_template 复制到 USER_CODE_BASE (0x20020000, 用户空间)
; 2. iretq 跳到 USER_CODE_BASE, 栈设为 USER_STACK_TOP (0x20010000)
; ============================================================
global enter_ring3_test
enter_ring3_test:
    ; 1. 直接写机器码到 USER_CODE_BASE (0x20000000, 2MB 对齐)
    ;    xor rdi,rdi     = 48 31 FF        (a1 = 0, 消息索引)
    ;    mov rax,3       = 48 C7 C0 03 00 00 00  (SYS_WRITE_MSG)
    ;    syscall         = 0F 05
    ;    pause           = F3 90
    ;    jmp -2          = EB FC
    mov rdi, 0x20000000
    mov byte [rdi+0],  0x48
    mov byte [rdi+1],  0x31
    mov byte [rdi+2],  0xFF
    mov byte [rdi+3],  0x48
    mov byte [rdi+4],  0xC7
    mov byte [rdi+5],  0xC0
    mov byte [rdi+6],  0x03
    mov byte [rdi+7],  0x00
    mov byte [rdi+8],  0x00
    mov byte [rdi+9],  0x00
    mov byte [rdi+10], 0x0F
    mov byte [rdi+11], 0x05
    mov byte [rdi+12], 0xF3
    mov byte [rdi+13], 0x90
    mov byte [rdi+14], 0xEB
    mov byte [rdi+15], 0xFC

    ; 2. 构造 iretq 栈帧, 跳到用户代码
    push 0x1B               ; SS = 用户数据段 (0x18 | 3)
    push qword 0x20100000   ; RSP = 用户栈 (512MB+1MB)
    push qword 0x202        ; RFLAGS = IF=1
    push 0x23               ; CS = 用户代码段 (0x20 | 3)
    push qword 0x20000000   ; RIP = USER_CODE_BASE (2MB 对齐)
    iretq
