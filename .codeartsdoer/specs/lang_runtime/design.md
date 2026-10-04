# lang_runtime 技术设计文档

> 对应需求规格：`.codeartsdoer/specs/lang_runtime/spec.md`
> 设计范围：工程回归基线修复（P1/P2）、CINT 可加载模块解释器、JVM 可加载模块解释器、Linuxulator 完善、验证方案。

# 一、需求与存量功能关系分析

## 1.1 需求功能与存量功能对比

### 1.1.1 已实现功能

| 需求功能 | 存量功能 | 代码位置 | 匹配度 |
|---------|---------|---------|--------|
| 模块二进制 ABI（magic/version/entry_off/size/crc32，入口固定偏移 32） | `mod_header_t` 定义 + `patch_mod.py` 回填 size/crc32 | `first/user/mod_abi.h:28-36`、`first/tools/patch_mod.py:24-37` | 100% |
| 解释器按需加载框架（空闲零占用：读盘→校验→跳入口→运行后清零） | `lang_launch()` → `mod_load_run()` → `do_load()` 全链路 | `first/user/lang.c:72-91`、`first/user/module.c:101-161` | 100% |
| 模块窗口固定虚拟地址（CINT=0x40000000 / JVM=0x80000000）与磁盘 LBA | `module.h` VA/LBA 常量 + `layout.h` 权威定义 | `first/user/module.h:15-22`、`first/layout.h:46-48` | 100% |
| ring3 用户进程创建（独立内核栈、伪造 ring3 中断栈帧、独立页表） | `sched_create_user_process_ex()` | `first/kernel/core/sched.c:118-165` | 100% |
| Linux 兼容进程 syscall 转发链路（`syscall` 指令 → 按 is_linux 分发） | `handle_syscall()` 前导判断 + `sched_current_is_linux()` | `first/kernel/core/syscall.c:66-70`、`sched.c:245-247` | 100% |
| Linux ELF 加载主流程（ELF64/x86-64/ET_DYN 校验、独立页表、RELATIVE 重定位、初始用户栈、syscall 子集、-ENOSYS） | `linux_exec()` / `linux_syscall()` | `first/kernel/core/linux.c:90-205 / 215-296` | 75% |
| 启动哨兵 `FSOS_BOOT_OK`（QEMU 回归判定信号） | `serial_puts("FSOS_BOOT_OK")` | `first/kernel/core/kernel.c:126` | 100% |
| 内核结束 LBA 布局守卫（禁越界到数据/模块区） | 布局解析 + 越界 `throw` | `first/build-mingw.ps1:277-303` | 100% |
| GUI 触发入口：桌面按钮运行 C/C++/Java、Ctrl+Alt+L 运行 HELLO.ELF | `lang_launch` / `linux_exec` 调用点 | `first/user/wm.c:588-590,632,649` | 100% |
| 验证工具：QEMU 串口哨兵抓取 | `bootcheck.py` / `verify_install.py` | `first/bootcheck.py:10`、`first/verify_install.py:168` | 100% |

### 1.1.2 需要扩展的功能

| 需求功能 | 存量功能 | 差异说明 | 扩展方向 |
|---------|---------|---------|---------|
| 模块链接不产生 GB 级空洞（spec 5.1.1-2，P1） | 模块链接命令（`build-mingw.ps1:256`）仅 `-nostdlib -T ld -Wl,--gc-sections`，**缺 `--image-base,0`** | PE ImageBase 默认 0x400000，而链接脚本 VMA 为 0x40000000/0x80000000，`objcopy -O binary` 输出从 ImageBase 起算的地址空洞 → GB 级文件 → `patch_mod.py` MemoryError；内核链接（同文件 184 行）已带 `-Wl,--image-base,0`，模块未对齐 | 模块链接命令补齐 `-Wl,--image-base,0 -Wl,-mi386pep`，与内核链接保持同参数；此后 PE RVA == 链接脚本 VMA，blob 收敛为 KB 级 |
| 模块产物体积守卫（spec 4.1-2 / 5.1.1-2a） | 构建脚本无模块大小断言 | 模块文件大小放任自流，GB 级空洞文件直接进入 `patch_mod.py` | objcopy 后、`patch_mod.py` 前增加硬校验：文件大小 ≤ 模块体积上界（建议 2MB），超界即 `throw "CINT.MOD size N exceeds guard"` |
| CLion/CMake 工程可用性（spec 5.1.1-3，P2） | `first/CMakeLists.txt` 引用 `start.asm/kernel.c/vga.c/...` 于 `first/` 根目录 | 真实源码分布在 `kernel/core/`、`kernel/drivers/`、`user/`、`mp_port/`，当前引用全部落空 → CMake 配置报"文件不存在"；且现有 `-m32/elf32` 配置已落后于实际 x64 长模式内核 | 重建源文件列表按真实目录引用；编译/汇编/链接参数与 `build-mingw.ps1` x64 链路对齐（`-m64`、NASM `win64`、`-Wl,-mi386pep`、`--image-base,0`），保证 CLion 可配置、可构建、可调试 |
| CINT 源码子集解释执行（spec 5.2.1-2，骨架→完整） | `modules/cint_mod.c` 仅内置 6*7 演示，`src` 参数只回显不解析 | 需求要求解释执行**用户传入的 C 子集源码**（整型/算术、变量、条件/循环、函数调用、输出）；现有模块无词法/语法/求值层 | 在模块内部新增三层：① 词法分析器 ② 递归下降语法分析器 ③ 求值执行器；错误信息可读、返回负值、不破坏内核 |
| JVM 源码子集解释执行（spec 5.3.1-2，骨架→完整） | `modules/jvm_mod.c` 与 cint 同为骨架 | 同 CINT：需解释执行 Java 子集源码（整型、变量、if/while/for、静态方法、`System.out.println` 输出） | 与 CINT 同构新增 lexer/parser/eval；入口打印 `== FSOS Java 26 SE (jvm module) ==`，结束哨兵 `JVM_OK` |
| Linux 多进程互不干扰（spec 5.4.1-3，spec 6.4） | `linux.c` 的 `g_brk` / `g_mmap` 为**进程级全局** | 多个 Linux 进程共享同一 brk/mmap 游标，进程 2 扩展内存会"借用"进程 1 已映射地址；与需求"同时启动多个 Linux 进程互不干扰"不符 | 引入 per-process Linux 上下文（brk/mmap 游标随 PCB 或独立 ctx 表生命周期绑定），syscall 从当前进程取值 |
| 模块镜像/二进制落盘（构建期） | `Write-ModToImageStream` 已写入 `LBA_MOD_CINT/JVM` | 功能已具备，仅需与 P1 修复联动验证产物正确性 | 无结构改动，纳入回归验收 |

### 1.1.3 需要新增的功能或接口

按模块分组：

**A. 工程回归基线（目标 1）**
1. **模块链接参数补齐（P1）**：`build-mingw.ps1` 模块链接命令增加 `-Wl,--image-base,0`；输入：`cint.elf`/`jvm.elf`（链接器输出）；输出：KB 级 `CINT.MOD`/`JVM.MOD`。
2. **模块体积守卫（新增子步骤）**：objcopy 后校验模块文件长度 ≤ 守卫上界，超界即中止并给出文件大小日志；输入：模块 blob；输出：`Build complete` 或明确 `throw`。
3. **CMakeLists 重建（P2）**：源列表改用真实目录；输入：CMake 工程；输出：CLion "Reload CMake Project" 无"文件不存在"错误，全部内核/模块/用户层源码进入索引。

**B. CINT / JVM 解释器模块（目标 2/3）**
4. **C 子集解释执行器**：内部新增词法→语法→求值三层；输入：`src`（用户源码字符串）与 `mod_syscalls_t*`；输出：运行输出 + 哨兵 `CINT_OK` + 返回码（0 成功 / 负值失败）。
5. **Java 子集解释执行器**：同上构；输出哨兵 `JVM_OK`。
6. **解释器错误协议**：统一错误前缀（如 `[cint]` / `[jvm]`）+ 行号/原因，经 `sc->puts` 输出，返回负值。

**C. Linuxulator（目标 4）**
7. **per-process Linux 上下文**：新增每进程 brk/mmap 游标与访问接口（`linux_ctx_get()` / 随进程销毁回收）；输入：当前 Linux 进程；输出：互不干扰的内存扩展行为。
8. **ATTENTION-`mmap` 提供匿名页映射**：现存实现以 `MMAP_BASE` 递增分配匿名页，保留并在 per-process 化后继续使用。

**D. 验证方案（spec 4.2 / 4.5 / 5.x 验收）**
9. **构建体积守卫日志**：构建日志输出模块大小与守卫判定行（对齐 `kernel ends at LBA ...` 日志风格）。
10. **回归用例数据**：`HELLO.ELF`（已有，`first/HELLO.ELF` / `tools/gen_linux_hello.py`）、CINT/JVM 计算类源码样例、损坏 CRC 模块样例（用于离线/半自动验证）。

## 1.2 存量功能详细分析

### 1.2.1 模块加载链路（lang.c + module.c）—— 复用基准

- **接口契约**：`lang_launch(name, src, proc_name)` 返回 0 成功负值失败；`mod_load_run(which, src, proc_name)` 按 `which[0]`（'C'→CINT、'J'→JVM）选择 VA/LBA。
- **业务规则**：先读 1 扇区取头部 → 校验 magic/version → 按 `h->size` 计算扇区数（0 则读满 `MOD_SECTORS` 上界）→ 仅清零"实际使用区域"→ 分块读入（`ata_read_chunked`，每批 ≤255 扇区）→ 可选 CRC32 校验（`[MOD_HDRSZ, size)`）→ 跳 `va + entry_off` 执行 → 返回后再次清零释放。
- **约束**：模块运行于 CPL0（内核同址窗口），不经 syscall 中转；模块只能通过 `mod_syscalls_t` 函数指针访问内核服务，禁止引用内核符号。
- **扩展点**：解释器只需实现 `module_entry(const mod_syscalls_t*, const char* src, const char* proc_name)`，加载/校验/释放全部复用现有 `do_load()`。

### 1.2.2 内核侧 syscall 体系（syscall.c + sched.c）—— 复用基准

- **接口契约**：`handle_syscall(num,a1..a6)`；Linux 进程入口前置判断 `sched_current_is_linux()` → 转发 `linux_syscall()`。
- **业务规则**：`syscall_asm.asm` 保存用户寄存器 → 切 `g_syscall_kernel_rsp`（进程独立内核栈）→ `handle_syscall` → 返回后 `sysretq`；调度器在 `sched_tick_isr` 中切换进程时同步切换 `kernel_rsp0`、syscall 栈与 `pml4`。
- **约束**：Linux 进程的 `is_linux=1` 在 `sched_create_user_process_ex(...,1)` 处静态固化；进程退出走 `sched_exit()`（置 DEAD + 永久 `sti;hlt`）。
- **扩展点**：新 syscall 号只需在 `linux_syscall` 的 switch 中增加 case，无需触碰通用分发。

### 1.2.3 Linuxulator（linux.c）—— 75% 匹配，需增量完善

- **接口契约**：`linux_exec(path)` 返回 pid（>0）或负错误码（-1 内存不足 / -2 文件不存在 / -3 非合法 ELF / -4 非 PIE / -5 页表创建失败 / -6 物理帧耗尽）；`linux_syscall(num,a1..a6)` 返回 `uint64_t`（Linux 语义，负值为 errno 补码）。
- **业务规则**：64KB 堆缓冲读 ELF → 校验 `0x7F'ELF'` + EI_CLASS=2 + `EM_X86_64(0x3E)` + `ET_DYN(3)`；`paging_clone_kernel()` 克隆页表；对每个 PT_LOAD 分配独立物理帧并以 `PG_USER|PG_RW` 映射；切到新页表后遍历 `DT_RELA` 处理 `R_X86_64_RELATIVE`（`*loc = base + addend`）；构造用户栈（argc=1、argv[0]="linux"、envp=NULL、auxv 含 AT_PAGESZ/AT_PHDR/AT_PHENT/AT_PHNUM/AT_ENTRY/AT_BASE/AT_RANDOM/AT_NULL，`rsp%16==8`）；恢复内核 CR3 后 `sched_create_user_process_ex(pml4, base+entry, rsp, "linux", 1)`。
- **约束与缺口**：
  1. `g_brk`/`g_mmap` 为全局静态变量（`linux.c:212-213`），多进程内存扩展互斥 —— **需 per-process 化**（见 2.1.3）。
  2. 仅"控制台程序子集"，子集外调用打印 `[linux] unhandled syscall N` 返回 -38。
  3. 物理帧来自 bump 分配器 `pmm_alloc_frame`（`[0x1D000000, 0x40000000)`），不回收（`pmm_free_frame` 为接口占位）——多个进程陆续创建会持续消耗，当前规模可接受，设计保留在位不做改造。
  4. `mmap`/`brk` 页映射运行于**当前进程 CR3**（syscall 时间片内），`walk_pt` 基于 `s_cr3` 建表，天然写入进程私有页表——该机制正确，per-process 化仅需保存游标。

### 1.2.4 模块解析器现状（cint_mod.c / jvm_mod.c）—— 骨架，需深加工

- **接口契约**：`module_entry(sc, src, proc_name)`；头部 `g_mod_hdr` 置于 `.modhdr` 段（偏移 0），`.module_entry` 段紧随其后（`entry_off=32`）。
- **业务规则**：现仅打印入口标识、`sc->malloc/free` 一次 6*7 演示、回显 src、打印哨兵后返回 0。
- **约束**：模块 freestanding 自包含（`mod_rt.c` 提供 mem*/str*），`-mno-red-zone`；无堆管理，需自备 arena（经 `sc->malloc`）。
- **扩展点**：解释器全部新增逻辑放入模块内部，内核零改动即可获得新能力（加载/校验/释放复用）。

### 1.2.5 构建脚本（build-mingw.ps1）—— 增量修补

- **接口契约**：`-Arch x64`（默认）产出 boot.bin/loader.bin/kernel.bin/image.img/CINT.MOD/JVM.MOD；任一步骤失败 `throw` 并中止。
- **业务规则**：四层源码目录 `kernel/core`、`kernel/drivers`、`user` 显式枚举（防误收 micropython 源码）；C 与 C++ 分开编译；内核链接 `-Wl,--image-base,0`（PE RVA==链接脚本地址）；模块链接（第 256 行）缺同参数 —— **P1 修复点**；布局从 `layout.h` 解析并交叉校验。
- **约束**：PowerShell 5.1 + MinGW gcc/g++ + NASM + Python（patch_mod）；GB 模式镜像以稀疏流式写入。
- **扩展点**：新增模块体积守卫子步骤，紧接 `objcopy` 与 `patch_mod.py` 之间。

### 1.2.6 CMake 工程（first/CMakeLists.txt）—— 需重建

- **现状**：`project(first_kernel C ASM_NASM)`；NASM 用 `elf32`（落后实际 `win64`）；C 用 `-m32`（落后实际 x64 长模式）；`add_executable(kernel ...)` 引用 14 个根目录源文件 —— 全部落空（真实文件在 `kernel/core`、`kernel/drivers`、`user`、`mp_port`）；写法断链，CLion 无法配置。
- **缺口**：源文件路径、汇编/链接参数与 `build-mingw.ps1` x64 链路不一致；新增的 `syscall/sched/linux/pmm/elf/ramfs/gdt/paging` 及 `user/lang/module/mod_abi` 等文件不在索引中。

# 二、增量设计方案

## 2.1 实现模型

### 2.1.1 上下文视图

本组件的核心是四条并行的"执行通道"，共享内核的磁盘、ATA、文件系统、kmalloc、页表/物理内存、调度与输出设施。

```plantuml
@startuml
left to right direction
actor "终端用户" as U
actor "开发/验证人员" as D
node "FSOS 内核" {
  node "lang 框架 (lang.c)" as L
  node "模块加载器 (module.c)" as M
  node "CINT 解释器模块" as C
  node "JVM 解释器模块" as J
  node "Linuxulator (linux.c)" as LX
  node "syscall 分发 (syscall.c)" as SC
  node "sched / paging / pmm" as K
  database "磁盘 ATA" as DSK
  database "krn FS (filesys.c)" as FS
}
U --> L : 运行 C/C++/Java (GUI/DevStudio/编辑器)
U --> LX : Ctrl+Alt+L 运行 HELLO.ELF
D --> C : build-mingw.ps1 (含 P1/P2 修复)
L --> M : mod_load_run(which, src, name)
M --> C : 读 CINT.MOD@LBA 4000000 → 0x40000000
M --> J : 读 JVM.MOD@LBA 6097152 → 0x80000000
M --> DSK : ata_read_sectors 分块
C --> M : module_entry(sc, src, name) → CINT_OK
J --> M : module_entry(sc, src, name) → JVM_OK
LX --> FS : fs_read("HELLO.ELF")
LX --> K : paging_clone_kernel / pmm_alloc_frame / sched_create_user_process_ex
SC --> LX : is_linux → linux_syscall(num,...)
U <-- C : 入口标识 + 输出 + 哨兵 (串口/GUI 终端)
@enduml
```

通信协议说明：模块加载/运行调用频率为"用户每次触发一次"（低频）；`console_emit` 写串口 + 滚动缓冲（GUI 终端渲染）；Linux 进程 `syscall` 为运行期高频调用（write/brk/mmap 等）。

### 2.1.2 服务/组件总体架构

```plantuml
@startuml
package "回归基线（修复/重建）" {
  [build-mingw.ps1\n-P1: 模块链接加 --image-base,0\n-模块体积守卫] as B
  [first/CMakeLists.txt\n-P2: 源列表改用真实目录\n-参数与 x64 链路对齐] as CM
}
package "模块加载链路（复用，零改动）" {
  [lang.c\nlang_launch] as L
  [module.c\ndo_load: 读首扇区→魔数/ABI→CRC→跳入口→清零释放] as M
}
package "CINT 模块 (0x40000000)" {
  [module_entry\n打印入口标识] as CE
  [c_lexer\n词法分析] as CL
  [c_parser\n递归下降语法分析] as CP
  [c_eval\nAST 求值执行] as CV
}
package "JVM 模块 (0x80000000)" {
  [module_entry\n打印入口标识] as JE
  [j_lexer\n词法分析] as JL
  [j_parser\n递归下降语法分析] as JP
  [j_eval\nAST 求值执行] as JV
}
package "Linuxulator (kernel/core/linux.c)" {
  [linux_exec\n校验/建页表/映射/RELATIVE/建栈/起进程] as LE
  [linux_syscall\n18+ syscall 子集 / -ENOSYS] as LS
  [linux_ctx\nper-process brk/mmap 游标] as LC
}
package "内核基础设施（复用）" {
  [syscall.c\nhandle_syscall→is_linux 转发] as SY
  [sched.c\nring3 进程创建/切换] as SD
  [paging.c / pmm.c] as PG
  [kheap.c / filesys.c / ata.c] as KR
}
B ..> CM : 共享 layout.h 常量
L --> M : mod_load_run
M --> CE : CINT 模块
M --> JE : JVM 模块
CE --> CL : src
CL --> CP
CP --> CV
JE --> JL
JL --> JP
JP --> JV
CE --> M : 复用 mod_syscalls_t 服务
LE --> PG : 克隆页表 + 独立帧
LE --> LC : 初始化 ctx
LS --> LC : 读写当前进程游标
LS -.-> SY : syscall 进入点
SY --> LS : is_linux 转发
M --> KR : ata/filesys/kmalloc
@enduml
```

模块划分与职责：

| 组件 | 职责 | 归属 | 调用频率 |
|-----|------|------|---------|
| `module.c` | 读盘/校验/执行/释放（复用） | 内核 user 层 | 每次运行 1 次 |
| `cint_mod.c` 解释器 | C 子集 lexer→parser→eval | 模块内 | 解释期逐 token/节点 |
| `jvm_mod.c` 解释器 | Java 子集 lexer→parser→eval | 模块内 | 解释期逐 token/节点 |
| `linux_exec` | ELF 加载与 ring3 进程创建 | 内核 core | 每次 Ctrl+Alt+L |
| `linux_syscall` + `linux_ctx` | syscall 翻译 + per-process 内存游标 | 内核 core | 运行期高频 |
| `build-mingw.ps1` | P1 修复 + 体积守卫 | 构建期 | 每次构建 |
| `CMakeLists.txt` | P2 重建，接入真实源 | 构建期 | 每次 IDE 配置 |

### 2.1.3 实现设计文档

#### A. 回归基线修复（P1 / P2）

**P1 — 模块链接空洞**

- 现状：`build-mingw.ps1:256` 模块链接命令缺少 `-Wl,--image-base,0`；MinGW ld 默认给 PE 赋 ImageBase=0x400000，而链接脚本 VMA 为 0x40000000 / 0x80000000，`objcopy -O binary` 输出覆盖 `[ImageBase, 段末)` 的地址区间，形成约 1GB/1.8GB 的空洞文件；随后 `patch_mod.py` 整体读入 → MemoryError，构建中止无产物。
- 方案：模块链接命令改为与内核链接（184 行）完全同参：`g++ -nostdlib -nodefaultlibs -Wl,--image-base,0 -Wl,-mi386pep -T <ld> -Wl,--gc-sections -Wl,--build-id=none -lgcc -o <elf> ...`。`--image-base,0` 使 PE RVA == 链接脚本 VMA，objcopy 输出仅含模块实际字节，大小收敛到 KB 级（预计 < 64KB）；`-Wl,-mi386pep` 显式指定 PE 输出格式，消除歧义。
- 触发条件 / 判定：修复后 `objcopy -O binary` 产物即合理大小；由步骤 B 守卫复核。

**P2 — CMakeLists 重建**

- 方案：重写 `first/CMakeLists.txt` 的源文件列表，按真实目录引用：
  - 汇编：`kernel/core/start.asm`、`kernel/core/idt_asm.asm`、`kernel/core/syscall_asm.asm`
  - 内核 core：`kernel/core/kernel.c`、`kernel/core/user.c`、`kernel/core/syscall.c`、`kernel/core/sched.c`、`kernel/core/proc.c`、`kernel/core/paging.c`、`kernel/core/pmm.c`、`kernel/core/gdt.c`、`kernel/core/kheap.c`、`kernel/core/kstring.c`、`kernel/core/filesys.c`、`kernel/core/ramfs.c`、`kernel/core/elf.c`、`kernel/core/linux.c`、`kernel/core/perm.c`、`kernel/core/sysconf.c`
  - 内核 drivers：`kernel/drivers/vga.c`、`kb.c`、`mouse.c`、`ata.c`、`idt.c`、`driver.c`、`gfx.c`
  - 用户层：`user/app.c`、`user/gui.c`、`user/terminal.c`、`user/wm.c`、`user/desktop.cpp`、`user/taskmgr.c`、`user/lang.c`、`user/module.c`、`user/editor.c`、`user/devstudio.c`、`user/filemgr.c`、`user/disktool.c`、`user/installer.c`、`user/cjk.c`、`user/pinyin.c`、`user/vm.c`、`user/vscode.c`、`user/cxx_runtime.cpp`
  - MicroPython 桩：`mp_port/mp_stub.c`
  - include 路径：根目录 + `mp_port` + 三个源码目录
- 编译/汇编参数与 `build-mingw.ps1` x64 链路对齐：NASM `-f win64 -d MINGW -d MINGW64`、C/C++ `-m64 -ffreestanding -nostdlib -fno-pie -fno-stack-protector -mgeneral-regs-only ...`、链接器 `-Wl,--image-base,0 -mi386pep -T linker.ld`。
- 判定：CMake 配置成功（`file(GLOB)` 不使用——显式列出保证可追踪；加载即校验文件存在）；CLion Reload 无"文件不存在"类错误；新增源码全部进入工程索引。

**构建期模块体积守卫**

- 位置：`build-mingw.ps1` 第 5.5 节，紧接每模块 `objcopy -O binary` 之后、`patch_mod.py` 之前。
- 规则：`if ($mod.Length -gt 2MB) { throw "Module $mod size $($mod.Length) exceeds 2MB guard" }`；正常路径打印 `-> CINT.MOD (N bytes, KB-scale ok)`。
- 决策理由：2MB 上界远大于解释器实际体积而远小于模块窗口（1GB），能拦截回归性空洞产物，又不阻碍未来功能扩展。

#### B. CINT 模块 —— C 子集解释执行器

**状态机/流程（模块入口）**

```plantuml
@startuml
[*] --> Entry : 内核 do_load 跳转 va+32
Entry --> Lex : 打印 "== FSOS C/C++ 25 (cint module) =="
Lex --> Parse : token 流
Parse --> Pending
Lex --> Err : 非法字符/数字越界
Parse --> Err : 子集外语法 (if/while/for/函数形参)
Pending --> Eval : 完整 AST
Eval --> Done : 按节点求值
Eval --> RtErr : 除零/数组越界/未定义函数
Err --> Done : sc->puts("[cint] err <行>: <原因>") ; rc=-1
RtErr --> Done : 同上 ; rc=-1
Done --> [*] : sc->puts("CINT_OK"); return rc
@enduml
```

- **词法层**：识别关键字（`int`、`if`、`else`、`while`、`for`、`return`）、标识符、十进制/十六进制整数常量、运算符（`+ - * / % ( ) { } = == != < > <= >= ; ,`）、注释 `//` 与 `/* */`；错误：未知字符带行号报告。
- **语法层**（递归下降，无歧义、无回溯链）：`program → global_or_func*`；`func → type ID '(' params ')' block`；`block → '{' stmt* '}'`；`stmt → var_decl | if | while | for | return | expr ';'`；`expr` 按经典优先级（`|| → ==/!= → < <= > >= → + - → * / % → 一元负 → primary`）。
- **求值层**：直接对 AST 深度优先求值；运行时环境用 `sc->malloc` 分配符号表（符号表固定容量，如 64 个变量槽 + 16 个函数槽，超限报错保证 O(1) 且不越界）。
- **函数与输出支持**：
  - 用户函数：单返回值 `int`，0~4 个 `int` 形参，调用前向声明按"已定义全集"解析；
  - 内建输出：`print(int)` / `println(int)`（实现于模块内，调用 `sc->putc`/`puts`），并支持整型常量/简单 char* 直接输出（`sc->puts("...")`）。
- **范围与不变量**：整树求值不触碰内核内存；所有分配指向 `sc->malloc` 的单块解释器 arena（预计 ≤ 16KB），`module_entry` 退出前统一 `sc->free`。
- **错误语义**：任何子集外语法/运行时错误 → 打印含行号的可读信息 → 返回负值（-1）；内核 `do_load` 照常清零释放，系统稳定。

#### C. JVM 模块 —— Java 子集解释执行器

**状态机/流程（模块入口）**

```plantuml
@startuml
[*] --> Entry : 内核 do_load 跳转 va+32
Entry --> Lex : 打印 "== FSOS Java 26 SE (jvm module) =="
Lex --> Parse : token 流
Parse --> Eval : AST (class 声明 + main)
Parse --> Err : 子集外语法
Eval --> Builtin : System.out.print/println → sc->puts
Eval --> RtErr : 除零/未定义方法
Err --> Done : "[jvm] err <行>: <原因>" ; rc=-1
Builtin --> Done
RtErr --> Done ; rc=-1
Done --> [*] : sc->puts("JVM_OK"); return rc
@enduml
```

- **词法层**：识别 `class`、`public`、`static`、`void`、`int`、`if`、`else`、`while`、`for`、`return`、`String[]`（仅限 `main` 形参）、算术/比较/赋值运算符、整数常量；
- **语法层**：`program → classDecl`；`classDecl → class ID '{' member* '}'`；`member → staticMethod`；`staticMethod → public static (int|void) ID '(' params ')' block`；要求存在 `public static void main(String[] a)` 作为入口；`System.out.println(<int|string>)` / `System.out.print(...)` 识别为输出语句。
- **求值层**：与 CINT 同构的 AST 求值器 + 方法符号表；`main` 启动，支持 `int` 局部变量、块作用域、条件/循环、具名静态方法调用与返回。
- **arena 策略**：独立于 CINT 的解释器 arena（仍经 `sc->malloc`），退出前释放。
- **错误语义**：同 CINT：可读错误 + 负值返回 + 内核稳定。

#### D. Linuxulator 增量完善

**加载与运行设计（现状保留 + per-process 化）**

- 保留既有主干：`kv` 校验（`0x7F'ELF'`、EI_CLASS=2、`EM_X86_64`、`ET_DYN`）→ `paging_clone_kernel()` → 逐 `PT_LOAD` 分配独立帧以 `PG_USER|PG_RW` 映射（p_filesz 拷入、p_memsz 剩余清零）→ 切页表处理 `.rela.dyn` 的 `R_X86_64_RELATIVE` → 用户栈（argc/argv/envp/auxv、`rsp%16==8`）→ 恢复内核 CR3 → `sched_create_user_process_ex(...,is_linux=1)` → 释放 64KB 加载缓冲。
- **新增 per-process ctx**：
  - `linux.c` 内新增 `linux_ctx_t { uint64_t brk; uint64_t mmap_next; }`，每 Linux 进程独立实例；
  - 获取与释放：`linux_ctx_t* linux_ctx_current(void)`；在 `linux_exec` 成功创建进程后登记（或懒创建），进程退出（`exit_group`）时回收；
  - `linux_syscall` 的 brk/mmap 分支改为读写当前进程 ctx 游标：`brk` 以 `LINUX_BASE+0x100000` 为初始断点、按页扩容；`mmap` 以 `MMAP_BASE` 起递增分配匿名页。多进程并发启动时游标互不影响，满足 spec 5.4.1-3"同时启动多个 Linux 进程互不干扰"。
- **页映射正确性不变量**：brk/mmap 的 `paging_map_4k` 在 syscall 时执行，作用于**当前进程 CR3**（`walk_pt` 基于 `s_cr3`），即写入进程私有页表——保持此不变量即可，无需改页表切换逻辑。
- **错误协议（复用）**：文件不存在 -2；非合法 ELF / 非 x86-64 -3；非 PIE -4；页表失败 -5；帧耗尽 -6；未知 syscall `[linux] unhandled syscall N` + `-ENOSYS(-38)`。
- **syscall 子集（覆盖 spec 5.4.1-6 清单）**：read(0)、write(1)、close(3)、fstat(5)、brk(12)、mmap(9)、rt_sigaction(13)、rt_sigprocmask(15)、access(21)、uname(63)、getpid(39)、gettid(186)、arch_prctl(158)、set_tid_address(218)、set_robust_list(273)、exit(60)、exit_group(231)；未列出的统一 -ENOSYS。

## 2.2 接口设计

### 2.2.1 总体设计

全部接口沿用既有命名与稳定性等级，本设计**不破坏现有 ABI**：

| 接口 | 分类 | 稳定性 | 变更类型 |
|-----|------|--------|---------|
| `lang_launch` / `mod_load_run` / `console_emit` | 语言框架 | 稳定 | 无变更 |
| `mod_header_t` (MOD_MAGIC=0x4F534D31 / MOD_ABI_VERSION=1 / MOD_HDRSZ=32) | 模块 ABI | 稳定 | 无变更 |
| `module_entry(sc, src, proc_name)` | 模块 ABI | 稳定 | CINT/JVM 内部实现扩展 |
| `mod_syscalls_t` 服务表 | 模块 ABI | 稳定 | 无变更 |
| `linux_exec(path)` | Linuxulator | 稳定 | 错误码不变 |
| `linux_syscall(num,a1..a6)` | Linuxulator | 稳定 | 内部补 per-process ctx |
| `sched_create_user_process_ex` / `sched_current_is_linux` | 内核进程 | 稳定 | 无变更 |
| `build-mingw.ps1`（链接参数/守卫） | 构建期 | 实验 | P1 修复 + 新增守卫 |
| `first/CMakeLists.txt` | 构建期 | 实验 | P2 重建 |

命名与业务语言一致（CINT/JVM/Linuxulator）；模块链接参数变更只影响构建期，运行时接口零变化。

### 2.2.2 接口清单

#### 模块链接与守卫（构建期，P1 修复后）

- 链接命令：`g++ -nostdlib -nodefaultlibs -Wl,--image-base,0 -Wl,-mi386pep -T mod_cint.ld -Wl,--gc-sections -Wl,--build-id=none -lgcc -o cint.elf mod_cint_cint_mod.o mod_cint_mod_rt.o`（JVM 同理）。
- 前置条件：模块 `.o` 已编译；后置条件：产生 KB 级 `cint.elf`/`jvm.elf`。
- 异常：任何一步非零退出 → `throw "Link module <m> failed"`。
- 体积守卫断言：`objcopy` 后 `CINT.MOD/JVM.MOD` 长度 ≤ 2MB，否则 `throw`。

#### CINT 模块（模块内）

```c
// modules/cint_mod.c  — module_entry 扩展现有骨架
int module_entry(const mod_syscalls_t* sc, const char* src, const char* proc_name);
// 内部（本模块私有，不导出）:
//   int  cint_compile(const char* src, struct cint_prog** out);   // lexer+parser
//   int  cint_run(struct cint_prog* p, int* out_rc);              // eval
//   void cint_error(const mod_syscalls_t* sc, int line, const char* why);
```

- 前置条件：`src` 非空；后置条件：输出入口标识、执行输出、`CINT_OK`；返回 0 / 负值。
- 异常映射：子集外语法/运行时错误 → 打印 `[cint]` 错误 → 负返回值；不破坏内核。

#### JVM 模块（模块内）

```c
// modules/jvm_mod.c  — module_entry 扩展现有骨架
int module_entry(const mod_syscalls_t* sc, const char* src, const char* proc_name);
// 内部（本模块私有，不导出）:
//   int  jvm_compile(const char* src, struct jvm_prog** out);
//   int  jvm_run(struct jvm_prog* p, int* out_rc);
//   void jvm_error(const mod_syscalls_t* sc, int line, const char* why);
```

- 前置条件：`src` 非空（面向 Java 源码子集）；后置条件：输出入口标识、执行输出、`JVM_OK`；返回 0 / 负值。

#### Linuxulator（内核 core）

```c
// linux.c 新增/调整（对既有接口无破坏）
typedef struct linux_ctx {
    uint64_t brk;        // 当前断点（初始 LINUX_BASE+0x100000）
    uint64_t mmap_next;  // 下次 mmap 起始（初始 MMAP_BASE）
} linux_ctx_t;
linux_ctx_t* linux_ctx_current(void);   // 取当前 Linux 进程 ctx（无则返回 NULL）
void         linux_ctx_free_current(void); // exit_group 时回收

// 既有接口（语义不变）
int      linux_exec(const char* path);          // pid>0 / 负错误码
uint64_t linux_syscall(uint64_t num, uint64_t a1, uint64_t a2,
                       uint64_t a3, uint64_t a4, uint64_t a5, uint64_t a6);
```

- 前置条件：`linux_exec` 之前进程已建立私有页表；后置条件：ring3 进程就绪。
- 异常映射：-2/-3/-4/-5/-6（见 2.1.3-D）；未知 syscall → -38。

## 2.3 数据模型

### 2.3.1 设计目标

1. **模块 ABI 不变式**：`mod_header_t` 居于 blob 偏移 0，入口固定 `va+32`，`size`= 文件长度、`crc32` 覆盖 `[32,size)`——所有层（构建脚本、module.c、解释器）单点共识，本轮零改动。
2. **解释器产物生命周期**：CINT/JVM 解释器程序对象仅在模块运行期存在（模块内 arena），退出即释放；不新增内核持久状态。
3. **Linux per-process 状态**：brk/mmap 游标与进程同生命周期——满足"同时启动多个 Linux 进程互不干扰"；体现 `linux_ctx_t` 与 PCB 的 1:1 关系。
4. **与存量数据兼容**：磁盘布局（LBA）、模块窗口（VA）、`layout.h` 常量一律不变。

### 2.3.2 模型实现

```plantuml
@startuml
class mod_header_t {
  +magic : uint64        // 'OSM1'
  +version : uint32      // MOD_ABI_VERSION=1
  +entry_off : uint32    // 32
  +size : uint32
  +crc32 : uint32
  +flags : uint32
}

class cint_prog {
  +stmts : cint_node*     // AST 根
  +funcs : cint_func[16]
  +vars  : cint_var[64]
}

class jvm_prog {
  +class_node : jvm_node*
  +methods : jvm_method[16]
  +vars   : jvm_var[64]
}

class module_entry <<模块入口>>

class linux_ctx {
  +brk : uint64
  +mmap_next : uint64
}

class pcb {
  +is_linux : int
  +pml4_phys : uint64
  +entry : uint64
  +user_rsp : uint64
}

mod_header_t "1" <-- "1" module_entry  : 位于 blob 偏移 0
module_entry --> cint_prog : CINT 创建
module_entry --> jvm_prog  : JVM 创建
module_entry --> mod_syscalls_t : 服务函数指针
linux_ctx "0..1" <--> "1" pcb : 每进程一份（is_linux=1 时）
pcb "*" <-- sched_create_user_process_ex : 创建
linux_ctx --> paging_map_4k : brk/mmap 页映射
@enduml
```

- **对象关系**：`cint_prog`/`jvm_prog` 生命周期 ⊂ `module_entry` 调用帧；`linux_ctx` 与 `pcb`（`is_linux=1`）1:1，由 Linuxulator 创建/回收。
- **持久化策略**：模块 blob 持久化于磁盘 LBA（`LBA_MOD_CINT`/`LBA_MOD_JVM`）；`linux_ctx` 纯运行期，不持久化；AT_RANDOM/auxv 均值随栈构造即时定值。
- **技术字段说明**：按模板要求类图不含 id/create_time 等技术字段；`size/crc32` 属于 ABI 必需字段予以保留。

## 2.4 验证方案

### 2.4.1 回归基线验证（P1 / P2 / 启动回归）

| 验收点 | 验证方式 | 通过判据 |
|-------|---------|---------|
| 构建脚本完整性 | 执行 `powershell -File build-mingw.ps1`（默认 x64） | 输出 `Build complete`，产物含 boot.bin/loader.bin/kernel.bin/image.img |
| 模块产物尺寸（P1） | 构建日志与文件长度检查 | `CINT.MOD`/`JVM.MOD` 为 KB 级（< 2MB 守卫线），首 8 字节 = `0x4F534D31`，`patch_mod.py` 无 MemoryError |
| 布局守卫 | 构建日志 grep | `kernel ends at LBA N; data regions 3800+ (ok)` 且 N < 3800 |
| IDE 工程（P2） | CLion Reload CMake | 无"文件不存在"类错误；syscall/sched/linux/pmm/elf/ramfs/gdt/paging 及 user 层文件均在索引 |
| 启动回归 | `qemu-system-x86_64 -drive file=image.img,format=raw,media=disk` + 串口抓取 | 出现 `FSOS_BOOT_OK`（`kernel.c:126`；bootcheck.py 可自动判读） |

### 2.4.2 CINT / JVM 验证

| 验收点 | 验证方式 | 通过判据 |
|-------|---------|---------|
| 按需加载与释放 | 触发前/后任务管理器观测 | 未触发无 c-demo/java-demo 进程；触发后出现；返回后消失 |
| 源码子集执行 | DevStudio/编辑器传入计算类源码（如循环累加/函数递归） | 输出结果与预期一致 |
| 入口与哨兵 | 串口/GUI 终端输出顺序 | 依次出现 `== FSOS C/C++ 25 (cint module) ==`（`== FSOS Java 26 SE (jvm module) ==`）与 `CINT_OK` / `JVM_OK` |
| CRC 完整性 | 构造损坏 CRC 的 `CINT.MOD`/`JVM.MOD`（改 1 字节） | 输出 `module CRC mismatch`，拒绝执行（返回 -6） |
| 失败不崩溃 | 传入非法源码（子集外语法/除零） | 可读错误 + 负值返回，系统继续稳定运行 |

### 2.4.3 Linuxulator 验证

| 验收点 | 验证方式 | 通过判据 |
|-------|---------|---------|
| 加载与输出 | Ctrl+Alt+L | 任务管理器出现 linux 进程；`write(1,...)` 输出（如 "Hello from Linux!"）在串口/GUI 可见 |
| 格式校验 | 喂入非 ELF / 32 位 / 非 PIE 文件 | 分别返回 -3/-3/-4，串口输出原因，不崩溃 |
| 进程隔离 | 同时启动多个 Linux 进程 | 互不干扰（per-process brk/mmap 生效）；非法访问不破坏内核 |
| RELATIVE 重定位 | 含数据/函数指针的静态 PIE 程序 | 运行结果与本地一致 |
| 初始栈 | 访问 argv[0] 与 AT_* auxv 的程序 | 正确取到信息（rsp%16==8） |
| syscall 子集 | `brk`/`mmap` 扩展内存程序；`exit_group` | 正常扩展与终止进程 |
| 未支持调用 | 触发子集外 syscall | `[linux] unhandled syscall N` + 返回 -38，内核稳定 |