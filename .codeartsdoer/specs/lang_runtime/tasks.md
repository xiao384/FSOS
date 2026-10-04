# lang_runtime 编码任务规划

> 对应需求规格：`.codeartsdoer/specs/lang_runtime/spec.md`
> 对应技术设计：`.codeartsdoer/specs/lang_runtime/design.md`
> 规划范围：① 回归基线（P1/P2/QEMU 启动）；② CINT 完整 C 子集解释器；③ JVM 完整 Java 子集解释器；④ Linuxulator 完善。模块加载链路（lang.c/module.c）、模块 ABI、磁盘布局、syscall 分发均复用既有实现，零改动。

## 1. 回归基线修复与启动验证

对应需求：spec 5.1.1、4.1、4.2、4.4。先修复构建与 IDE 工程断链，再建立 QEMU 可启动基线，是后续 3 项能力的验证前提。

### 1.1 修复模块链接 GB 级空洞产物（P1）
- [ ] **目标**：消除模块 PE ImageBase（默认 0x400000）与链接脚本 VMA（0x40000000 / 0x80000000）不一致导致的 GB 级空洞文件，使 `CINT.MOD`/`JVM.MOD` 收敛为 KB 级合理尺寸。
- [ ] **涉及文件**：`first/build-mingw.ps1`（模块链接命令 ~256 行；对照内核链接 184 行已带 `-Wl,--image-base,0`）
- [ ] **关键实现步骤**：① 将模块链接命令补齐为与内核链接同参：`g++ -nostdlib -nodefaultlibs -Wl,--image-base,0 -Wl,-mi386pep -T mod_<m>.ld -Wl,--gc-sections -Wl,--build-id=none -lgcc -o <elf> ...`；② 保持 `objcopy -O binary` 与 `patch_mod.py` 回填 size/crc32 流程不变；③ 任一步非零退出保持 `throw "Link module <m> failed"`。
- [ ] **验证方式**：执行 `powershell -File first/build-mingw.ps1` → `CINT.MOD`/`JVM.MOD` 为 KB 级（预期 < 64KB），`patch_mod.py` 无 MemoryError，产物首 8 字节 = `0x4F534D31` 且文件大小 = 头部 size 字段。

### 1.2 新增模块产物 2MB 体积守卫（P1）
- [ ] **目标**：在 `objcopy` 与 `patch_mod.py` 之间硬性拦截回归性空洞产物，构建失败给出明确错误而非内存溢出。
- [ ] **涉及文件**：`first/build-mingw.ps1`（模块构建段，`objcopy` 后、`patch_mod.py` 前，~259-262 行之间）
- [ ] **关键实现步骤**：① 对 cint/jvm 各模块在 `objcopy -O binary` 之后立即读取 `(Get-Item $mod).Length`；② 若 > 2MB 则 `throw "Module <名> size N exceeds 2MB guard"`；③ 守卫通过后打印 `-> <名>.MOD (N bytes, KB-scale ok)`，风格对齐现有 `kernel ends at LBA ...` 日志。
- [ ] **验证方式**：正常构建输出 KB-scale ok 日志；人为移除 `--image-base,0` 制造空洞产物时，构建立即中止并指明模块名与文件大小，不进入 `patch_mod.py`。

### 1.3 重建 first/CMakeLists.txt 引用真实源文件（P2）
- [ ] **目标**：修复 CMake 工程"文件不存在"断链，使 CLion 可配置、可构建、可调试 x64 长模式内核。
- [ ] **涉及文件**：`first/CMakeLists.txt`
- [ ] **关键实现步骤**：① NASM 目标改为 `-f win64 -d MINGW -d MINGW64`，汇编源引用 `kernel/core/start.asm`、`idt_asm.asm`、`syscall_asm.asm`；② C 标志改为 x64 链路参数（`-m64 -ffreestanding -nostdlib -fno-pie -fno-stack-protector -mgeneral-regs-only`）；③ `add_executable` 源列表按真实目录重列：kernel/core（kernel/user/syscall/sched/proc/paging/pmm/gdt/kheap/kstring/filesys/ramfs/elf/linux/perm/sysconf .c）、kernel/drivers（vga/kb/mouse/ata/idt/driver/gfx .c）、user（app/gui/terminal/wm/desktop.cpp/taskmgr/lang/module/editor/devstudio/filemgr/disktool/installer/cjk/pinyin/vm/vscode/cxx_runtime），加 `mp_port/mp_stub.c`；④ 补 include 路径（根目录 + `mp_port` + 三个源码目录）；⑤ 链接参数对齐 `-Wl,--image-base,0 -mi386pep -T linker.ld`。
- [ ] **验证方式**：CLion Reload CMake 无"文件不存在"类错误；syscall/sched/linux/pmm/elf/ramfs/gdt/paging 及 user 层文件全部进入工程索引。

### 1.4 QEMU 启动回归验证（FSOS_BOOT_OK 哨兵）
- [ ] **目标**：确认修复后构建产物可在 QEMU 以硬盘镜像启动并到达 GUI，作为后续全部解释器验证的基线。
- [ ] **涉及文件**：`first/image.img`（产物）、`first/bootcheck.py`（串口哨兵判读）
- [ ] **关键实现步骤**：① 完整执行 build-mingw.ps1（默认 x64）产出 boot.bin/loader.bin/kernel.bin/image.img；② 核对构建日志 `kernel ends at LBA N; data regions 3800+, image ... (ok)` 且 N < 3800；③ 执行 `qemu-system-x86_64 -drive file=image.img,format=raw,media=disk` 抓取串口。
- [ ] **验证方式**：串口出现 `FSOS_BOOT_OK`（bootcheck.py / verify_install.py 可自动判读），构建输出 `Build complete`。

## 2. CINT 模块填充（完整 C 子集解释器）

对应需求：spec 5.2.1、6.1、6.2。模块头、模块 ABI、加载/释放链路复用，仅填充 `modules/cint_mod.c` 内部三层（词法→语法→求值）并集成入口与哨兵。

### 2.1 实现 C 子集词法分析器
- [ ] **目标**：将用户源码转换为带行号的 token 流，作为语法分析输入。
- [ ] **涉及文件**：`first/modules/cint_mod.c`
- [ ] **关键实现步骤**：① 定义 token 类型：关键字（`int/if/else/while/for/return`）、标识符、十进制/十六进制整数常量、运算符（`+ - * / % ( ) { } = == != < > <= >= ; ,`）；② 跳过 `//` 行注释与 `/* */` 块注释及空白；③ 非法字符/数字越界时报带行号错误。
- [ ] **验证方式**：传入含注释、十六进制常量、全部运算符的合法 C 子集源码可完整 token 化；非法字符输出 `[cint] err <行>: <原因>`。

### 2.2 实现 C 子集递归下降语法分析器
- [ ] **目标**：将 token 流解析为 AST，拒绝子集外语法并定位到行。
- [ ] **涉及文件**：`first/modules/cint_mod.c`
- [ ] **关键实现步骤**：① 文法：`program → global_or_func*`、`func → type ID '(' params ')' block`、`block → '{' stmt* '}'`、`stmt → var_decl | if | while | for | return | expr ';'`；② 表达式按优先级递归下降（`|| → ==/!= → < <= > >= → + - → * / % → 一元负 → primary`）；③ 用户函数支持 0~4 个 `int` 形参、单 `int` 返回值，函数调用基于"已定义函数全集"前向解析。
- [ ] **验证方式**：合法程序构建 AST；缺分号、括号不匹配、子集外语句报含行号可读错误且不进入求值阶段。

### 2.3 实现 C 子集 AST 求值执行器
- [ ] **目标**：深度优先求值 AST，正确执行整型运算、变量、条件/循环、函数调用与内建输出。
- [ ] **涉及文件**：`first/modules/cint_mod.c`
- [ ] **关键实现步骤**：① 经 `sc->malloc` 分配解释器 arena（符号表固定容量：64 变量槽 + 16 函数槽，超限报错，保证 O(1) 且不越界）；② 块作用域变量生命周期正确；③ 运行时错误（除零/未定义函数等）报含行号可读信息并返回负值；④ 内建 `print(int)` / `println(int)` 经 `sc->putc`/`sc->puts` 输出；⑤ `module_entry` 退出前统一 `sc->free` 释放 arena。
- [ ] **验证方式**：循环累加、函数递归、条件分支等计算类源码输出与预期一致；除零报可读错误并安全退出（负值返回），内核继续稳定运行。

### 2.4 CINT 模块入口集成与哨兵
- [ ] **目标**：`module_entry` 串联 编译→运行→哨兵 全流程，满足按需加载/释放与入口标识规范。
- [ ] **涉及文件**：`first/modules/cint_mod.c`（module_entry 骨架，32 行演示扩容为完整解释器）
- [ ] **关键实现步骤**：① 运行开始打印 `== FSOS C/C++ 25 (cint module) ==`；② `src` 非空时执行编译+求值，`src` 为 NULL 时运行内置示例；③ 结束打印哨兵 `CINT_OK`；④ 任何错误打印 `[cint] err <行>: <原因>` 且返回负值（-1）。
- [ ] **验证方式**：GUI 桌面"运行 C/C++"（`user/wm.c` ACT_CC）或 DevStudio/编辑器传入源码 → 依次输出入口标识、执行结果、`CINT_OK`；返回后任务管理器无残留 c-demo 进程；未触发时无 c-demo 进程（按需零占用）。

## 3. JVM 模块填充（完整 Java 子集解释器）

对应需求：spec 5.3.1、6.2。与 CINT 同构（lexer→parser→eval），填充 `modules/jvm_mod.c`，复用模块加载链路。

### 3.1 实现 Java 子集词法分析器
- [ ] **目标**：将 Java 子集源码转换为带行号的 token 流。
- [ ] **涉及文件**：`first/modules/jvm_mod.c`
- [ ] **关键实现步骤**：① token 类型：关键字（`class/public/static/void/int/if/else/while/for/return/String[]`）、标识符、整数常量、运算符（`+ - * / % ( ) { } = == != < > <= >= ; , .`）；② 字符串字面量 `"..."` 识别（供 `System.out.println` 输出）；③ 非法字符带行号报错。
- [ ] **验证方式**：含类声明、main 方法、字符串字面量的合法源码 token 化完整；非法字符输出 `[jvm] err <行>: <原因>`。

### 3.2 实现 Java 子集递归下降语法分析器
- [ ] **目标**：解析 class 声明与静态方法，构建 AST 并要求存在 `main` 入口。
- [ ] **涉及文件**：`first/modules/jvm_mod.c`
- [ ] **关键实现步骤**：① 文法：`program → classDecl`、`classDecl → class ID '{' member* '}'`、`member → staticMethod`（`public static (int|void) ID '(' params ')' block`）；② 表达式按与 CINT 相同优先级下降；③ 缺失 `public static void main(String[] a)` 时报告编译错误；④ `System.out.println(<int|string>)` / `System.out.print(...)` 识别为输出语句。
- [ ] **验证方式**：合法 Java 子集程序构建 AST；无 main、类声明缺失、子集外语法报含行号可读错误。

### 3.3 实现 Java 子集 AST 求值执行器
- [ ] **目标**：从 `main` 启动解释执行，支持 int 局部变量、块作用域、条件/循环、具名静态方法调用与输出。
- [ ] **涉及文件**：`first/modules/jvm_mod.c`
- [ ] **关键实现步骤**：① 独立于 CINT 的解释器 arena（经 `sc->malloc`，方法符号表 16 槽 + 变量 64 槽）；② `System.out.println/print` 内建输出经 `sc->puts` 实现；③ 除零、未定义方法等运行时错误报含行号可读信息并返回负值；④ 退出前释放 arena。
- [ ] **验证方式**：循环累加、静态方法调用、字符串输出的 Java 子集源码结果与预期一致；运行时错误安全退出，内核稳定。

### 3.4 JVM 模块入口集成与哨兵
- [ ] **目标**：`module_entry` 串联 编译→运行→哨兵 全流程，满足入口标识与按需释放规范。
- [ ] **涉及文件**：`first/modules/jvm_mod.c`（module_entry 骨架，32 行演示扩容为完整解释器）
- [ ] **关键实现步骤**：① 运行开始打印 `== FSOS Java 26 SE (jvm module) ==`；② 编译+求值用户传入 Java 子集源码；③ 结束打印哨兵 `JVM_OK`；④ 错误打印 `[jvm] err <行>: <原因>` 并返回负值。
- [ ] **验证方式**：GUI"运行 Java"（`user/wm.c` ACT_JAVA）或 DevStudio/编辑器传入源码 → 依次输出入口标识、执行结果、`JVM_OK`；返回后任务管理器无残留 java-demo 进程；未触发时无 java-demo 进程。

## 4. Linuxulator 完善（per-process 隔离 + syscall 子集）

对应需求：spec 5.4.1、6.4；design 2.1.3-D。`linux_exec` 主干（ELF 校验/独立页表/RELATIVE/初始栈）已具备，重点补齐 per-process 内存上下文并复核加载与系统调用路径。

### 4.1 新增 per-process Linux 上下文（linux_ctx_t）
- [ ] **目标**：把 brk/mmap 游标从进程级全局静态（`linux.c` 的 `g_brk`/`g_mmap`）改为每 Linux 进程独立实例，支撑多进程互不干扰。
- [ ] **涉及文件**：`first/kernel/core/linux.c`（~212-213 行全局变量）、`first/kernel/core/linux.h`
- [ ] **关键实现步骤**：① 定义 `linux_ctx_t { uint64_t brk; uint64_t mmap_next; }`；② 提供 `linux_ctx_current()`（取当前 Linux 进程 ctx，无则返回 NULL）与 `linux_ctx_free_current()`（进程退出时回收）；③ `linux_exec` 成功创建进程后登记 ctx，初始化 brk=`LINUX_BASE+0x100000`、mmap_next=`MMAP_BASE`；④ `exit`/`exit_group` 路径回收 ctx。
- [ ] **验证方式**：同时启动多个 Linux 进程分别扩展内存，进程 A 的 brk/mmap 推进不影响进程 B（spec 5.4.1-3）。

### 4.2 brk/mmap syscall per-process 化
- [ ] **目标**：`linux_syscall` 的 brk(12)/mmap(9) 分支读写当前进程 ctx 游标而非全局静态，页映射仍作用于当前进程私有页表。
- [ ] **涉及文件**：`first/kernel/core/linux.c`（linux_syscall case 12 / case 9）
- [ ] **关键实现步骤**：① brk：以当前进程断点为初始值，`addr > brk` 时按 4KB 页执行 `paging_map_4k` + `pmm_alloc_frame` 并推进游标，返回新断点，`addr==0` 返回当前断点；② mmap：以当前进程 `mmap_next` 起递增分配匿名页并映射，返回基址并推进游标；③ ctx 缺失时安全返回（不影响非 Linux 进程）。
- [ ] **验证方式**：含 `brk`/`mmap` 内存扩展的测试 PIE 程序运行正常；多进程并发下映射区间不交叉，页表写入当前进程 CR3 正确。

### 4.3 ELF 校验、独立页表与 RELATIVE 重定位复核
- [ ] **目标**：复核 `linux_exec` 加载正确性与错误码区分度（design 匹配度 75%→100%），失败不崩溃。
- [ ] **涉及文件**：`first/kernel/core/linux.c`（linux_exec）
- [ ] **关键实现步骤**：① 错误码链复核：非 ELF / 非 ELFCLASS64 / 非 EM_X86_64 → -3；非 ET_DYN(PIE) → -4；`paging_clone_kernel` 失败 → -5；`pmm_alloc_frame` 耗竭 → -6；② 每个 PT_LOAD 段映射独立物理帧（`PG_USER|PG_RW`），p_filesz 拷入、p_memsz 其余清零；③ 切进程页表后遍历 DT_RELA 处理 `R_X86_64_RELATIVE`（`*loc = base + addend`）；④ 完成后恢复内核 CR3、释放 64KB 加载缓冲并创建 ring3 进程（`is_linux=1`）。
- [ ] **验证方式**：喂入非 ELF / 32 位 / 非 PIE 文件分别返回 -3/-3/-4 且串口提示原因、内核不崩溃（spec 5.4.1-2）；含数据指针/函数指针的静态 PIE 程序运行结果与本地一致（spec 5.4.1-4）。

### 4.4 标准初始栈与 18+ syscall 子集
- [ ] **目标**：按 Linux ABI 构造初始用户栈并以 `rsp%16==8` 进入程序；syscall 子集覆盖 spec 5.4.1-6 清单，未支持项返回 -ENOSYS。
- [ ] **涉及文件**：`first/kernel/core/linux.c`（linux_exec 栈构造 + linux_syscall）
- [ ] **关键实现步骤**：① 构造 argc=1、argv[0]="linux"、envp=NULL、auxv 含 AT_PAGESZ/AT_PHDR/AT_PHENT/AT_PHNUM/AT_ENTRY/AT_BASE/AT_RANDOM/AT_NULL；② 用户栈指针满足 `rsp%16==8`；③ 复核 syscall 分支全清单：read(0)/write(1)/close(3)/fstat(5)/brk(12)/mmap(9)/rt_sigaction(13)/rt_sigprocmask(15)/access(21)/uname(63)/getpid(39)/gettid(186)/arch_prctl(158)/set_tid_address(218)/set_robust_list(273)/exit(60)/exit_group(231)；④ default 分支打印 `[linux] unhandled syscall N` 并返回 -38。
- [ ] **验证方式**：HELLO.ELF 输出（write(1,...)）在串口/GUI 可见、任务管理器出现 linux 进程（spec 5.4.1-1）；访问 argv[0] 与 AT_* auxv 的程序正确取到信息（spec 5.4.1-5）；`exit_group` 正确终止进程；触发子集外 syscall 见串口提示并返回 -38、内核稳定（spec 5.4.1-7）。

## 5. 集成验证与回归测试

对应需求：spec 4.2、design 2.4 验证方案。最后做端到端与全量回归收口。

### 5.1 CINT/JVM 端到端与健壮性验证
- [ ] **目标**：验证两个解释器模块在真实 GUI 链路上的按需加载、执行、释放、CRC 完整性校验与失败不崩溃。
- [ ] **涉及文件**：`first/image.img`、`first/tools/patch_mod.py`（构造 CRC 损坏样例）、`first/verify_install.py`
- [ ] **关键实现步骤**：① 通过桌面/DevStudio 传入计算类 C 与 Java 源码（循环累加/递归/条件分支），核对输出顺序（入口标识→结果→哨兵）；② 构造 CRC 损坏的 CINT.MOD/JVM.MOD（改 1 字节）写入 `LBA_MOD_CINT`/`LBA_MOD_JVM` 验证拒绝执行；③ 传入子集外语法/除零源码验证可读错误与负返回值。
- [ ] **验证方式**：输出流依次出现 `== FSOS C/C++ 25 (cint module) ==`/`CINT_OK` 与 `== FSOS Java 26 SE (jvm module) ==`/`JVM_OK`；CRC 损坏时输出 `module CRC mismatch`（-6）且不执行；非法源码报错后系统稳定、任务管理器无残留进程（spec 5.2.1-2/3/4/5/6、5.3.1-2/3/4/5/6）。

### 5.2 Linuxulator 多进程隔离与错误协议验证
- [ ] **目标**：验证 Linux 程序加载运行、进程隔离与错误码语义。
- [ ] **涉及文件**：`first/HELLO.ELF`（`tools/gen_linux_hello.py` 生成）、`first/kernel/core/linux.c`
- [ ] **关键实现步骤**：① Ctrl+Alt+L 运行 HELLO.ELF，观察任务管理器出现 linux 进程与程序输出；② 连续多次触发/多进程并发启动，验证 brk/mmap 游标互相独立；③ 使用非法 ELF（非 ELF/32 位/非 PIE 文件）验证错误码路径。
- [ ] **验证方式**：write(1,...) 输出可见；多进程互不干扰、进程退出后无残留；非法文件分别返回 -2/-3/-4 且不崩溃；未知 syscall 返回 -38（spec 5.4.1-1/2/3/7、5.4.3）。

### 5.3 全量回归收口
- [ ] **目标**：对四项能力做最终一体化回归，形成可复现的可启动基线与产物。
- [ ] **涉及文件**：`first/build-mingw.ps1`、`first/bootcheck.py`、`first/layout.h`
- [ ] **关键实现步骤**：① 全新环境执行 `powershell -File build-mingw.ps1`（默认 x64）；② 核对构建完整性：`Build complete`、产物五件套（boot.bin/loader.bin/kernel.bin/image.img + 双 MOD）、布局守卫日志 `kernel ends at LBA N<3800`、模块 KB-scale ok 日志；③ QEMU 启动抓取哨兵链：`FSOS_BOOT_OK` → 手动触发解释器（`CINT_OK`/`JVM_OK`）与 Linux 程序输出。
- [ ] **验证方式**：构建零失败；QEMU 串口出现 `FSOS_BOOT_OK`；解释器与 Linux 各哨兵齐全；异常路径（CRC 损坏/非法源码/未知 syscall）均不导致内核崩溃；`layout.h` 为磁盘布局唯一权威定义，构建脚本与内核引用一致（spec 4.4-1）。