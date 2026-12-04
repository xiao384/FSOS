; iso_boot.asm - El Torito No-Emulation 引导加载器 (小体积)
;
; 关键约束: SeaBIOS 的 no-emulation 引导只能把引导镜像载入常规内存(<1MB),
; 因此绝不能把 2.8MB 的内核(含内嵌 image.img)整体 %incbin 进本镜像——大镜像
; 会被 BIOS 直接拒绝(启动无任何输出)。
;
; 本加载器自身 < 64KB, 由 no-emulation 正常载入 0x7C00 (段 0x07C0)。随后:
;   1. 开 A20, 用 int10h 拷贝 8x8 字体到 0xB0000 (实模式, 依赖 BIOS);
;   2. 用 int13h 扩展读(AH=0x42, LBA 以 2048 字节扇区计)读到 0x10000;
;   3. 每块通过保护模式搬到 0x100000+, 再经 16 位段安全退回实模式;
;   4. 建 4 级页表, 进 64 位长模式, 跳 KERNEL_ENTRY。
;
; 构建时由 tools/build_iso.py (_assemble_iso_boot) 注入:
;   KERNEL_ENTRY : 内核入口 (64 位)
;   KERNEL_LBA   : kernel.bin 在 ISO 中的起始 LBA (2048 字节扇区)
;   KERNEL_SECT  : kernel.bin 占用的 ISO 扇区数 (ceil(size/2048))
bits 16
org 0x7C00

%ifndef KERNEL_ENTRY
  ; 仅兜底: 正式构建由 build_iso.py 用 nm 解析 _start 后经 -d 注入。
  ; 三处兜底默认值必须一致 (loader.asm / 本文件 / uefi/main.c) = 0x100020。
  %define KERNEL_ENTRY 0x100020
%endif
%ifndef KERNEL_LBA
  %define KERNEL_LBA 0
%endif
%ifndef KERNEL_SECT
  %define KERNEL_SECT 1
%endif

; 低位暂存区 (int13h 的 DAP 只能用 段:偏移 寻址, 最大约 1.1MB)
STAGE_SEG  equ 0x1000            ; 0x1000:0x0000 = 物理 0x10000
STAGE_OFF  equ 0x0000
CHUNK_SECT equ 32                ; 每次 32 扇区 = 64KB

; ---- 调试: 同时输出到 QEMU 0xE9 调试端口与 COM1 (VMware 串口 0x3F8) ----
; 注意: NASM 中 `;` 是注释符, 因此不能用 `%define MARK(c) a; b` 的形式,
; 必须用 %macro 才能包含多条指令。
%macro MARK 1
    pushf                      ; 调试输出不得改写 int13h 返回的 CF
    push dx
    push cx
    push ax
    mov al, %1
    out 0xE9, al                ; QEMU -debugcon 可捕获
    mov cx, 0x1000              ; 超时计数, 避免 COM1 未初始化时死等
    mov dx, 0x3FD               ; COM1 LSR
%%wait:
    in al, dx
    test al, 0x20               ; THRE 空?
    jnz %%send
    dec cx
    jnz %%wait
    jmp %%done                  ; 超时: 跳过 COM1 输出
%%send:
    mov dx, 0x3F8               ; COM1 THR
    mov al, %1
    out dx, al
%%done:
    pop ax
    pop cx
    pop dx
    popf
%endmacro

start:
    cli
    cld
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    mov [boot_drv], dl          ; 保存 BIOS 传入的启动盘号(CD-ROM)
    MARK 0x31                   ; '1' iso_boot 启动

    ; ---- 显式作废低内存引导信息块 (0x6400 显示块 / 0x6420 e820 总量 / 0x6600 模式表计数) ----
    ; 内核 gfx_init() 会无条件读取物理 0x6400: magic=='VBE2' -> 走 VBE LFB 路径,
    ; magic=='GFXL' -> 走 UEFI GOP 路径 (见 kernel/drivers/gfx.c 与 boot/uefi/efi.h)。
    ; 本加载器既不做 VBE 探测, 也不产出 GOP 信息, 若不显式清零, 该处由 SeaBIOS
    ; 留下的低内存残留完全可能碰巧等于这两个 magic 之一 -> 内核会拿着一个伪造的
    ; 分辨率/帧缓冲地址去画屏 -> 页故障或花屏。写 0 使 magic 校验必然失败, 内核
    ; 确定性回退 mode13h (与 BIOS loader.asm 探测失败时的行为完全一致)。
    ; 0x6600 是 VBE 模式表项数 (gfx.c GFX_MODE_COUNT_ADDR), 本路径不发布模式表。
    ; 0x6420/0x6424 是内核无条件读取的"e820 物理内存总量"槽位 (kernel.c:136-140),
    ; 本路径不做 e820 探测, 同样清零 -> 内核的 ">=64MB 才采纳" 保护会确定性地忽略
    ; 它, 而不是把固件残留当成物理内存总量 (那会把内核堆上限压小)。
    mov dword [0x6400], 0       ; magic = 0 (既非 'VBE2' 也非 'GFXL')
    mov dword [0x6420], 0       ; e820 内存总量低 32 位 = 0
    mov dword [0x6424], 0       ; e820 内存总量高 32 位 = 0
    mov word  [0x6600], 0       ; VBE 模式表项数 = 0

%ifndef BISECT_NO_EARLY
    ; 开启 A20 (快速端口)
    in al, 0x92
    or al, 0x02
    out 0x92, al

    ; ---- 拷贝 VGA ROM 8x8 字体到 0xB0000 (必须在实模式下用 int10h) ----
    push es
    mov ax, 0x1130
    mov bh, 0x03
    int 0x10
    mov ax, es
    mov ds, ax
    mov si, bp
    mov ax, 0xB000
    mov es, ax
    xor di, di
    mov cx, 512
    rep movsw
    pop es
    xor ax, ax
    mov ds, ax
    mov es, ax
%endif
    MARK 0x32                   ; '2' 早期初始化完成

    ; BIOS 读盘只使用低位暂存区; 每块复制时才切换保护模式。
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    MARK 0x33                   ; '3' 实模式读盘准备完成
    MARK 0x61                   ; 'a' 进入 CD 读阶段

    ; 关键: 读取阶段必须关中断。PM<->RM 往返 (pm_copy_chunk 的 popf) 与 BIOS
    ; 调用可能把 IF 置回 1; 此时若发生中断, 其服务程序会破坏 BIOS int13h 的内部
    ; 状态 -> CD 读取永不返回 (挂死)。引导期一律 IF=0, BIOS 盘 I/O 走轮询。
    cli

    ; ---- 用 int13h 扩展读把 kernel.bin 读入 0x100000 (高位内存) ----
    xor ebx, ebx               ; 已读扇区数(相对 KERNEL_LBA)
    mov ecx, KERNEL_SECT
    mov dword [copy_off], 0    ; 已搬入高位内存的字节数
.load_loop:
    MARK 0x62                   ; 'b' 一次读迭代开始
    ; 本次扇区数 = min(CHUNK_SECT, ecx)
    MARK 0x21                   ; '!' 已过 'b'
    mov eax, CHUNK_SECT
    cmp ecx, eax
    jbe .last
    MARK 0x22                   ; '"' 走完整块分支
    mov word [pkt_count], CHUNK_SECT
    jmp .do
.last:
    MARK 0x23                   ; '#' 走尾块分支
    mov word [pkt_count], cx
.do:
    MARK 0x24                   ; '$' 到达 .do
    ; 包: LBA = KERNEL_LBA + ebx (缓冲字段固定为暂存区, 无需每轮重算)
    mov eax, KERNEL_LBA
    add eax, ebx
    mov [pkt_lba], eax
    MARK 0x25                   ; '%' LBA 已写入包
    ; int13h 扩展读到暂存区 STAGE_SEG:STAGE_OFF (盘号用 BIOS 传入并保存的值)
    mov si, pkt
    mov dl, [boot_drv]
    mov ah, 0x42
    MARK 0x4C                   ; 'L' 即将调用 int13h
    int 0x13
    MARK 0x4D                   ; 'M' int13h 已返回
    jc .read_fail
    MARK 0x63                   ; 'c' 一次读成功
    ; ---- 把暂存区里的本块搬到 0x100000 + copy_off ----
    ; int13h 的 DAP 缓冲是 段:偏移 远指针, 只能寻址常规内存, 所以先读到
    ; 0x10000, 再切进保护模式用 4GB 扁平段拷到 1MB 以上, 退回实模式读下一块。
    ; (不用 unreal 模式的 fs/gs: BIOS 允许在 int13h 中破坏 fs/gs,
    ;  跨 BIOS 调用依赖其隐藏描述符在 SeaBIOS/VMware 上表现不一致)
    movzx eax, word [pkt_count]
    mov [chunk_n], eax
    call pm_copy_chunk
    movzx eax, word [pkt_count]
    shl eax, 11                 ; * 2048 = 本次搬运字节数
    add [copy_off], eax
    MARK 0x65                   ; 'e' 本块已搬入高位内存
    ; 推进
    movzx eax, word [pkt_count]
    add ebx, eax
    sub ecx, eax
    jnz .load_loop
    MARK 0x34                   ; '4' 内核已从 CD 读入 0x100000
    MARK 0x64                   ; 'd' 即将进 PM
    jmp to_pm                   ; 全部读完并搬完, 进保护模式

.read_fail:
    MARK 0x46                   ; 'F' CD 读失败
    hlt

; ============================================================
; 保护模式小程序: 把暂存区 0x10000 处 chunk_n 个 2048 字节扇区
; 拷到 0x100000 + copy_off, 然后退回实模式返回调用者。
; 调用约定: 实模式下 call pm_copy_chunk, 内部自管 RM<->PM 切换。
; 清 PE 前先加载 D=0 的 16 位代码段和 B=0 的数据/栈段。
; ============================================================
bits 16
pm_copy_chunk:
    ; 必须保存/恢复通用寄存器: 内部 rep movsd 会改写 ecx/esi/edi,
    ; 而调用方用 ecx 记录剩余扇区数、ebx 记录已读扇区数。
    pushf
    pushad
    cli
    mov [save_sp], sp            ; 指向 pushad 帧顶, 返回时据此复原
    lgdt [gdt_ptr]
    mov eax, cr0
    or eax, 0x01
    mov cr0, eax
    jmp 0x08:.pmc
bits 32
.pmc:
    mov ax, 0x10                ; 4GB 扁平数据段 (base 0)
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov esp, 0x90000
    mov ecx, [chunk_n]
    shl ecx, 9                  ; chunk_n * 2048 / 4 = chunk_n * 512 (双字数)
    mov esi, 0x10000            ; 源: 暂存区 (STAGE_SEG:STAGE_OFF)
    mov edi, [copy_off]
    add edi, 0x100000           ; 目的: 内核加载基址 + 已搬运字节数
    cld
    rep movsd
    ; CR0.PE 清零不会替我们清除 CS.D/SS.B 的描述符缓存。
    ; 必须先在保护模式下加载 16 位段, 再执行实模式远跳。
    jmp 0x18:pmc16
bits 16
pmc16:
    mov ax, 0x20
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov eax, cr0
    and eax, ~0x01
    mov cr0, eax
    jmp 0x0000:pmc_rm
pmc_rm:
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, [save_sp]           ; 回到 pushad 帧顶
    popad
    popf                        ; 还原 IF 等标志
    ret

to_pm:
    ; ---- 进入 32 位保护模式, 建页表 -> 进长模式 ----
    lgdt [gdt_ptr]
    mov eax, cr0
    or eax, 0x01
    mov cr0, eax
    jmp 0x08:pm_start

; ============================================================
bits 32
pm_start:
    mov ax, 0x10                ; 4GB 数据段 (base 0, 扁平)
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov esp, 0x90000

    ; ---- 清零页表区 0x9000-0xEFFF (含 4 个 PD: PD0/PD1/PD2/PD3) ----
    ; 必须覆盖全部 4 个 PD (0xB000-0xF000), 否则 PD1~PD3 表项高 32 位残留
    ; 垃圾 -> 映射错乱 -> 开启分页后 #PF。
    cld
    xor eax, eax
    mov edi, 0x9000
    mov ecx, 0x6000 / 4       ; 24KB = 6144 dword, 覆盖 0x9000-0xEFFF
    rep stosd

    ; ---- 构建 4 级页表, 2MB 大页映射前 4GB ----
    ; 必须覆盖到 4GB 以包含 VMware SVGA 线性帧缓冲(高物理地址), 否则
    ; 内核访问 LFB 会 #PF -> 三连崩溃 (VMware: "tried to execute an invalid
    ; part of memory")。QEMU 的 std VGA 帧缓冲在 0xA0000(已覆盖), 不受影响。
    ;
    ; 权限约定 (三条引导路径必须完全一致, 勿单独修改本文件):
    ;   0 - 512MB  : supervisor (P+RW+PS       = 0x83) —— 内核代码/堆/栈
    ;   512MB - 1GB: user       (P+RW+US+PS    = 0x87) —— ring3 用户代码区
    ;                (paging.h: USER_SPACE_START = 0x20000000)
    ;   1GB - 4GB  : supervisor (0x83) —— 解释器模块窗口 + 帧缓冲等 MMIO
    ; 与 BIOS loader.asm:252-269 及 UEFI boot/uefi/main.c 的 PD 填充相同:
    ; 历史 bug 是本文件与 UEFI 路径把 512MB-1GB 也建成 supervisor, ring3 进程
    ; 一取指就页故障; 而中间层 (PML4/PDPT) 还必须带 US 位 —— x86 要求从 PML4
    ; 到叶子每一级都允许用户访问, 只给叶子置 US 是无效的。
    mov dword [0x9000], 0xA007  ; PML4[0] -> PDPT (P+RW+US)
    mov dword [0xA000], 0xB007  ; PDPT[0] -> PD0 (P+RW+US)  0~1GB
    mov dword [0xA008], 0xC007  ; PDPT[1] -> PD1 (P+RW+US)  1~2GB
    mov dword [0xA010], 0xD007  ; PDPT[2] -> PD2 (P+RW+US)  2~3GB
    mov dword [0xA018], 0xE007  ; PDPT[3] -> PD3 (P+RW+US)  3~4GB

    ; PD0 (0~1GB): 前 256 项 supervisor (0-512MB), 后 256 项 user (512MB-1GB)
    mov eax, 0x83               ; P + RW + PS(2MB 页) —— supervisor
    mov edi, 0xB000
    mov ecx, 256                ; 256 项 * 2MB = 512MB supervisor
.build_pd0_kern:
    mov [edi], eax
    add eax, 0x200000
    add edi, 8
    dec ecx
    jnz .build_pd0_kern
    mov eax, 0x20000000 | 0x87  ; 512MB 起, P + RW + US + PS —— user
    mov ecx, 256                ; 256 项 * 2MB = 512MB user
.build_pd0_user:
    mov [edi], eax
    add eax, 0x200000
    add edi, 8
    dec ecx
    jnz .build_pd0_user

    ; PD1~PD3 (1~4GB): 全 supervisor (模块窗口 + 帧缓冲等 MMIO)
    mov eax, 0x40000000 | 0x83  ; 1GB 起, supervisor
    mov edi, 0xC000
    mov ecx, 512*3             ; 3 个 PD * 512 项 = 覆盖 1~4GB
.build_pd_rest:
    mov [edi], eax
    add eax, 0x200000
    add edi, 8
    dec ecx
    jnz .build_pd_rest
    MARK 0x35                   ; '5' 页表构建完成

    ; ---- 启用长模式 ----
    mov eax, cr4
    or eax, 0x20                ; PAE
    mov cr4, eax
    mov ecx, 0xC0000080         ; EFER
    rdmsr
    or eax, 0x900               ; LME (bit8) + NXE (bit11)
    xor edx, edx
    wrmsr
    mov eax, 0x9000
    mov cr3, eax
    lgdt [gdt64_ptr]
    mov eax, cr0
    or eax, 0x80010001          ; PG | PE | WP
    mov cr0, eax
    MARK 0x36                   ; '6' 已开分页, 跳内核
    jmp far [pm64_far]

bits 64
pm64_start:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov rsp, 0x1D000000
    mov rax, KERNEL_ENTRY
    jmp rax

; m16:32 远指针: 先 32 位偏移, 后 16 位段选择子。
pm64_far:
    dd pm64_start
    dw 0x08

; ============================================================
; 读盘/复制使用的保护模式 GDT。
;   0x08    32 位代码, base 0
;   0x10    32 位数据, base 0, 4GB 限长 (扁平)
;   0x18    16 位代码, base 0, limit 0xFFFF (退回实模式)
;   0x20    16 位数据, base 0, limit 0xFFFF (退回实模式)
align 4
gdt:
    dq 0x0000000000000000
    dq 0x00CF9A000000FFFF        ; 0x08: 32-bit code, base 0, limit 4G
    dq 0x00CF92000000FFFF        ; 0x10: 32-bit data, base 0, limit 4G
    dq 0x00009A000000FFFF        ; 0x18: 16-bit code, base 0, limit 64K
    dq 0x000092000000FFFF        ; 0x20: 16-bit data, base 0, limit 64K
gdt_end:
gdt_ptr:
    dw gdt_end - gdt - 1
    dd gdt

; 与 BIOS loader 和 kernel/core/gdt.c 的 handoff ABI 一致。
; 内核重建 GDT 后第一次中断的 iretq 仍会使用进入内核时的 CS/SS,
; 所以此处必须使用内核选择子 0x08/0x10。
align 4
gdt64:
    dq 0x0000000000000000
    dq 0x00209A0000000000        ; 0x08: 64-bit kernel code
    dq 0x0000920000000000        ; 0x10: kernel data
gdt64_end:
gdt64_ptr:
    dw gdt64_end - gdt64 - 1
    dd gdt64

; ---- int13h 扩展读数据包 (16 字节) ----
pkt:
    db 0x10                      ; 包大小
    db 0
pkt_count:
    dw 32                        ; 本次读扇区数 (32*2048=64KB)
pkt_buf:
    ; !! DAP 的"传输缓冲"字段是 段:偏移 远指针(低字=偏移, 高字=段), 不是 32 位线性地址。
    ;    原先填 dd 0x00100000 会被解释为 偏移0x0000 段0x0010 -> 物理 0x100, 直接覆盖 IVT 死机。
    ;    这里用低位暂存区 0x1000:0x0000 = 物理 0x10000, 读后再搬去高位内存。
    dw 0x0000                    ; 偏移
    dw STAGE_SEG                 ; 段 (0x1000 -> 0x10000)
pkt_lba:
    dq 0                         ; LBA(2048 字节扇区); 高位初始化为 0

boot_drv db 0

; ---- 块加载搬运状态 (见 pm_copy_chunk) ----
align 4
copy_off dd 0                    ; 已搬入高位内存的字节数 (目的 = 0x100000 + copy_off)
chunk_n  dd 0                    ; 本次搬运的 2048 字节扇区数
save_sp  dw 0                    ; 进 PM 前保存的实模式 SP
