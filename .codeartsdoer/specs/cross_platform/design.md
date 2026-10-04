# cross_platform 技术设计文档

> 需求来源：`.codeartsdoer/specs/cross_platform/spec.md`
> 目标：将 FSOS 宿主侧开发工具链（构建、打包、运行验证、环境准备）改造为 Windows / macOS / Linux 三平台一致可用，实现"一处源码、三平台构建、产物等价"，同时保持既有 Windows 工作流（`build-mingw.ps1` 系脚本）继续可用。

---

# 一、需求与存量功能关系分析

## 1.1 需求功能与存量功能对比

### 1.1.1 已实现功能

以下功能在存量代码中已实现，且实现形态天然具备跨平台属性（纯 Python 标准库、宿主无关 C/C++ 源码、平台无关链接脚本），可直接复用或仅需轻量包装。

| 需求功能 | 存量功能 | 代码位置 | 匹配度 |
|---------|---------|---------|--------|
| 模块 blob 头部回填（size/CRC32/version） | `patch_mod.py`：读模块文件、写头部字段 | `first/tools/patch_mod.py:20-37` | 100% |
| BT 终端源码拼合与冻结（WithPython 前置步骤） | `bundle_pt.py`：模块化源码拼合为 `pyroot/bt.py` 并生成冻结 C 源 | `first/tools/bundle_pt.py:27-60` | 100% |
| 内核链接脚本（虚拟地址 1M、节布局、DISCARD） | `linker.ld`：`ENTRY(_start)` + `.multiboot/.text/.data/.rodata/.bss` | `first/linker.ld:1-41` | 100% |
| 内核与模块 C/C++ 源码（freestanding、宿主无关） | `kernel/core`、`kernel/drivers`、`user`、`modules`、`mp_port/mp_stub.c` 源码树 | `first/kernel/**`、`first/user/**`、`first/modules/**` | 100% |
| UEFI GPT+FAT32(ESP) 磁盘结构构造 | `make_uefi_disk.py`：手写 PVD/GPT 头、pyfatfs 生成 FAT32 ESP、稀疏写盘 | `first/tools/make_uefi_disk.py:22-296` | 75% |
| 解释器模块编译（freestanding 标志集） | `build-mingw.ps1` 中 MOD 编译段：`-ffreestanding -nostdlib -mno-red-zone -Os` 等 | `first/build-mingw.ps1:241-259` | 75% |
| 产物基础校验（Multiboot2 魔数、体积守卫、扇区数） | `build-mingw.ps1` 中 `d6 50 52 e8` 魔数扫描、2MB 模块守卫 | `first/build-mingw.ps1:205-236,264-265` | 75% |
| MicroPython 禁用形态轻量桩 | `mp_stub.c`：无 python/bt 命令时给出友好提示 | `first/mp_port/mp_stub.c` | 100% |
| UEFI PE 头修正工具 | `fix_uefi_pe.py`：强制 subsystem=10、清空 import 目录 | `first/tools/fix_uefi_pe.py` | 100% |

### 1.1.2 需要扩展的功能

以下功能与需求部分匹配：底层算法或业务逻辑已存在，但其承载形态（PowerShell 脚本、硬编码 Windows 路径、平台绑定参数）需扩展为跨平台抽象。

| 需求功能 | 存量功能 | 差异说明 | 扩展方向 |
|---------|---------|---------|---------|
| 跨平台统一构建编排（NASM→GCC/G++→链接→nm→objcopy→镜像拼接→模块嵌入） | `build-mingw.ps1` 整链（465 行），含 NASM `-f win64 -d MINGW -d MINGW64`、链接 `-Wl,--image-base,0 -Wl,-mi386pep`、objcopy 剥 `.reloc/.pdata/.xdata` | PowerShell + `cmd /c` 包装、平台硬编码格式；需按宿主切换为 ELF 系格式（`elf64` + `elf_x86_64` + 不剥 PE 专属段） | 将构建流程抽象为 Python 编排器（统一驱动），汇编 `-f`、ld 模拟 `-m`/`-Wl`、objcopy 段清单全部经平台注入点取值；保留编译标志（`-m64 -ffreestanding -mgeneral-regs-only` 等）跨平台一致 |
| ISO 打包（El Torito No-Emulation + iso_boot.asm 引导） | `pack_iso.ps1`（纯 PowerShell 手写 ISO9660 卷描述 + Boot Catalog + 两份汇编 iso_boot.asm + 结构自检），另有 `make_iso.py`（软盘仿真模式）并存 | 现行主路径为 PowerShell，无法在 macOS/Linux 运行；`make_iso.py` 为 floppy-emulation，与现行 no-emulation 产物语义不一致 | 将 `pack_iso.ps1` 的 no-emulation 逻辑移植为 Python（`tools/build_iso.py`），吞并 `make_iso.py` 的 floppy-emulation 模式，统一 `--mode` 切换；PS1 保留为薄转发 |
| 启动哨兵运行验证（QEMU 无头 + `FSOS_BOOT_OK` 断言） | `bootcheck.py`：subprocess 启动 QEMU、抓 `-serial` 文件、gdb 读 RIP | 硬编码 Windows 路径：`QEMU = r"C:\Program Files\qemu\qemu-system-x86_64.exe"`、gdb 脚本绝对盘符路径（`bootcheck.py:9,14`）；无超时参数与冒烟分支 | QEMU 经 PATH + 候选位置发现；gdb RIP 检查抽为可选（`--no-gdb`）；新增冒烟模式（admin 登录断言）、超时参数、退出码映射 |
| QEMU 运行入口（`-Run` / 独立运行） | `run-qemu.ps1`：`Get-Command` + 候选路径扫描、`-Verify` 串口捕获 6s | PowerShell 专属；QEMU 发现逻辑硬编码 Windows 安装路径 | 移植为 Python `run_qemu.py`（QEMU 跨平台发现、`-serial file:`、超时强杀、图形模式透传） |
| UEFI 端到端 VM 组装（BOOTX64.EFI 编译 + UEFI 磁盘 + vmdk + VMX） | `make_uefi_vm_auto.ps1`：`cmd /c gcc` 编 `main.c` → `make_uefi_disk.py` → `qemu-img convert` → 手写 VMX（firmware=efi） | PowerShell + `qemu-img.exe` 硬编码路径（`make_uefi_vm_auto.ps1:9,60`）；Linux 下 qemu-img 可用但 VMX 语义不承诺 | 拆分为 Python 步骤：`compile_uefi_efi()`（`-fno-pic -mno-red-zone` 标志跨平台一致）+ 复用 `make_uefi_disk.py` + `qemu-img` 发现 + VMX 模板；Linux 下跳过 VMware 并提示 |
| 镜像拼装（boot+loader+kernel+模块→稀疏 image.img） | `build-mingw.ps1:332-372`：FileStream Seek/Write 稀疏写入、模块 LBA 嵌入 | 依赖 `[System.IO.FileStream]`；布局常量读取为 PowerShell 正则解析 `layout.h` | 以 Python `mmap`/`seek+write` 等价实现，`layout.h` 解析抽为公用解析器（供构建/打包/校验复用） |
| 环境自检 | `check_env.py`：仅检查 pyroot/BT 终端脚本的 Python 运行环境，非工具链四要素 | 缺失 NASM/编译器/QEMU 的存在性、版本、可用性、补齐命令检测 | 扩展为 `detect_host.py`：检测 NASM/CC/Python/QEMU 四要素 + 编译探测（freestanding 最小编译验证目标格式） |
| CLion/IDE 构建配置 | `CMakeLists.txt`：硬编码 `win64` COFF、`-Wl,-mi386pep` | macOS/Linux 下 IDE 索引/编译将产生错误格式 | 新增 `detect_host.cmake` 在配置期按平台注入 NASM 格式/ld 模拟；IDE 编译为辅助路径，非产物权威路径 |
| MicroPython 子构建（WithPython） | `build-mingw.ps1:107-162`：Git Bash 路径候选扫描 + `mingw32-make` | macOS/Linux 原生自带 `sh`/`make`，无需 Git Bash；Windows 需保留候选发现逻辑 | 注入点化 shell 调用：POSIX 直接 `make`；Windows 保留 Git Bash 扫描；`make_uefi_vm_auto` 同参 |

### 1.1.3 需要新增的功能或接口

存量代码中完全没有对应实现、需要从零新增的功能点，按业务模块分组如下。

**模块 A：统一构建入口（Build Driver）**
1. `tools/fsos.py` 单一命令入口：子命令 `build / verify / pack / checkenv / clean / run`，参数语义与 `build-mingw.ps1` 一一对应（`--arch x64|x86`、`--with-python`、`--clean`、`--run`）；输入：架构开关、MicroPython 开关、清理/运行开关；输出：三平台一致的产物清单与退出码。
2. 增量构建缓存：基于文件 mtime 的编译跳过语义（源/头文件时间与目标文件比较，`.d` 依赖文件解析），无源码改动时二次构建编译阶段零动作。
3. 分节日志与错误上下文：统一 `[SECTION]/[PLATFORM]/[TOOL]/[STEP]` 日志结构（含耗时、成败），失败输出"步骤名 + 工具名 + 平台 + 退出码"。
4. 产物完整性校验模块：魔数（`d6 50 52 e8`）、体积守卫（kernel ≤ 布局限制、MOD ≤ 2MB）、扇区/尺寸自检，内建于构建与打包尾部。

**模块 B：平台差异注入点收敛（Platform Injection）**
5. `tools/host_platform.py`（Python 内部数据源）+ `detect_host.sh`（POSIX 键值对输出）+ `detect_host.cmake`（CMake 配置期注入）三形态探测器，输出平台事实（OS 家族、x64/x86 支持、工具存在性、格式映射）。
6. 平台注入点驱动表：路径分隔符、NASM 输出格式（win64/win32 vs elf64/elf32）、NASM 附加宏（`-d MINGW -d MINGW64` vs 空）、调试格式（cv8 vs dwarf）、链接器模拟格式（i386pep/i386pe vs elf_x86_64/elf_i386）、objcopy 剥段清单（PE 剥 `.reloc/.pdata/.xdata` vs ELF 剥 `.eh_frame/.note*` 交由 DISCARD）、本地 shell 调用（`cmd /c` vs `sh -c`）。

**模块 C：跨平台镜像打包**
7. `tools/build_iso.py`：El Torito no-emulation ISO 打包（iso_boot.asm 两遍汇编注入 LBA、PVD/路径表/Boot Catalog 构造、结构自检），并兼容 floppy-emulation 模式。
8. `tools/pack_uefi.py`：UEFI 磁盘端到端（BOOTX64.EFI 编译 + GPT/FAT32 打包 + 模块嵌入 + vmdk 转换 + VMX 生成），Windows/macOS 全量，Linux 跳过 VMware 仅提示。
9. 打包产物校验：ISO PVD/引导目录结构校验、损坏输入镜像时非零退出并定位原因。

**模块 D：跨平台运行与验证**
10. `tools/run_qemu.py`：QEMU 跨平台发现与无头/图形启动，`-drive/-cdrom` 形态切换。
11. `tools/verify_boot.py`（基于 `bootcheck.py` 扩展）：`FSOS_BOOT_OK` 哨兵断言 + RIP 内核范围检查（可选 gdb）+ admin/admin 登录冒烟断言 + 超时与日志路径输出；退出码供 CI 判定。
12. VMware 交互验证辅助：Windows/macOS 保留既有 PS1 辅助脚本；Linux 入口提示不适用。

**模块 E：宿主工具链准备**
13. `tools/detect_host.py` 四要素报告：NASM/C/C++ 编译器/Python 3/QEMU 的存在性（OK/FAIL/SKIP）、版本（低于最低要求标记"建议升级"）、可用性（编译器最小 freestanding 编译探测）、补齐命令（按平台输出 winget/brew/apt/dnf/pacman 形态或官方 URL）。
14. 清理指令（`fsos.py clean`）：仅清除工程生成物（`build/`、`build-mingw/`、`output/`、`iso/` 等），带关键路径安全校验，绝不触碰宿主系统级安装。
15. 安装指引基线：最低版本要求（NASM ≥ 2.14、GCC ≥ 8 / Clang ≥ 12、Python ≥ 3.8、QEMU ≥ 6.0、GNU ld/lld ≥ binutils 2.30），升级动作用户显式触发。

## 1.2 存量功能详细分析

### 1.2.1 `build-mingw.ps1`（构建主链路，465 行）

**接口契约**
- 入参：`-Arch {x64|x86}`（默认 x64）、`-Clean`、`-Run`、`-WithPython`；`$ErrorActionPreference = "Stop"` 全链失败即中止。
- 核心派生变量（`build-mingw.ps1:23-29`）：`$MFlag`= `-m64/-m32`；`$NasmFmt`= `win64/win32`；`$NasmDef`= `-d MINGW -d MINGW64`（仅 64 位加 MINGW64）/ `-d MINGW`；`$LdEmu`= `i386pep/i386pe`；`$ArchName`= `x86-64/i686`。此五组取值即"平台差异注入点"的原始权威来源。
- 出境：`output/kernel.exe`、`kernel.bin`、`kernel_clean.bin`、`kernel.elf`、`CINT.MOD`、`JVM.MOD`、`boot.bin`、`loader.bin`、`image.img`；辅产物 vmdk/vmx、ISO。

**业务规则关键点**
1. 汇编（L48-59）：三个 asm（`start.asm/idt_asm.asm/syscall_asm.asm`）→ COFF obj，`-g -F cv8` 调试。
2. 编译（L70-100）：源码目录显式白名单 `kernel/core + kernel/drivers + user`（避免误收 micropython/ 下的 C 源）；`.c` 与 `.cpp` 分两遍；include 路径含 `mp_port`。`cmd /c` 包装规避 PowerShell 5.1 把 native stderr 当终止错误——这是 PowerShell 特有的调用约束，跨平台后必须用 POSIX shell 等价规避。
3. MicroPython（L107-162）：`bundle_pt.py --frozen` 冻结 BT → Git Bash 候选路径扫描 → `bash -lc "mingw32-make ..."`。Git Bash 兜底逻辑（L125-140）是 Windows-only 的平台差异注入点。
4. 链接（L170-185）：g++ 驱动带 libgcc（解析 `__udivdi3` 等）`-Wl,--image-base,0`（PE RVA==VMA==1M）、`-Wl,-mi386pep`、`-Wl,--gc-sections`、`--allow-multiple-definition`。
5. 转扁平内核（L197-236）：`objcopy --remove-section .reloc/.bss/.pdata/.xdata --strip-debug` → `-O binary` → 扫描 `d6 50 52 e8` 魔数裁剪前导空洞 → 魔数复核 + 扇区数计算。
6. 镜像拼装（L332-372）：稀疏 FileStream，`boot@0`、`loader@512`、`kernel@(1+loaderSectors)*512`，模块按 `layout.h` 的 `LBA_MOD_CINT/LBA_MOD_JVM` 嵌入；`layout.h` 用 UTF8 整体读取 + 正则解析（L288-291），且带磁盘布局重叠校验（L292-311）。
7. 安装器重链接（L377-403）：小镜像模式才执行（`$gbMode` 由磁盘扇区数判定 >256MB 即跳过）；`kernel_clean.bin` 在首次链接后即导出（L222）。
8. VMware/ISO（L405-440）：`qemu-img.exe` 硬编码路径探测；`pack_iso.ps1` 调用被 try/catch 包裹（ISO 失败不阻塞磁盘产物）。

**约束识别**
- PowerShell `cmd /c` 调用模式的必要性（stderr 语义 + @splat 空元素）失配于 POSIX；跨平台编排必须给出替换方案（subprocess + directly invoking tools）。
- 增量构建语义完全缺失（每次全量重编），但 4.1 需求要求保留"文件时间跳过"——需在 Python 编排器中新建（非存量迁移项）。
- 布局常量解析逻辑（`layout.h` 正则 → `$layout` 表）应抽为公用 Python 解析器，避免三处（构建/打包/校验）各写一遍。

### 1.2.2 `bootcheck.py`（启动哨兵验证，63 行）

**接口契约**：入参 `argv[1]=镜像路径`、可选 `--iso`、`--port N`；返回 0/1。核心判定 `BOOT_SENTINEL in sentinel and 0x100000 <= rip < 0x200000`（L56-58）。

**硬编码依赖（跨平台化的阻塞点）**
- `QEMU = r"C:\Program Files\qemu\qemu-system-x86_64.exe"`（L9）—— Windows 安装路径。
- gdb 脚本绝对路径 `e:\project\clion\project_system\first\bootcheck.gdb`（L14）—— 盘符硬编码。
- 固定等待 12 秒（L41）、固定串口临时文件（`tempfile.mktemp` 本身跨平台）。
- `cmd += ["-m", "256", "-display", "none", "-gdb", ...]`—— `-display none` 三平台通用；`-no-reboot` 通用。

**改造评估**：仅需参数化 QEMU 发现（PATH + 候选表 + 环境变量）、gdb 脚本改为临时文件（不再依赖固定路径）、等待时长参数化、增设冒烟（发送登录序列）选项与超时退出；其余 subprocess/logic 天然跨平台。此为"扩展"而非"重写"。

### 1.2.3 ISO 打包双实现（`pack_iso.ps1` 与 `make_iso.py`）

- `pack_iso.ps1`（现行主路径）：纯 PowerShell 手写 ISO9660（PVD/Boot Record/Terminator/Boot Catalog/Path Table/Root Dir）+ `iso_boot.asm` 两遍汇编注入 `KERNEL_ENTRY/KERNEL_LBA/KERNEL_SECT`（L79-106）+ 严格的 8 项结构自检（L295-344，含 Boot Catalog 校验和、CatLBA 偏移 71 兼容、BootLoader 逐字节比对）。兼容约束：Boot Record 的 Catalog LBA 需同时写入偏移 71/72（L226）以兼容 SeaBIOS/VMware，这一经验值必须原样移植。
- `make_iso.py`：floppy-emulation 模式（media_type=2），默认路径 `output/image.img`、`../iso/FSOS.iso`（L201-204），同样纯 Python 标准库——验证了"纯 Python 可行"这一前提。
- 决策：统一为 `tools/build_iso.py`，默认 `--mode noemul`（对齐现行桌面产物语义），`--mode floppy` 保留 make_iso.py 既有能力；`pack_iso.ps1` 降级为参数转发壳（保持 `make_iso` PS1 名称不破坏调用方）。

### 1.2.4 `tools/*.py` 工具链（跨平台基线）

- `make_uefi_disk.py`：纯 Python（`os.path`/`struct`/`subprocess`），唯一非标准库依赖为 `pyfatfs`（L38-39，含 `pkg_resources` shim）。跨平台化要点：pyfatfs 需在 macOS/Linux 可 `pip install`；路径操作已相对化。布局常量（`MOD_CINT_LBA/MOD_JVM_LBA/ESP_START`）与 `layout.h`、`module.h` 的强一致约束需纳入统一常量源。
- `patch_mod.py`、`bundle_pt.py`、`fix_uefi_pe.py`：均为 `os.path` + 标准库，跨平台就绪，仅调用方（PowerShell）需切换。

### 1.2.5 `CMakeLists.txt`（IDE 辅助构建）

- 硬编码 `win64` COFF / `-Wl,-mi386pep`（`first/CMakeLists.txt:13-39`），声明性注释明确"`build-mingw.ps1` 是官方完整构建，CMake 仅用于 IDE 索引/编译/调试"。跨平台后 CMake 仍为辅助路径，但需按平台注入 NASM 格式与 ld 模拟（`detect_host.cmake`），否则 macOS/Linux 下 CLion 编译即失败。
- 增量语义：CMake 自身具备 mtime 增量，可满足 CLion 日常体验；统一驱动（Python）为 CI 与 CLI 的权威路径。

上述存量分析结论：**内核源码、链接脚本、纯 Python 工具（patch_mod/bundle_pt/fix_uefi_pe/make_uefi_disk）是跨平台复用的存量资产；`build-mingw.ps1` 的编排逻辑与平台注入点是"抽象重写"的对象；`bootcheck.py` 与 ISO 打包是"去硬编码/形态移植"的对象；环境自检、增量缓存、统一 CLI、清理指令是全新新增项。**

---

# 二、增量设计方案

## 2.1 实现模型

### 2.1.1 上下文视图

统一构建驱动（`tools/fsos.py`）作为三平台共用的唯一入口，其外部交互如下。上游为各类开发/验证角色与 CI 矩阵 runner；下游为 NASM、交叉编译器/链接器、Python 工具脚本与 QEMU；平台差异通过 `detect_host` 三形态探测器在启动期收敛。

```plantuml
@startuml
!include <C4/C4_Context>
title FSOS 跨平台开发工具链 - 上下文

Person(devWin, "内核开发者 (Windows)", "沿用旧脚本或新统一入口")
Person(devNix, "内核开发者 (macOS/Linux)", "经统一入口完成构建/验证")
Person(qa, "验证/发布人员", "构建+运行+哨兵比对")
Person(ci, "CI 流水线", "三平台矩阵无头执行")

System(fsos, "统一构建驱动 fsos.py", "build/verify/pack/checkenv/clean/run 子命令, 参数语义三平台一致")

System_Ext(nasm, "NASM", "win64/win32 或 elf64/elf32")
System_Ext(toolchain, "C/C++ 工具链", "MinGW-gcc 或 ELF 形态 gcc/clang + ld/lld")
System_Ext(py, "Python 3 (标准库)", "打包/校验/自检脚本载体")
System_Ext(qemu, "QEMU (x86_64)", "运行验证, 输出 FSOS_BOOT_OK 哨兵")
System_Ext(env, "detect_host 三形态", "detect_host.py/.sh/.cmake")

Rel(devWin, fsos, "命令行", "HTTP/CLI")
Rel(devNix, fsos, "命令行", "CLI")
Rel(qa, fsos, "命令行", "CLI")
Rel(ci, fsos, "无头执行", "CLI + 退出码")

Rel(fsos, env, "启动期探测", "进程调用")
Rel(fsos, nasm, "汇编", "进程调用, 高频")
Rel(fsos, toolchain, "编译/链接", "进程调用, 高频")
Rel(fsos, py, "打包/校验", "进程调用, 低频")
Rel(fsos, qemu, "无头启动", "进程调用, 验证期")
@enduml
```

通信契约：统一驱动仅经子进程调用外部工具（无常驻服务）；退出码全链路传递（0 成功 / 非 0 带错误上下文）；QEMU 串口经 `-serial file:` 捕获为轨道文件，供哨兵/冒烟断言读取。

### 2.1.2 服务/组件总体架构

采用"单入口 + 核心编排 + 工具插件"分层。`fsos.py` 解析子命令并装配构建上下文，调用下列内核级组件；业务步骤（汇编/编译/链接/拼装/打包）全部经 `PlatformInjector` 读取平台差异，不直接出现平台条件分支。

```plantuml
@startuml
title 统一构建驱动 - 组件架构

package "统一构建驱动 (tools/fsos.py)" {
  [CLI 解析\nbuild/verify/pack/checkenv/clean/run] as CLI
  [构建装配器 BuildOrchestrator\n(阶段编排/分节日志/错误上下文)] as BO
  [增量缓存 IncrementalCache\n(mtime + .d 依赖)] as IC
}

package "平台注入层" {
  [host_platform.py\n(平台事实 + 注入点驱动表)] as HP
  [detect_host.sh\n(POSIX 键值对)] as SH
  [detect_host.cmake\n(CMake 配置期注入)] as CM
}

package "构建步骤组件 (kernel_build.py)" {
  [ASM 汇编\n(nasm -f 注入)] as CA
  [C/C++ 编译\n(标志集一致)] as CC
  [链接/剥离\n(ld 模拟注入/objcopy)] as CL
  [镜像拼装\n(稀疏写盘 + 模块嵌入)] as IMG
  [布局常量解析\n(layout.h -> 常量源)] as LH
}

package "打包组件" {
  [build_iso.py\n(El Torito noemul/floppy)] as ISO
  [make_uefi_disk.py\n(GPT+FAT32+模块)] as UEFI
  [pack_uefi.py\n(EFI编译+vmdk+VMX)] as PUF
}

package "验证与自检组件" {
  [run_qemu.py\n(QEMU 发现/启动)] as RQ
  [verify_boot.py\n(哨兵+RIP+冒烟断言)] as VB
  [detect_host/env_report.py\n(四要素自检)] as ER
}

CLI --> BO
BO --> IC
BO --> HP
HP --> SH
HP --> CM
BO --> CA
BO --> CC
BO --> CL
BO --> IMG
CA --> LH
IMG --> LH
BO --> ISO : pack
BO --> UEFI : pack
BO --> PUF : pack/verify
BO --> RQ : run/verify
RQ --> VB
BO --> ER : checkenv
@enduml
```

各组件职责：

| 组件 | 职责 | 依赖 |
|------|------|------|
| `fsos.py` | 子命令解析、平台探测触发、退出码出口 | 标准库 `argparse/subprocess/os/pathlib` |
| `BuildOrchestrator` | 步骤有序编排、`[SECTION]` 分节日志、失败错误上下文（步骤+工具+平台+码）、`--clean/--run` 联动 | 全部步骤组件 |
| `IncrementalCache` | 目标文件与源/头 mtime 比较、`.d` 依赖解析、跳过未变编译 | — |
| `host_platform.py` | 平台事实探测与注入点驱动表（全项目唯一平台分支点） | `platform/sysconfig/shutil` |
| `kernel_build.py` | 汇编/编译/链接/剥离/镜像拼装/布局解析的 Python 实现 | `PlatformInjector` |
| `build_iso.py` / `make_uefi_disk.py` / `pack_uefi.py` | 打包三件套 | `PlatformInjector` |
| `run_qemu.py` / `verify_boot.py` | 运行与验证 | `PlatformInjector` |
| `env_report.py` | 四要素自检 + 平台化补齐命令 | `PlatformInjector` |

配置项与取值策略：最低版本要求、QEMU 候选目录、目标大小写规范等集中定义于 `tools/build_config.py`（常量表），经由 `host_platform.py` 组装为平台事实，供全部组件读取。

### 2.1.3 实现设计文档

#### 阶段编排状态流

`build` 子命令执行顺序与既有 `build-mingw.ps1` 完全对齐（保证新旧路径产物等价），仅在第 0 步插入平台探测与增量判定：

```plantuml
@startuml
title build 子命令执行流
start
:解析参数并校验 (arch ∈ {x64,x86}, 非法即退 5);
:PlatformInjector.init() 平台探测 + 注入点装配;
if (--clean 且存在生成物) then (y)
  :清理 build/ + output/ (兼容目录 build-mingw/);
  if (--run 不存在) then (y) stop
  endif
endif
:分节日志 [SECTION] 开始;
:汇编 core 三个 asm (nasm -f <注入> -d <注入>);
:编译 C/C++ 白名单目录 (标志集注入, 增量跳过);
if (--with-python) then (y)
  :bundle_pt.py --frozen (BT 冻结);
  :MicroPython 子构建 (shell 注入: posix make / win git-bash+make);
  note right: 端口缺失 -> 明确指引并不进入伪成功
else (n)
  :编译 mp_stub.o (轻量桩);
endif
:链接内核 (g++/clang++ 驱动, ld 模拟注入, linker.ld);
:nm 解析 _start 线性地址;
:objcopy 剥段/转二进制/魔数裁剪 -> kernel.bin;
:导出 kernel_clean.bin / kernel.elf(可选, 失败仅告警);
:编译 CINT.MOD / JVM.MOD (freestanding 标志) + patch_mod.py 回填;
:汇编 boot.asm / loader.asm (LBA/ENTRY/SECTORS 注入, -f bin 平台无关);
if (镜像 ≤ 256MB) then (yes)
  :稀疏拼装 image.img + 嵌入模块;
  :安装器 payload 重链接 (小镜像模式);
else (no)
  :稀疏拼装 GB 级 image.img + 嵌入模块;
  note right: 安装器 payload 跳过
endif
:产物完整性自检 (魔数/体积/扇区守卫);
:打包 vmdk (qemu-img 发现成功时) + ISO (build_iso.py);
:输出产物清单;
if (--run) then (y)
  :run_qemu.py 无头启动 (哨兵断言);
endif
stop
@enduml
```

错误路径策略：任一阶段非零退出即中止；未产出残缺镜像；错误信息统一 `[BUILD-FAIL] step=<nasm|gcc|ld|objcopy|img|verify> tool=<工具> platform=<win32|darwin|linux> code=<退出码>`。运行验证失败（exit 3）与构建失败（exit 1）退出码分层（spec 6.1.4）。

#### 汇编/链接格式随平台切换（核心注入逻辑）

| 阶段 | Windows/MinGW | macOS/Linux | 注入来源 |
|------|--------------|-------------|---------|
| NASM 汇编格式 | `-f win64`/`-f win32` + `-d MINGW -d MINGW64` | `-f elf64`/`-f elf32`（无 MINGW 宏） | `inject.asm_fmt` / `inject.asm_defs` |
| NASM 调试段 | `-g -F cv8` | `-g -F dwarf` | `inject.nasm_dbg` |
| C/C++ 编译标志 | 完全一致（`-m64/-m32 -ffreestanding -nostdlib -fno-pie -fno-stack-protector -mgeneral-regs-only -fno-asynchronous-unwind-tables -ffunction-sections -fdata-sections`…） | 完全一致 | 常量表（非注入） |
| 链接驱动 | `g++ -Wl,--image-base,0 -Wl,-mi386pep`（或 i386pe） | `ld -m elf_x86_64 -T linker.ld`（或 `clang --target=x86_64-none-elf -fuse-ld=lld`，macOS 需 GNU binutils 交叉形态） | `inject.ld_emu` |
| objcopy 剥段 | `.reloc .bss .pdata .xdata` | ELF 侧无需并剥（`-O binary` 前 `--strip-debug`，`.eh_frame/.note*` 已在 linker.ld DISCARD） | `inject.objcopy_remove` |
| 镜像拼装 | `kernel.bin` 魔数裁剪（`d6 50 52 e8`）等下沉为平台无关算法 | 同左 | 平台无关 |

内核虚拟地址与加载契约（1M、multiboot 头、loader 块加载）三平台不变（spec 6.4.3）；`linker.ld` 的 `.rdata` 行在 ELF 下不匹配输入节即被忽略，无需修改。macOS 无系统 GNU ld，工具链准备须提示安装 ELF 交叉 Binutils（`brew install x86_64-elf-binutils` 提供 `x86_64-elf-ld/objcopy/nm`）或以 clang+lld 形态替代；Linux 直接使用系统 `ld`。

#### 平台差异注入点表（收敛清单）

| 注入点 | 取值来源 | 消费方 | 扩展方式 |
|--------|---------|--------|---------|
| 路径分隔符 | `os.sep` / `pathlib.Path`，禁止硬编码盘符/反斜杠/绝对家目录 | 全部组件 | 新增平台无需改动 |
| NASM 格式/宏 | `detect_host` 平台事实 | `kernel_build.asm` | 增补驱动表条目 |
| 链接模拟格式 | 同左 | `kernel_build.link` | 增补驱动表条目 |
| objcopy 段清单 | 同左 | `kernel_build.strip` | 增补驱动表条目 |
| 本地 shell 调用 | `inject.shell`: `cmd /c`（win）vs `sh -c`（posix） | MicroPython 子构建、ISO 两遍汇编等 | 替换 shell 语义实现 |
| 工具发现（qemu/nasm/gcc/qemu-img） | PATH + 候选表 + 环境变量 | 全部 | 新增候选路径 |

新增平台差异时只增补 `host_platform.py` 驱动表，不修改各业务步骤代码（spec 4.4.1 验收）。

#### 增量构建与产物校验设计

- **增量判定**：对每个 `.c/.cpp/.asm → .o/.obj`，若目标存在且 mtime ≥ 所有源与依赖头（`.d` 由 `-MMD -MF` 生成）则标记跳过；`--clean` 强制全量。CI 无头场景同样生效。
- **产物校验（内建于尾部）**：`kernel.bin` 头部四字节 === `d6 50 52 e8`；`image.img` 长度 === 布局扇区数 × 512 且 boot 扇区 512 字节完整；`CINT.MOD/JVM.MOD` ≤ 2MB 且头部 magic `0x4F534D31` 与 CRC32 已回填；ISO 校验 PVD/引导目录（移植 `pack_iso.ps1` L295-344 的自检项）。任一失败以非零码终止并保留中间产物（spec 5.1.3 异常 3、4.2.2）。

## 2.2 接口设计

### 2.2.1 总体设计

接口分类依据：按用户可见的 CLI 子命令划分（build/verify/pack/checkenv/clean/run），全部经 `tools/fsos.py` 单入口暴露；内部组件间通过 Python 模块级 API（函数签名）协作，不跨进程。接口命名与 spec.md 领域术语、既有 PowerShell 参数语义保持一致（`-Arch`→`--arch`、`-WithPython`→`--with-python`、`-Clean`→`--clean`、`-Run`→`--run`）。

| 接口 | 类型 | 稳定性 | 说明 |
|------|------|--------|------|
| `fsos.py build` | CLI | 稳定 | 与 build-mingw.ps1 语义一一对应的统一构建 |
| `fsos.py verify` | CLI | 稳定 | 哨兵/RIP/冒烟运行验证（对应 bootcheck.py + run-qemu.ps1 -Verify） |
| `fsos.py pack` | CLI | 稳定 | ISO/UEFI/vmdk 打包（对应 pack_iso.ps1 / make_uefi_vm_auto.ps1） |
| `fsos.py checkenv` | CLI | 稳定 | 工具链四要素自检（新增，对应 spec 5.4） |
| `fsos.py clean` | CLI | 稳定 | 工程生成物清理（新增，spec 5.4.1 规则 4） |
| `fsos.py run` | CLI | 稳定 | QEMU 图形/无头运行（对应 run-qemu.ps1） |
| `host_platform.py` 模块 API | 内部库 | 稳定 | 平台事实与注入点驱动表，全项目唯一平台分支点 |
| `build_config.py` 常量表 | 内部库 | 稳定 | 最低版本、容量守卫、大小写规范等全局常量 |
| `verify_boot.py` 模块 API | 内部库 | 实验 | 供 CI 与 pack 流程复用哨兵断言 |

版本管理：CLI 无对外版本化契约（私有工具链）；`fsos.py --help` 输出与 spec 5.5.1 规则 2 的"三平台 `--help` 等价形态输出相同选项与说明"一致。内部模块 API 若变更需同步三平台验证矩阵。

### 2.2.2 接口清单

#### `fsos.py build` —— 统一构建

```text
fsos build [--arch x64|x86] [--with-python] [--clean] [--run]
```

- **业务说明**：完成汇编→编译→链接→剥离→镜像拼装→模块嵌入→打包的完整链路；`--clean` 先清生成物；`--run` 构建成功后无头运行并断言哨兵。
- **前置条件**：NASM/编译器/Python3 可用（缺失时报 `checkenv` 补齐命令并 exit 4）；`--with-python` 时要求 `micropython/ports/fsos` 存在否则明确指引（exit 1）。
- **后置条件**：`output/` 下产出 `kernel.exe|kernel.elf`、`kernel.bin`、`kernel_clean.bin`、`CINT.MOD`、`JVM.MOD`、`boot.bin`、`loader.bin`、`image.img`；`iso/FSOS.iso`（非 GB 模式）；`output/vmware/image.vmdk`（qemu-img 可用时）；`--run` 时输出验证结论。
- **异常映射**：参数非法 → 5；工具缺失 → 4；构建阶段失败（汇编/编译/链接/剥离/拼装/模块）→ 1；产物校验失败 → 2；运行验证失败 → 3（不掩盖产物已生成的事实）。
- **典型调用**：
  ```text
  # Windows / macOS / Linux 三平台等价
  python tools/fsos.py build --arch x64 --with-python
  python tools/fsos.py build --arch x86 --clean
  ```

#### `fsos.py verify` —— 运行与哨兵验证

```text
fsos verify <path> [--mode auto|drive|cdrom|uefi] [--smoke] [--timeout 30] [--no-gdb]
```

- **业务说明**：以 QEMU 无头启动镜像，捕获 `-serial file:` 输出，断言 `FSOS_BOOT_OK` 哨兵；`--smoke` 追加 admin/admin 登录与主界面标记冒烟；`--mode uefi` 走 UEFI 磁盘（配合 OVMF 固件，缺失时提示后跳过）。
- **前置条件**：目标镜像存在且格式受支持；QEMU 可用（缺失 exit 4 并给出补齐命令）。
- **后置条件**：输出验证结论（哨兵是否存在、RIP 范围、冒烟结果）与退出码；失败时携带串口日志路径。
- **异常映射**：哨兵超时 → 3（携带日志路径与失败摘要）；登录冒烟失败 → 3（定位用户子系统层失败提示）；镜像不合法 → 2。
- **典型调用**：
  ```text
  python tools/fsos.py verify output/image.img --smoke --timeout 40
  python tools/fsos.py verify iso/FSOS.iso --mode cdrom
  ```

#### `fsos.py pack` —— 跨平台镜像打包

```text
fsos pack [--iso] [--uefi] [--vmdk] [--all]
```

- **业务说明**：`--iso` 经 `build_iso.py` 生成 El Torito no-emulation ISO（默认）或 floppy-emulation（`--mode floppy`）；`--uefi` 经 `pack_uefi.py` 完成 BOOTX64.EFI 编译→UEFI 磁盘→vmdk→VMX；Linux 下 `--vmdk/--uefi` 的 VMware 子步骤提示跳过原因但不阻塞其余流程（spec 5.2.1 规则 3）；`--all` 组合默认项。
- **前置条件**：`output/image.img`、`output/kernel.bin`、`output/kernel.exe` 已由 `build` 产出（缺失提示先构建，exit 1，不生成空产物）。
- **后置条件**：`iso/FSOS.iso`、`output/uefi_disk.img`、`output/BOOTX64.EFI`、UEFI vmdk/VMX 按需产出；全部产物经魔数/大小/PVD 自检。
- **异常映射**：ISO 结构损坏中途删除半成品 → 2；UEFI 固件缺失仅验证受限，打包照常 → 0（带提示）。
- **典型调用**：
  ```text
  python tools/fsos.py pack --all
  python tools/fsos.py pack --iso --mode floppy   # 复刻 make_iso.py 旧行为
  ```

#### `fsos.py checkenv` —— 工具链环境自检

```text
fsos checkenv [--json]
```

- **业务说明**：检测 NASM、C/C++ 编译器、Python 3、QEMU 四要素（存在性/版本/可用性/补齐命令）；编译器可用性以最小 freestanding 编译探测确认目标格式可生成（非仅 PATH 存在）；版本低于最低要求标记"建议升级"，升级需用户显式触发。
- **前置条件**：Python 3 可用（工具本身运行前提）。
- **后置条件**：输出四要素表格或 JSON（`--json` 供 CI 解析）；任一 FAIL 给出 winget/brew/apt/dnf/pacman 形态的补齐命令或官方 URL（spec 6.3 规则 4）。
- **异常映射**：全部关键工具 FAIL → 4；部分缺失 → 0（报告为准，退出码不阻断报告）。
- **典型调用**：
  ```text
  python tools/fsos.py checkenv      # 三平台形态一致
  python tools/fsos.py checkenv --json
  ```

#### `fsos.py clean` —— 工程生成物清理

```text
fsos clean [--all]
```

- **业务说明**：清理 `build/`、`build-mingw/`（兼容旧目录）、`output/` 下全部生成物与 `iso/FSOS.iso`；`--all` 含虚拟化辅助产物。仅触碰工程目录，绝不卸载/修改宿主环境安装（spec 5.4.1 规则 4）。
- **前置条件**：执行前校验工程关键路径存在（`first/kernel`、`first/linker.ld`），防误删根目录（spec 5.4.3 异常 3）。
- **后置条件**：工程恢复无生成物状态；宿主 NASM/编译器/QEMU 等不动。
- **典型调用**：
  ```text
  python tools/fsos.py clean
  ```

#### `host_platform.py` 模块 API（内部契约）

```text
inject: PlatformInjector            # 装配后的平台事实（下述数据模型）
detect(platform=None) -> PlatformFacts
resolve_tool(names, candidates, envs) -> str|None     # PATH+候选表+环境变量工具发现
shell_cmd(argv, **kw) -> subprocess 结果               # cmd /c（win）vs 直接 POSIX 调用
```

- **业务说明**：全项目唯一平台分支点；新增平台差异仅增补此处驱动表。
- **异常映射**：平台未识别 → 视为 POSIX 兜底并告警；探测失败给出具体工具名。

## 2.3 数据模型

### 2.3.1 设计目标

1. 支撑三平台一致的构建/打包/验证/自检数据流：同一份源码树在三个宿主产出等价（字节可不同、行为一致）的产物。
2. 平台差异以数据驱动（驱动表）而非代码分支承载：新增平台只需增补 `PlatformInjector` 条目。
3. 布局常量单一权威源：磁盘扇区数、模块 LBA、持久化区边界等强一致约束（`layout.h` 与 `make_uefi_disk.py` 间曾有手工粘贴风险）收敛为统一常量解析，构建/打包/校验共用。
4. 性能目标（spec 4.1）：增量构建零重复编译；自检 ≤ 10 秒；三平台单次构建差异 ≤ 2 倍。
5. 与存量兼容：`build-mingw.ps1` 继续可用且产出经哨兵判定等价（spec 4.5.1）。

### 2.3.2 模型实现

核心领域对象与关系（类图仅含属性与方法签名，不含技术字段）：

```plantuml
@startuml
title 数据模型 - 构建上下文与平台注入

class PlatformFacts {
  + family: "Windows" | "macOS" | "Linux"
  + arch_bits: 64 | 32
  + path_sep: str
  + tools: dict[str, str]        # 工具名 -> 发现路径
}

class PlatformInjector {
  + asm_fmt: str                 # "win64"/"elf64"/...
  + asm_defs: list[str]          # ["-d MINGW","-d MINGW64"] / []
  + nasm_dbg: str                # "cv8" / "dwarf"
  + ld_emu: str                  # "i386pep" / "elf_x86_64"
  + objcopy_remove: list[str]    # PE 专属段清单
  + shell: "cmd" | "posix"
  + new(PlatformFacts) -> PlatformInjector
}

class BuildConfig {
  + min_nasm: str
  + min_gcc: str
  + min_python: str
  + min_qemu: str
  + mod_size_guard: int          # 2MB
  + boot_size: int               # 512
  + flags_common: list[str]      # 跨平台一致编译标志
}

class LayoutMap {
  + disk_sectors: int
  + lba_user_sb / lba_user_rec / lba_fs_dir / lba_fs_data / lba_sysconf: int
  + lba_mod_cint / lba_mod_jvm: int
  + parseLayoutH() -> LayoutMap
}

class BuildContext {
  + arch: "x64" | "x86"
  + with_python: bool
  + clean / run: bool
  + inject: PlatformInjector
  + layout: LayoutMap
  + cfg: BuildConfig
  + work_dir / out_dir: Path
}

class ArtifactReport {
  + files: list[ArtifactInfo]
  + verify() -> bool             # 魔数/体积/扇区校验
}

PlatformFacts "1" --> "1" PlatformInjector
BuildConfig --> PlatformInjector : 注入补充
LayoutMap --> BuildContext
BuildContext "1" o-- "1" PlatformInjector
BuildContext "1" o-- "1" LayoutMap
BuildContext "1" o-- "1" BuildConfig
BuildContext "1" --> "0..*" ArtifactReport
@enduml
```

**对象生命周期与持久化**
- `PlatformFacts/PlatformInjector`：每次 CLI 调用启动期构建，无跨进程持久化；`detect_host.sh` 输出键值对供 shell 场景（CI 预检）读取，`detect_host.cmake` 供 CLion 配置期注入。
- `LayoutMap`：从 `first/layout.h` 解析（UTF-8 整体读取 + 正则），进程内缓存；解析失败即中止构建（与存量 PS1 行为一致）。
- `ArtifactReport`：构建/打包尾部生成，校验失败即抛错中止；产物文件布局（`output/` 下名称）与存量完全一致以保证兼容（spec 4.5.3）。

**存储/兼容策略**
- 目录对齐：统一驱动在 Windows 沿用 `build-mingw/` 作中间产物目录（保证新旧路径可直接比对），macOS/Linux 使用 `build/`；`output/` 三平台同名同构。清理与 CI 校验均按此约定。（若后续要求三平台目录逐字节一致，可将 Windows 也切换为 `build/` 并在 `clean` 中兼容旧目录——两者见迁移策略分级。）
- 镜像内文件名确定大小写（`KERNEL.BIN/README.TXT/BOOT.BIN/IMAGE.IMG`），规避 macOS 大小写不敏感与 Linux 敏感差异（spec 6.4.5）。

## 2.4 迁移策略（保持旧 Windows 脚本兼容）

### 2.4.1 兼容目标与原则

- 存量 `build-mingw.ps1` 及其配套（`pack_iso.ps1`、`run-qemu.ps1`、`make_uefi_vm_auto.ps1`、`make_hdd_vm.ps1`、`new-vm-from-iso.ps1`、`_boot_check.ps1`、`verify-*.ps1` 等）在迁移期内**全部继续可用**（spec 4.5.1 规则 1：新旧两路径产出镜像的可引导性校验结果一致）。
- 新旧两套入口共享同一源码树与同一 `linker.ld`、同一 `boot/` 汇编源、同一 `layout.h` 权威常量；仅中间产物目录与驱动脚本不同。
- 行为差异隔离：新功能/缺陷修复优先落到统一驱动（Python）；Windows 侧 PowerShell 仅作薄适配或按需回退，不引入双份逻辑漂移。

### 2.4.2 三阶段迁移路径

| 阶段 | 动作 | 验收判据 |
|------|------|---------|
| **阶段 A（并行可用）** | `tools/fsos.py` 四个子命令在 Windows 可达；新增 `fsos.py build` 与 `build-mingw.ps1` 并存；同一源码分别走新旧路径构建，镜像均通过 QEMU 哨兵断言 | 新旧产物 `FSOS_BOOT_OK` 一致性 100%（spec 4.5.1 验收条件） |
| **阶段 B（统一收敛）** | `pack_iso.ps1`/`run-qemu.ps1` 等降级为"转发到 fsos.py"的薄壳（保留文件名与参数）；Windows 开发者文档推荐主路径切到 `fsos.py`；PS1 新增 `-UseLegacy` 开关显式走旧逻辑 | 旧调用方（脚本/文档/CI）无需改动仍可运行 |
| **阶段 C（Windows 收编）** | `build-mingw.ps1` 重构为薄适配器（参数转发 `fsos.py build --platform win32`）；平台差异全部收敛于 `host_platform.py`；Windows 中间目录切换为 `build/`（`clean` 兼容旧 `build-mingw/`） | Windows 工作流与 macOS/Linux 完全同一代码路径，产物目录三平台逐一比对一致（spec 4.5.3） |

### 2.4.3 兼容保障机制

1. **等价性验证门禁**：阶段 A/B 期间，CI Windows runner 对同一 commit 分别跑 `build-mingw.ps1 -WithPython` 与 `fsos.py build --with-python`，比较两产物在 QEMU 下的哨兵与冒烟结果一致；差异即阻断合并。
2. **常量单一来源**：磁盘布局/模块 LBA 等强一致约束在迁移期仍以 `layout.h` 为准（PS1 与 Python 均解析同一头文件），杜绝双份维护失同步。
3. **产物命名/目录冻结**：`output/kernel.bin、kernel_clean.bin、kernel.elf、CINT.MOD、JVM.MOD、boot.bin、loader.bin、image.img、iso/FSOS.iso` 名称与布局在迁移全程不变（spec 6.2/4.5.3）。
4. **回退走廊**：任一版本发现统一驱动行为偏差，可临时切回旧脚本（阶段 A/B 天然支持），待修复后回归。
5. **清理兼容**：`fsos.py clean` 同时清 `build/` 与 `build-mingw/`，确保从旧工作流切换后无陈旧中间产物干扰增量判定。

### 2.4.4 迁移期禁止项

- 禁止在内核 C/C++ 源码或 `boot/` 汇编中引入任何平台相关预处理分支（内核层必须保持宿主无关，spec 1.4 规则 3）。
- 禁止同时改动新旧两套构建脚本的同一业务语义而不先跑等价性门禁。
- 禁止在未完成工具链四要素自检的宿主上推广统一驱动（保证 macOS/Linux 首用体验=Windows 既有体验）。

---

> 设计文档结束。与需求映射：§2.1→spec 5.1/5.5，§2.2→spec 5.1-5.4 接口契约，§2.3→spec 6.1-6.4，§2.4→spec 4.5/5.5.1；关键平台差异（6.4 清单）全部收敛于 §2.1.3 注入点表与 `host_platform.py`。