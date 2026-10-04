# lang_runtime 需求规格

> 本规格覆盖用户确认的四项目标：① 工程回归基线；② C/C++ 解释器（cint）完整实现；③ Java 解释器（jvm）完整实现；④ Linux 兼容层（Linuxulator）完善。

# **1. 组件定位**

## **1.1 核心职责**
本组件负责扩展 FSOS 内核的"外部程序执行"能力：通过可加载解释器模块（CINT / JVM）与 Linux 兼容层（Linuxulator），使用户能在桌面与开发应用中运行 C/C++、Java 程序及 Linux ELF 程序，并保证内核代码库可持续构建、可启动回归。

## **1.2 核心输入**
1. 用户在 GUI 桌面（WM 开始菜单/图标）发起的"运行 C/C++"、"运行 Java"动作
2. DevStudio / 编辑器传入的 C/C++、Java 源码文本
3. 用户按下 Ctrl+Alt+L 触发的 Linux ELF 运行请求（从 FSOS 文件系统读取 ELF 文件）
4. 磁盘专用 LBA 区域中的 CINT.MOD / JVM.MOD 模块镜像
5. 构建期输入：内核/模块源码、工具链（nasm/gcc/g++/objcopy）

## **1.3 核心输出**
1. 解释器 / ELF 程序的运行输出（串口 + GUI 终端滚动缓冲）
2. 新建程序进程记录（进程表 / 任务管理器可观测、可结束）
3. 运行返回码（0 成功，负值区分失败原因）
4. 构建产物：kernel.bin、image.img、CINT.MOD、JVM.MOD 及可引导性验证信号（FSOS_BOOT_OK）

## **1.4 职责边界**
本组件不负责：
1. Python 运行时（由 MicroPython 子系统承担）
2. 完整用户态隔离与安全策略（教学内核既有已知限制，不进本范围）
3. Linux 完整 ABI/系统调用全集（仅"控制台程序子集"）
4. GUI/WM、ATA 驱动、文件系统（ramfs/FS）自身的功能行为——仅作为依赖约束存在
5. 磁盘驱动与布局的通用改造（仅维护本组件相关区域的一致性）

# **2. 领域术语**

**可加载模块（MOD）**
: 独立链接、存储于磁盘专用 LBA、由内核运行时按需读入高地址虚拟窗口执行的解释器镜像（CINT.MOD / JVM.MOD），运行结束后窗口区清零释放，空闲时内核不含其代码。

**CINT**
: 内嵌 C/C++ 解释器模块，运行后打印哨兵字符串 `CINT_OK` 表示执行成功。

**JVM**
: 内嵌 Java 解释器模块，运行后打印哨兵字符串 `JVM_OK` 表示执行成功。

**Linuxulator（Linux 兼容层）**
: FSOS 内负责加载并运行 Linux x86-64 用户态 ELF 程序的子系统，将 Linux 语义的 syscall 转发为内核服务。

**PIE（ET_DYN）**
: 位置无关可执行文件。Linuxulator 仅支持此类静态链接 ELF，自选高地址基址加载并完成重定位。

**ring3 用户进程**
: 以 CPL3 特权级运行、拥有独立页表与独立用户栈的 FSOS 进程，经 `syscall` 指令进入内核。

**语言运行时框架（lang）**
: 内核统一的语言注册与惰性启动框架，将 Python / C/C++ / Java 的触发、进程登记、运行与释放标准化。

# **3. 角色与边界**

## **3.1 核心角色**
**终端用户（admin / guest）**：在 GUI 桌面通过开始菜单/图标触发 C/C++、Java 运行；在开发应用（DevStudio/编辑器）中运行源码；按 Ctrl+Alt+L 运行 Linux 程序。
**root 终端**：通过任务管理器观察/结束程序进程（未结束语言运行时）。
**开发/验证人员**：执行 `build-mingw.ps1` 构建，并在 QEMU/VMware 中验证启动与运行。

## **3.2 外部系统**
**QEMU / VMware**：内核运行与验证宿主，通过串口哨兵（FSOS_BOOT_OK / CINT_OK / JVM_OK）判定结果。
**MinGW 工具链 / NASM / Python**：构建期依赖，产出可执行镜像与解释器模块。
**FSOS 文件系统（ramfs + krn FS）**：提供 Linux ELF 文件（HELLO.ELF）与用户源码的读写来源。
**MicroPython**：提供 Python 运行时（本规格仅作为 lang 框架的并存运行时，不扩展其行为）。

## **3.3 交互上下文**

```plantuml
@startuml
left to right direction
actor "终端用户" as U
actor "root 终端" as T
actor "开发/验证人员" as D

rectangle "FSOS 内核" {
  usecase "lang_runtime 组件" as RT
}

U --> RT : 运行 C/C++ / Java / Linux ELF
RT --> U : 运行输出 / 结果
T --> RT : 观察与结束程序进程
D --> RT : 构建（build-mingw.ps1）
D --> RT : 启动验证（QEMU/VMware + 串口哨兵）

RT ..> "FSOS 文件系统" : 读 ELF / 读源码
RT ..> "磁盘(ATA)" : 读 CINT.MOD / JVM.MOD
@enduml
```

# **4. DFX约束**

## **4.1 性能**
1. 解释器按需加载：仅当用户触发 C/C++ 或 Java 运行时才从磁盘读取模块，空闲时内核不含解释器代码/数据（零占用）
2. 内核镜像扇区数不得超过 `KERNEL_MAX_SECTORS`（3791），构建脚本必须硬校验并拒绝越界产物
3. Linux ELF 加载过程（读文件 → 建页表 → 映射段 → 重定位 → 建栈 → 起进程）完成后即释放临时加载缓冲

## **4.2 可靠性**
1. `build-mingw.ps1` 构建必须报 `Build complete`，任何一步失败即中止并给出明确阶段信息
2. 构建完成的镜像在 QEMU 中启动后，串口必须出现 `FSOS_BOOT_OK` 哨兵
3. CINT.MOD / JVM.MOD 必须携带头部 size 与 CRC32；CRC 校验失败时拒绝执行（`module CRC mismatch`）
4. Linux 进程创建失败时返回明确负错误码，不得导致内核崩溃或挂起

## **4.3 安全性**
1. 教学内核不新增用户态隔离/权限模型（沿用 existing 单体内核、ring3 基本页表隔离）
2. 模块窗口（0x40000000–0xC0000000）与内核/堆区（<0x1D000000）必须物理隔离，由布局守卫保证
3. Linux 进程必须运行于独立页表（克隆内核映射 + 独立物理帧），用户页不可写内核页

## **4.4 可维护性**
1. 磁盘布局（LBA）必须以 `layout.h` 为唯一权威定义，构建脚本与内核引用保持一致并做交叉校验
2. CLion 工程（CMakeLists.txt）引用的所有源文件必须真实存在，保证 IDE 可配置、可构建、可调试
3. 所有哨兵/错误码必须对应源码中可检索的常量，便于离线验证与排障

## **4.5 兼容性**
1. 可加载模块窗口虚拟地址固定：CINT=0x40000000，JVM=0x80000000，禁止漂移
2. Linux 兼容层仅承诺支持 x86-64、ELFCLASS64、ET_DYN（PIE）静态链接的控制台程序子集
3. 模块 ABI 版本号（MOD_ABI_VERSION）不一致时拒绝执行并提示

# **5. 核心能力**

## **5.1 工程回归基线（目标 1）**

### **5.1.1 业务规则**
1. **构建脚本完整性**：`build-mingw.ps1` 的四层源码目录（kernel/core、kernel/drivers、user、modules）必须与真实文件树一致，能无遗漏编译全部内核与模块源文件
   a. 验收条件：执行 `build-mingw.ps1`（默认 x64）→ 输出 `Build complete` 且产物清单包含 boot.bin/loader.bin/kernel.bin/image.img
2. **模块产物正确性**：CINT.MOD / JVM.MOD 必须是 KB 级合理尺寸（非 GB 级空洞），头部魔数正确、size 与文件长度一致、CRC 可回填
   a. 验收条件：构建完成后 CINT.MOD 首 8 字节 = `0x4F534D31`，文件大小 = 头部 size 字段，`patch_mod.py` 无 MemoryError
3. **IDE 工程可用性**：`first/CMakeLists.txt` 引用的源文件必须全部真实存在，CMake 配置可成功生成构建系统
   a. 验收条件：CLion 重载 CMake 无"文件不存在"类错误；新增的 syscall/sched/linux/pmm/elf/ramfs/gdt/paging 及 user 层文件均在工程索引中
4. **启动回归**：构建产物可在 QEMU 中以硬盘镜像启动并到达 GUI
   a. 验收条件：`qemu-system-x86_64 -drive file=image.img,format=raw,media=disk` 串口输出 `FSOS_BOOT_OK`
5. **布局守卫**：内核结束 LBA 不得越界到任何持久化/模块区域
   a. 验收条件：构建日志显示 `kernel ends at LBA N; data regions 3800+, image ... (ok)`，N < 3800

### **5.1.2 交互流程**

```plantuml
@startuml
actor "开发/验证人员" as D
participant "构建脚本" as B
participant "工具链" as C
participant "image.img" as I
participant "QEMU" as Q

D -> B : build-mingw.ps1
B -> C : 编译/链接/objcopy（内核 + 模块）
C --> B : kernel.bin / CINT.MOD / JVM.MOD
B -> B : 布局与镜像校验
B -> I : 拼装 boot + loader + kernel + 模块
B --> D : Build complete
D -> Q : QEMU 启动 image.img
Q --> D : 串口 FSOS_BOOT_OK
@enduml
```

### **5.1.3 异常场景**
1. **模块链接生成异常大小产物**
   a. 触发条件：模块链接缺失 `--image-base,0`，PE ImageBase 高于链接脚本基址
   b. 系统行为：objcopy 输出 GB 级空洞文件，patch_mod.py 内存溢出，构建中止并报错
   c. 用户感知：构建脚本报 MemoryError / "module ... overflows image"，无有效产物
2. **构建源文件缺失**
   a. 触发条件：CMakeLists 或构建脚本引用不存在的文件
   b. 系统行为：编译/配置失败并指出文件名
   c. 用户感知：CLion 配置报错或脚本 throw "GCC(...) failed"
3. **内核越界**
   a. 触发条件：内核体积增长使结束 LBA ≥ 3800
   b. 系统行为：构建脚本抛错 `Kernel overlaps '...'`
   c. 用户感知：构建中止，提示调整布局或裁剪体积

## **5.2 C/C++ 解释器（目标 2，CINT）**

### **5.2.1 业务规则**
1. **按需加载**：仅当用户触发 C/C++ 运行时，内核才从磁盘 `LBA_MOD_CINT` 读取 CINT.MOD 至 0x40000000 窗口执行；空闲时内核不含解释器代码
   a. 验收条件：未触发时任务管理器无 c-demo 进程；触发后出现且运行期间可观测
2. **源码执行**：CINT 必须能解释执行用户传入的 C 语言子集源码（而非仅内置演示逻辑），至少支持：整数类型与算术、变量、条件/循环、函数调用、向控制台输出
   a. 验收条件：经桌面"运行 C/C++"或 DevStudio/编辑器传入计算类 C 源码 → 输出结果与预期一致
3. **入口标识**：运行开始打印 `== FSOS C/C++ 25 (cint module) ==`，结束打印哨兵 `CINT_OK`
   a. 验收条件：输出流中依次可见入口标识与 CINT_OK
4. **内存释放**：运行结束后清零实际使用的窗口区并注销进程记录
   a. 验收条件：运行返回后任务管理器无残留 c-demo 进程
5. **完整性校验**：模块 CRC 失败必须拒绝执行
   a. 验收条件：构造 CRC 损坏的 CINT.MOD → 输出 `module CRC mismatch` 且不执行
6. **失败不崩溃**：遇到子集外语法或运行时错误时，给出可读错误并安全退出，不得破坏内核
   a. 验收条件：传入非法 C 源码 → 解释器报错返回负值，系统继续稳定运行

### **5.2.2 交互流程**

```plantuml
@startuml
actor "终端用户" as U
participant "GUI 桌面 / DevStudio / 编辑器" as A
participant "lang 框架" as L
participant "模块加载器" as M
participant "磁盘 (CINT.MOD)" as D
participant "CINT 解释器" as C

U -> A : 触发"运行 C/C++"（或传入源码）
A -> L : lang_launch("C/C++", src, name)
L -> M : mod_load_run("C/C++")
M -> D : 读首扇区 + 按 size 分块读入 0x40000000
M -> M : 校验魔数/ABI/CRC
M -> C : 跳转 module_entry(sc, src, name)
C --> U : 入口标识 + 执行输出 + CINT_OK
M -> M : 窗口区清零释放
@enduml
```

### **5.2.3 异常场景**
1. **模块读取失败**
   a. 触发条件：磁盘无 CINT.MOD、LBA 越界或读扇区返回错误
   b. 系统行为：返回 -3，串口 `module read FAIL`
   c. 用户感知：运行提示失败，无解释器输出
2. **模块魔数 / ABI 不符**
   a. 触发条件：模块被破坏或版本不匹配
   b. 系统行为：返回 -4 / -5，输出 `module magic mismatch` / `module ABI version mismatch`
   c. 用户感知：运行提示失败
3. **CRC 校验失败**
   a. 触发条件：镜像内容与头部 crc32 不符
   b. 系统行为：返回 -6，输出 `module CRC mismatch`
   c. 用户感知：运行提示失败，不执行
4. **源码语法/运行错误**
   a. 触发条件：C 源码含子集外语法或运行时错误
   b. 系统行为：解释器打印错误信息并返回负值
   c. 用户感知：从终端/串口看到错误信息，系统稳定

## **5.3 Java 解释器（目标 3，JVM）**

### **5.3.1 业务规则**
1. **按需加载**：仅当用户触发 Java 运行时，内核才从磁盘 `LBA_MOD_JVM` 读取 JVM.MOD 至 0x80000000 窗口执行；空闲零占用
   a. 验收条件：未触发时任务管理器无 java-demo 进程；触发后出现
2. **源码执行**：JVM 必须能执行用户传入的 Java 语言子集源码（或等价的字节码子集），至少支持：整数与算术、变量、条件/循环、方法调用、向控制台输出
   a. 验收条件：经桌面"运行 Java"或 DevStudio/编辑器传入计算类 Java 源码 → 输出结果与预期一致
3. **入口标识**：运行开始打印 `== FSOS Java 26 SE (jvm module) ==`，结束打印哨兵 `JVM_OK`
   a. 验收条件：输出流中依次可见入口标识与 JVM_OK
4. **内存释放**：运行结束后清零窗口区并注销进程记录
   a. 验收条件：运行返回后任务管理器无残留 java-demo 进程
5. **完整性校验**：模块 CRC 失败必须拒绝执行
   a. 验收条件：构造 CRC 损坏的 JVM.MOD → 输出 `module CRC mismatch` 且不执行
6. **失败不崩溃**：子集外语法/运行时错误给出可读错误并安全退出
   a. 验收条件：传入非法 Java 源码 → 报错返回负值，系统继续稳定运行

### **5.3.2 交互流程**

```plantuml
@startuml
actor "终端用户" as U
participant "GUI 桌面 / DevStudio / 编辑器" as A
participant "lang 框架" as L
participant "模块加载器" as M
participant "磁盘 (JVM.MOD)" as D
participant "JVM 解释器" as J

U -> A : 触发"运行 Java"（或传入源码）
A -> L : lang_launch("Java", src, name)
L -> M : mod_load_run("Java")
M -> D : 读首扇区 + 按 size 分块读入 0x80000000
M -> M : 校验魔数/ABI/CRC
M -> J : 跳转 module_entry(sc, src, name)
J --> U : 入口标识 + 执行输出 + JVM_OK
M -> M : 窗口区清零释放
@enduml
```

### **5.3.3 异常场景**
1. **模块读取失败**：同 5.2.3-1（返回 -3，`module read FAIL`）
2. **模块魔数 / ABI 不符**：同 5.2.3-2（返回 -4/-5）
3. **CRC 校验失败**：同 5.2.3-3（返回 -6，`module CRC mismatch`）
4. **源码语法/运行错误**
   a. 触发条件：Java 源码含子集外语法或运行时错误
   b. 系统行为：解释器打印错误信息并返回负值
   c. 用户感知：错误信息可见，系统稳定

## **5.4 Linux 兼容层（目标 4，Linuxulator）**

### **5.4.1 业务规则**
1. **加载与执行**：从 FSOS 文件系统按名加载 Linux ELF（默认 HELLO.ELF），创建 ring3 用户进程并输出其控制台结果
   a. 验收条件：Ctrl+Alt+L → 任务管理器出现 linux 进程，程序输出（如 write 到 stdout）可见
2. **格式约束**：仅接受 ELFCLASS64（e_ident[4]=2）、EM_X86_64（0x3E）、ET_DYN（PIE）静态链接二进制
   a. 验收条件：非 ELF → -3；非 x86-64 → -3；非 PIE → -4（均提示原因，不崩溃）
3. **进程隔离**：每个 Linux 进程拥有独立页表（克隆内核映射 + 独立物理帧），PT_LOAD 段按页映射到用户区
   a. 验收条件：同时启动多个 Linux 进程互不干扰；进程访问非法地址不破坏内核
4. **重定位**：对静态 PIE 的 `R_X86_64_RELATIVE` 重定位项（来自 .rela.dyn/DT_RELA）在加载基址上正确重定位
   a. 验收条件：含数据指针/函数指针的 PIE 程序运行结果与本地执行一致
5. **初始用户栈**：按 Linux ABI 构造 argc/argv/envp/auxv（含 AT_PHDR/AT_PHENT/AT_PHNUM/AT_ENTRY/AT_RANDOM 等）并以 `rsp%16==8` 进入程序
   a. 验收条件：访问 argv[0] 与 auxv 的程序可正常获取信息
6. **syscall 子集**：至少支持控制台程序常见调用：read/write/close/fstat/brk/mmap/rt_sigaction/rt_sigprocmask/access/uname/getpid/gettid/arch_prctl/set_tid_address/set_robust_list/exit/exit_group
   a. 验收条件：`write(1,...)` 输出到串口/GUI 终端；`brk`/`mmap` 可扩展内存；`exit_group` 正确终止进程
7. **未支持调用**：未实现的 syscall 打印 `[linux] unhandled syscall N` 并返回 -ENOSYS（-38），进程可继续或退出
   a. 验收条件：触发未知 syscall → 串口提示 + 返回 -38，内核稳定

### **5.4.2 交互流程**

```plantuml
@startuml
actor "终端用户" as U
participant "GUI 桌面 (快捷键)" as G
participant "Linuxulator" as L
participant "FS 文件系统" as F
participant "页表/物理内存" as P
participant "调度器" as S
participant "syscall 分发" as SC

U -> G : Ctrl+Alt+L
G -> L : linux_exec("HELLO.ELF")
L -> F : fs_read 读 ELF（≤64KB 缓冲）
L -> L : 校验 ELF64/x86-64/ET_DYN
L -> P : 克隆内核页表 + 分配物理帧映射 PT_LOAD
L -> L : 处理 R_X86_64_RELATIVE 重定位
L -> L : 构造用户栈 (argc/argv/envp/auxv)
L -> S : sched_create_user_process_ex(ring3)
U -> SC : 程序 syscall（write/brk/...）
SC -> L : 转发到 linux_syscall（is_linux）
L --> U : 输出 / 退出
@enduml
```

### **5.4.3 异常场景**
1. **文件不存在**
   a. 触发条件：fs_read 未找到路径
   b. 系统行为：返回 -2，不创建进程
   c. 用户感知：运行无响应且无新进程（可加提示）
2. **非合法 Linux ELF**
   a. 触发条件：文件非 ELF / 非 64 位 / 非 x86-64 / 非 PIE
   b. 系统行为：返回 -3 或 -4，串口输出原因
   c. 用户感知：运行失败，内核稳定
3. **页表创建失败**
   a. 触发条件：paging_clone_kernel 失败
   b. 系统行为：返回 -5
   c. 用户感知：运行失败
4. **物理帧耗尽**
   a. 触发条件：pmm_alloc_frame 返回 0
   b. 系统行为：返回 -6，已分配帧保留或释放
   c. 用户感知：运行失败，内核稳定
5. **未处理 syscall**
   a. 触发条件：程序调用子集外系统调用
   b. 系统行为：打印 `[linux] unhandled syscall N`，返回 -38
   c. 用户感知：程序可能报错退出，内核不崩溃

# **6. 数据约束**

## **6.1 模块头部（mod_header_t）**
1. **magic**：必须等于 `MOD_MAGIC`（0x4F534D31），位于 blob 偏移 0
2. **version**：必须等于 `MOD_ABI_VERSION`（1）
3. **entry_off**：入口相对模块基址偏移，固定为 32（MOD_HDRSZ）
4. **size**：整个 blob 字节数（含头部），构建脚本回填，须与文件长度一致
5. **crc32**：blob[32:size) 的 IEEE 802.3 CRC32；为 0 表示跳过校验

## **6.2 可加载模块窗口（虚拟地址）**
1. **CINT 窗口**：0x40000000 ~ 0x80000000（1GB），加载基址固定
2. **JVM 窗口**：0x80000000 ~ 0xC0000000（1GB），加载基址固定
3. 执行前清零"实际使用区域"（按头部 size），独立于内核/堆区（<0x1D000000）

## **6.3 模块磁盘布局（LBA，与 layout.h 一致）**
1. **LBA_MOD_CINT** = 4000000（CINT.MOD）
2. **LBA_MOD_JVM** = 6097152（JVM.MOD = CINT + 2097152）
3. 每模块保留 `MOD_REGION_SECTORS` = 2097152 扇区，区域间不重叠、不越镜像
4. 构建脚本必须校验模块区不覆盖内核/持久化区

## **6.4 Linux ELF 输入约束**
1. **e_ident**：EI_MAG=0x7F'ELF'，EI_CLASS=2（ELFCLASS64）
2. **e_machine**：必须为 0x3E（x86-64）
3. **e_type**：必须为 3（ET_DYN/PIE）
4. 仅支持静态链接（不依赖动态链接器）；`DT_RELA` 中 `R_X86_64_RELATIVE` 必须在加载时处理
5. 加载基址 `LINUX_BASE`=0x28000000；用户栈顶 `LINUX_STACK_TOP`=0x3F000000；加载缓冲上限 64KB

## **6.5 内核镜像与磁盘布局约束**
1. 内核扇区数 ≤ `KERNEL_MAX_SECTORS` = `LBA_USER_SB(3800) - LBA_KERNEL(9)` = 3791
2. 用户数据区（LBA 3800/3801/3810/4000/3960）与模块区（4000000+）必须位于内核之后且互不重叠
3. 镜像容量 `DISK_SECTORS` = 8388608（4GB），所有写入区域必须小于该容量