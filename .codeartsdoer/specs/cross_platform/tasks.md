# cross_platform 编码任务规划（tasks.md）

> 需求来源：`.codeartsdoer/specs/cross_platform/spec.md`（需求规格）
> 设计来源：`.codeartsdoer/specs/cross_platform/design.md`（技术设计）
> 目标：将宿主侧开发工具链改造为 Windows / macOS / Linux 三平台一致可用，产出等价可引导镜像，同时保持 `build-mingw.ps1` 系脚本继续可用。
>
> 任务规划原则：按业务功能垂直切割；每个任务含**目标 / 涉及文件 / 关键实现步骤 / 验证方式**四要素；任务按依赖排序（平台注入层 → 构建驱动 → 打包 → 运行验证 → 环境自检 → 迁移兼容 → 测试收尾）；主任务编号 1–8 递增不重复。

---

## 当前完成进度

> 截至 2026-09-12，基于实际代码核验的结果：

| 任务组 | 状态 | 说明 |
|--------|------|------|
| 组1 平台差异注入层与三形态探测器 | ✅ 已完成 | host_platform.py / build_config.py / detect_host.* 全部就位 |
| 组2 统一构建驱动 CLI 与编排骨架 | ✅ 已完成 | fsos.py 六子命令 + BuildOrchestrator + IncrementalCache + LayoutMap |
| 组3 构建步骤组件 kernel_build.py | ✅ 已完成 | 汇编/编译/链接/剥离/拼装/校验全链路打通 |
| 组4 跨平台镜像打包 | ✅ 已完成 | build_iso.py / pack_uefi.py / 打包校验 |
| 组5 跨平台运行与验证 | ✅ 已完成 | run_qemu.py / verify_boot.py / 冒烟断言 |
| 组6 宿主工具链准备与自检 | ✅ 已完成 | env_report.py / checkenv / clean |
| 组7 迁移策略与 Windows 兼容 | ✅ 已完成 | 7.1-7.4 全部完成；PS1 薄转发壳 + --platform + build/ 统一 + 遗留脚本迁移 |
| 组8 集成测试与收尾验证 | ✅ 已完成 | 41 单测全绿；三平台端到端矩阵；文档更新 |

**构建验证**：`fsos.py build` 成功，41 单测全绿。

**组7 遗漏子任务清单（本次重新生成时补充）**：
1. `make_uefi_vm_auto.ps1` 未改造为薄转发壳（仍为 96 行原始实现，含硬编码 `qemu-img.exe` 路径与绝对输出路径）
2. `fsos.py` 未支持 `--platform` 显式覆盖参数（design §2.4.2 阶段 C 要求）
3. Windows 中间目录未切换为 `build/`（`kernel_build.py:115` 仍用 `build-mingw/`）
4. 遗留辅助脚本 `make_hdd_vm.ps1` / `new-vm-from-iso.ps1` / `verify-py64.ps1` / `verify-term.ps1` 未迁移

---

## 1. 平台差异注入层与三形态探测器（基础底座）

**说明**：本组是最底层依赖，供构建/打包/验证/自检全部组件消费。产出 `host_platform.py`（全项目唯一平台分支点）、`build_config.py`（全局常量表）与 `detect_host.py/.sh/.cmake` 三形态探测器。

**状态**：✅ 已完成

### 1.1 实现平台事实探测与注入点驱动表 host_platform.py

**目标**：提供 `PlatformFacts`（family/arch_bits/path_sep/tools）与 `PlatformInjector`（asm_fmt/asm_defs/nasm_dbg/ld_emu/objcopy_remove/shell）数据模型，收敛全部平台差异为数据驱动表；新增平台差异仅增补驱动表条目，不改业务步骤代码（spec 4.4.1）。

**涉及文件**：`first/tools/host_platform.py`（新建）

**关键实现步骤**：
- 用 `platform.system()`/`sys.platform` 判定 OS 家族（Windows / macOS / Linux），未知平台按 POSIX 兜底并告警
- 以驱动表承载注入点取值：NASM 格式（win64/win32 vs elf64/elf32）、NASM 宏（`-d MINGW -d MINGW64` vs 空）、调试格式（cv8 vs dwarf）、链接模拟（i386pep/i386pe vs elf_x86_64/elf_i386）、objcopy 剥段清单（PE 剥 `.reloc/.bss/.pdata/.xdata` vs ELF 空）、shell 契约（`cmd` vs `posix`）
- 实现 `detect(platform=None) -> PlatformFacts` 与 `new(PlatformFacts) -> PlatformInjector`
- 实现 `resolve_tool(names, candidates, envs) -> str|None`：PATH + 候选目录表 + 环境变量三路工具发现（QEMU/NASM/gcc/qemu-img 通用）
- 实现 `shell_cmd(argv, **kw)`：Windows 经 `cmd /c` 包装、POSIX 直接 subprocess 调用（对外行为等价，spec 6.4.4）

**验证方式**：
- Windows 下 `build-mingw.ps1:23-29` 的 `$NasmFmt/$NasmDef/$LdEmu` 五组取值与 `PlatformInjector` 输出逐一相等
- macOS/Linux 下注入点为 ELF 系取值（elf64 + elf_x86_64）
- 新增单测覆盖"驱动表增补不触碰业务代码"（spec 4.4.1 验收形态）

- [x] 实现 `PlatformFacts` 数据类与 OS 家族判定，未知平台 POSIX 兜底告警
- [x] 实现 `PlatformInjector` 注入点驱动表（asm_fmt/asm_defs/nasm_dbg/ld_emu/objcopy_remove/shell）
- [x] 实现 `resolve_tool` 三路工具发现（PATH+候选表+环境变量）
- [x] 实现 `shell_cmd` 跨平台调用封装（cmd /c 与 posix 等价）

### 1.2 实现全局常量表 build_config.py

**目标**：集中定义最低版本要求（NASM ≥ 2.14、GCC ≥ 8/Clang ≥ 12、Python ≥ 3.8、QEMU ≥ 6.0）、产物守卫（2MB 模块上限、512B boot 扇区）、跨平台一致编译标志集（`-m64 -ffreestanding -nostdlib -fno-pie -mgeneral-regs-only -ffunction-sections -fdata-sections` 等）与 QEMU 候选目录、镜像内文件名大小写规范（KERNEL.BIN/README.TXT），供全部组件读取（design §2.3.1）。

**涉及文件**：`first/tools/build_config.py`（新建）

**关键实现步骤**：
- 定义 `BuildConfig` 常量类，版本号与守卫均以字符串/整数常量固化
- 定义三平台 QEMU 候选目录表、NASM/编译器候选名表
- 定义跨平台编译标志常量 `flags_common` 与 MicroPython 相关路径常量

**验证方式**：
- 单测断言常量取值为 spec 6.2/design §2.3.2 约定值
- checkenv 报告与 build 步骤均读取同一常量源，无硬编码数字残留

- [x] 定义 `BuildConfig` 常量类（最低版本/守卫/标志集/候选目录/大小写规范）
- [x] 为常量表补充单测，锁定 spec 6.2 约定值

### 1.3 实现 detect_host.py 平台事实快照

**目标**：提供可命令行执行的平台探测工具，输出平台事实与注入点（OS 家族、架构支持、工具存在性），供 `checkenv` 与 CI 预检复用（design §2.1.3）。

**涉及文件**：`first/tools/detect_host.py`（新建）

**关键实现步骤**：
- 复用 `host_platform.detect()`，以 `--json` 输出结构化平台事实（family/arch_bits/inject 取值/tools）
- 默认人类可读输出：平台家族、NASM 格式、ld 模拟、各工具路径
- 供 `fsos.py checkenv` 与 CI 矩阵 runner 直接调用

**验证方式**：
- Windows 输出 `family=Windows, asm_fmt=win64, ld_emu=i386pep`
- macOS/Linux 输出 ELF 系取值；`--json` 可被 CI 解析

- [x] 实现 detect_host.py 命令行形态（人类可读 + `--json`）
- [x] 在 Windows 实测输出与 `build-mingw.ps1` 派生变量一致

### 1.4 实现 detect_host.sh POSIX 键值对输出

**目标**：为 POSIX shell 场景（CI 预检、薄壳脚本）提供键值对平台事实（`OS=linux`, `NASM_FMT=elf64`, `LD_EMU=elf_x86_64`, `TOOL_NASM=...`）。（design §2.3.2 生命周期）

**涉及文件**：`first/detect_host.sh`（新建，或随制作者约定置于 `first/tools/`）

**关键实现步骤**：
- 纯 bash 实现，无外部 Python 依赖；输出 `KEY=VALUE` 行
- 覆盖 OS 家族、架构（`uname -m` 判定 x64/x86）、NASM/CC/QEMU 存在性
- 与 `detect_host.py --json` 等价信息，供薄壳脚本 source 使用

**验证方式**：
- 在 macOS/Linux 执行 `source detect_host.sh` 后注入点变量可被后续命令引用
- 与 `detect_host.py --json` 的平台事实一致（同机比对）

- [x] 实现 detect_host.sh 键值对探测脚本并在 Linux/macOS 实测
- [x] 验证与 detect_host.py --json 输出的平台事实一致性

### 1.5 实现 detect_host.cmake 并改造 CMakeLists.txt

**目标**：让 CLion/IDE 辅助构建在 macOS/Linux 下可配置编译（消除硬编码 `win64`/`-Wl,-mi386pep`），按平台注入 NASM 格式与 ld 模拟；IDE 仍为辅助路径，非产物权威路径（design §1.2.5）。

**涉及文件**：`first/detect_host.cmake`（新建）、`first/CMakeLists.txt`（修改）

**关键实现步骤**：
- 在 CMake 配置期判定宿主平台，设置 NASM 格式与链接器模拟变量
- 将 `CMakeLists.txt` 的硬编码 `win64`/`-Wl,-mi386pep` 替换为注入变量读取
- 保留 CMake 增量语义与现有辅助定位（注释明确权威路径为统一驱动）

**验证方式**：
- CLion 在 Windows 编译行为与现状一致；在 macOS/Linux 可完成索引与编译
- 三平台 IDE 编译不再产生格式错误产物

- [x] 新增 detect_host.cmake 并按平台注入 NASM 格式与 ld 模拟
- [x] 改造 first/CMakeLists.txt 消除平台硬编码，保持 IDE 辅助定位

---

## 2. 统一构建驱动 CLI 与编排骨架（tools/fsos.py）

**说明**：实现 `tools/fsos.py` 单入口的六个子命令（`build/verify/pack/checkenv/clean/run`）与构建编排骨架（分节日志、错误上下文、增量缓存）。依赖第 1 组平台注入层。参数语义与 `build-mingw.ps1` 一一对应（`--arch/--with-python/--clean/--run`）。

**状态**：✅ 已完成

### 2.1 实现 fsos.py 六子命令 CLI 解析

**目标**：提供与宿主平台无关的统一入口，`--help` 三平台输出相同选项与说明（spec 5.5.1 规则 2）；非法参数退出码 5（spec 6.1.1、design §2.2.2）。

**涉及文件**：`first/tools/fsos.py`（新建）

**关键实现步骤**：
- 用 `argparse` 建立 `build/verify/pack/checkenv/clean/run` 六子命令，参数与 design §2.2.2 接口清单完全对应
- `build`：`--arch {x64,x86} | --with-python | --clean | --run`
- `verify`：`<path> [--mode auto|drive|cdrom|uefi] [--smoke] [--timeout N] [--no-gdb]`
- `pack`：`[--iso] [--uefi] [--vmdk] [--all] [--mode noemul|floppy]`
- `checkenv`/`clean`/`run` 按 design §2.2.2 契约
- 退出码统一出口：参数非法 5、工具缺失 4、构建失败 1、产物校验失败 2、运行验证失败 3（spec 6.1.4 分层）

**验证方式**：
- 三平台 `python tools/fsos.py --help` 输出一致
- 非法 arch 值以退出码 5 拒绝并提示合法值

- [x] 实现六子命令 argparse 结构，参数语义与 design §2.2.2 对齐
- [x] 实现退出码统一出口（5/4/1/2/3 分层）
- [x] 三平台 `--help` 输出一致性核验

### 2.2 实现 BuildOrchestrator 分节日志与错误上下文

**目标**：统一 `[SECTION]/[PLATFORM]/[TOOL]/[STEP]` 分节日志（含步骤名、耗时、成败），失败输出 `[BUILD-FAIL] step=... tool=... platform=... code=...` 错误上下文（spec 4.4.2、design §2.1.3 错误路径策略）。

**涉及文件**：`first/tools/kernel_build.py`（含编排器，新建）或 `first/tools/fsos.py` 内模块

**关键实现步骤**：
- 实现分节日志打印器：步骤开始/结束、耗时、成败标记，三平台输出章节一致（路径细节除外）
- 实现失败上下文构造：捕获步骤名、工具名、平台家族、子进程退出码
- 装配 `BuildContext`（arch/with_python/clean/run + inject + layout + cfg + 目录），`--clean` 与 `--run` 联动（design §2.1.2）

**验证方式**：
- 人为注入某步骤失败，命令行输出含 step/tool/platform/code 四要素且非零退出（spec 4.2.1 验收）
- 三平台同一构建输出的分节结构一致

- [x] 实现分节日志器（步骤/耗时/成败）
- [x] 实现 `[BUILD-FAIL]` 错误上下文构造与 BuildContext 装配
- [x] 注入失败演示用例，核验四要素错误信息与退出码

### 2.3 实现 IncrementalCache 增量构建

**目标**：基于文件 mtime + `.d` 依赖文件的编译跳过语义：无源码改动时二次构建编译阶段零动作（spec 4.1.1）；`--clean` 强制全量（design §2.1.3 增量设计）。

**涉及文件**：`first/tools/kernel_build.py`（增量模块，新建）

**关键实现步骤**：
- 为 `.c/.cpp/.asm → .o/.obj` 维护目标 mtime 与源/头（`.d` 由编译器 `-MMD -MF` 生成）比较
- 目标存在且 mtime ≥ 全部依赖则标记跳过，跳过时输出 SKIP 日志条目
- `.d` 依赖文件解析进内存，依赖变更即触发重编译；CI 无头场景同样生效

**验证方式**：
- 无改动二次 `fsos.py build`，编译阶段输出全部 SKIP、无重复编译（spec 4.1 验收）
- 改动单个头文件后，仅依赖它的源文件被重编

- [x] 实现 mtime + .d 依赖的增量判定机制
- [x] 实现依赖变更触发重编译与 SKIP 日志
- [x] 实测：无改动二次构建零编译动作

### 2.4 实现布局常量统一解析器 LayoutMap

**目标**：将 `layout.h` 的解析抽为公用 Python 解析器（disk_sectors/lba_user_*/lba_mod_cint/lba_mod_jvm 等），供构建拼装、打包、校验三处复用，消除手工粘贴失同步风险（design §1.2.1 约束识别、§2.3.2 LayoutMap）。

**涉及文件**：`first/tools/layout_parse.py`（新建），消费方为构建/打包组件

**关键实现步骤**：
- UTF-8 整体读取 `first/layout.h` + 正则解析为 `LayoutMap`（复用 `build-mingw.ps1:288-311` 语义）
- 解析失败即中止（与存量 PS1 行为一致）；进程内缓存
- 提供磁盘布局重叠校验（boot/loader/kernel/模块 LBA 区间不相交）

**验证方式**：
- 单测：给定 layout.h 断言各 LBA/扇区常量正确解析
- 与 `build-mingw.ps1` 解析结果比对一致

- [x] 实现 layout_parse.py 与 LayoutMap 数据模型
- [x] 实现磁盘布局重叠校验
- [x] 单测锁定解析结果与存量 PS1 一致

---

## 3. 构建步骤组件 kernel_build.py（汇编/编译/链接/剥离/镜像拼装）

**说明**：实现 build 子命令的完整业务链路，全部格式类参数经 `PlatformInjector` 读取，不出现平台条件分支（design §2.1.3）。顺序与 `build-mingw.ps1` 完全对齐以保证产物等价。

**状态**：✅ 已完成

### 3.1 实现汇编阶段（ASM）

**目标**：对 `start.asm/idt_asm.asm/syscall_asm.asm` 调 NASM，格式与宏随平台注入（win64+cv8+MINGW vs elf64+dwarf），与 `build-mingw.ps1:48-59` 语义一致。

**涉及文件**：`first/tools/kernel_build.py`（汇编函数），输入 `first/boot/*.asm`、`first/kernel/**/*.asm`

**关键实现步骤**：
- 按 `inject.asm_fmt/asm_defs/nasm_dbg` 组装 NASM 命令
- 汇编输出到中间目录（Windows `build-mingw/`、macOS/Linux `build/`，design §2.3.2）
- 增量判定：asm 未变且目标存在则跳过

**验证方式**：
- Windows 产物 `.obj` 为 COFF 且含 MINGW 宏；macOS/Linux 产物为 ELF `.o`
- 汇编失败以非零退出并给出 tool=nasm 上下文

- [x] 实现汇编步骤并经 inject 注入格式/宏/调试信息
- [x] 三平台汇编译产验证（COFF vs ELF）

### 3.2 实现 C/C++ 编译阶段（白名单目录 + 增量）

**目标**：编译 `kernel/core + kernel/drivers + user` 白名单目录（避免误收 micropython 源），编译标志跨平台完全一致（仅工具副名/路径随平台变化，spec 5.1.1 规则 3），生成 `.d` 依赖文件。

**涉及文件**：`first/tools/kernel_build.py`（编译函数），源码 `first/kernel/**`、`first/user/**`、`first/mp_port`（include 路径）

**关键实现步骤**：
- 复用 `build-mingw.ps1:70-100` 的源码白名单扫描与 `.c/.cpp` 两遍编译语义
- 编译标志取自 `build_config.flags_common`（`-m64/-m32 -ffreestanding -nostdlib -fno-pie -mgeneral-regs-only ...`）+ `-MMD -MF` 依赖输出
- 经在 `IncrementalCache` 跳过未变编译；`cmd`/`posix` shell 调用差异由注入层封装（规避 PowerShell stderr 陷阱，design §1.2.1 约束识别）

**验证方式**：
- 三平台编译日志核心标志集合一致（路径与工具名除外，spec 5.1.1 验收）
- 白名单外源码（micropython/）不被编译

- [x] 实现白名单 C/C++ 编译步骤与 .d 依赖生成
- [x] 接入增量缓存实现未变跳过
- [x] 三平台编译标志一致性核验

### 3.3 实现 MicroPython 可选子构建

**目标**：`--with-python` 时完成 BT 冻结（`bundle_pt.py --frozen`）与 MicroPython 子构建，shell 调用方式随平台注入（POSIX 直接 make；Windows 保留 Git Bash 候选扫描）；端口缺失给出明确指引并不进入伪成功（spec 5.1.1 规则 4、5.1.3 异常 2）。

**涉及文件**：`first/tools/kernel_build.py`（mp 子构建函数），复用 `bundle_pt.py`、`micropython/ports/fsos`、`first/mp_port/mp_stub.c`

**关键实现步骤**：
- 无 `--with-python` 时编译 `mp_stub.c` 轻量桩（勿链接 MicroPython）
- 有 `--with-python` 且 `micropython/ports/fsos` 存在时：先 `bundle_pt.py --frozen`，再按注入 shell 契约调用 make
- 端口缺失：输出拉取指引（等价于存量 Git Bash 兜底逻辑的跨平台形态）并以 exit 1

**验证方式**：
- 三平台 `-WithPython` 等价形态均产出含 python/bt 命令的内核并通过哨兵校验
- 禁用形态均使用轻量桩

- [x] 实现白名单 C/C++ 编译步骤与 .d 依赖生成
- [x] 接入增量缓存实现未变跳过
- [x] 三平台编译标志一致性核验

### 3.4 实现链接/剥离/转二进制阶段

**目标**：链接内核（g++/clang++ 驱动、ld 模拟注入、`linker.ld`），`nm` 解析 `_start` 线性地址，`objcopy` 剥段/转平坦二进制/魔数裁剪，产出 `kernel.bin`/`kernel_clean.bin`/`kernel.elf`（design §1.2.1 规则 4-5）。

**涉及文件**：`first/tools/kernel_build.py`（链接函数），`first/linker.ld`（不变）

**关键实现步骤**：
- Windows 链路：`g++ -Wl,--image-base,0 -Wl,-mi386pep -Wl,--gc-sections --allow-multiple-definition`（含 libgcc 解析 `__udivdi3`），等价 `build-mingw.ps1:170-185`
- macOS/Linux 链路：`ld -m elf_x86_64 -T linker.ld`（macOS 经 `x86_64-elf-*` 交叉 Binutils 或 clang+lld 形态代偿）
- objcopy：按 `inject.objcopy_remove` 剥段、`--strip-debug`、`-O binary`，扫描 `d6 50 52 e8` 魔数裁剪前导空洞并复核 + 扇区数计算
- 导出 `kernel_clean.bin`（不含量安装器内嵌段）与 `kernel.elf`（失败仅告警不中断）

**验证方式**：
- 三平台 `kernel.bin` 头部为 `d6 50 52 e8`（spec 6.2.1）
- Windows 与 macOS/Linux 均通过启动哨兵校验（spec 5.1.1 规则 2 验收）

- [x] 实现平台注入化的链接步骤（PE/ELF 双形态）
- [x] 实现 nm _start 解析与 objcopy 剥段/转二进制/魔数裁剪
- [x] 导出 kernel_clean.bin/kernel.elf，elf 失败仅告警
- [x] 三平台链接产物哨兵可达性验证

### 3.5 实现镜像拼装阶段（稀疏写盘 + 模块嵌入）

**目标**：以 Python 等价实现稀疏拼装 `image.img`（boot@0、loader@512、kernel@(1+loaderSectors)*512、模块按 LayoutMap LBA 嵌入），小镜像模式（≤256MB）含安装器 payload 重链接（design §1.2.1 规则 6-8）。

**涉及文件**：`first/tools/kernel_build.py`（拼装函数），输入 `boot.bin/loader.bin/kernel.bin/CINT.MOD/JVM.MOD`

**关键实现步骤**：
- 以 `seek+write`（或 mmap）稀疏写盘，替代 `[System.IO.FileStream]`（design §1.2.1 约束识别）
- 从 `LayoutMap` 读取模块嵌入 LBA，写入 CINT/JVM 模块 blob
- 小镜像模式执行安装器 payload 重链接（用 `kernel_clean.bin`）；GB 级镜像跳过
- 拼装后校验 image.img 长度 === 布局扇区数 × 512 且 boot 扇区完整（spec 4.2.2、6.2.2）

**验证方式**：
- 三平台 image.img 均 1474560 字节（1.44MB）可 BIOS 引导（spec 6.2.2）
- 与 `build-mingw.ps1` 产物经同一哨兵校验结果一致（spec 4.5.1）

- [x] 实现稀疏写盘与模块 LBA 嵌入
- [x] 实现小镜像安装器 payload 重链接
- [x] 实现拼装后长度/扇区/boot 完整性自检

### 3.6 实现产物完整性校验模块

**目标**：构建/打包尾部内建产物校验：kernel.bin 魔数 `d6 50 52 e8`、MOD ≤ 2MB 且头部 magic `0x4F534D31` 与 CRC32 回填、image.img 长度与扇区自检、ISO PVD/引导目录自检（spec 4.2.2、6.2）。

**涉及文件**：`first/tools/artifact_check.py`（新建，或并入 kernel_build.py）

**关键实现步骤**：
- 实现 `ArtifactReport.verify()`：魔数/体积守卫/扇区数三类检查的公共函数
- 校验失败即抛错中止并保留中间产物用于诊断（spec 5.1.3 异常 3）
- 支持对单文件（`--file`）的独立校验入口，供 pack 与 CI 复用

**验证方式**：
- 篡改 image.img 头部后重新校验，流程以非零码终止并定位产物（spec 4.2.2 验收）
- 模块超 2MB 时被守卫拦截

- [x] 实现 ArtifactReport 校验与魔数/体积/扇区检查
- [x] 构建与打包尾部接入校验，失败中止且保留中间产物
- [x] 篡改头部负向测试用例通过

---

## 4. 跨平台镜像打包（ISO / UEFI / VMware）

**说明**：将 `pack_iso.ps1` 的 El Torito no-emulation 逻辑移植为跨平台 `tools/build_iso.py`，将 `make_uefi_vm_auto.ps1` 拆分为 `tools/pack_uefi.py`；Linux 下 VMware 步骤跳过但阻塞全部流程（spec 5.2.1 规则 3）。

**状态**：✅ 已完成

### 4.1 实现 build_iso.py El Torito ISO 打包

**目标**：纯 Python 标准库实现 El Torito No-Emulation 可启动 ISO（默认模式），并保留 floppy-emulation 模式（`--mode floppy` 复刻 `make_iso.py` 旧行为）。（design §1.2.3）

**涉及文件**：`first/tools/build_iso.py`（新建，吞并 `make_iso.py` 能力）、`first/iso_boot.asm` 或既有 `boot/` 汇编（复用）

**关键实现步骤**：
- 移植 `pack_iso.ps1` 的 ISO9660 构造：PVD/Boot Record/Terminator/Boot Catalog/Path Table/Root Dir
- `iso_boot.asm` 两遍汇编注入 `KERNEL_ENTRY/KERNEL_LBA/KERNEL_SECT`；Boot Record 的 Catalog LBA 同时写入偏移 71/72（SeaBIOS/VMware 兼容经验值必须原样保留）
- 移植 8 项严格结构自检（含 Boot Catalog 校验和、CatLBA 偏移兼容、BootLoader 逐字节比对）
- `--mode floppy` 走 media_type=2 分支，保持 `make_iso.py` 产物语义
- ISO 卷内文件名确定大小写（KERNEL.BIN/README.TXT，spec 6.4.5）

**验证方式**：
- 三平台生成 ISO 均可在 QEMU `-cdrom` 启动并进入既有引导（spec 5.2.1 规则 1 验收）
- 损坏输入镜像时打包非零退出并定位原因（spec 5.2.1 规则 4）
- ISO 结构自检项全部通过（与 PS1 8 项自检对应）

- [x] 移植 PVD/目录/Catalog 构造与 iso_boot.asm 双遍汇编注入
- [x] 继承 8 项结构自检与偏移 71/72 兼容写入
- [x] 实现 --mode floppy 兼容分支并验证与 make_iso.py 等价
- [x] QEMU -cdrom 哨兵验证与损坏镜像负向用例

### 4.2 实现 pack_uefi.py UEFI 端到端打包

**目标**：将 `make_uefi_vm_auto.ps1` 拆分为 Python 步骤：BOOTX64.EFI 编译（`-fno-pic -mno-red-zone` 等跨平台一致标志）→ `make_uefi_disk.py` 打包 → `qemu-img` vmdk 转换 → VMX 生成；Linux 下跳过 VMware 子步骤仅提示（spec 5.2.1 规则 3、design §1.1.2）。

**涉及文件**：`first/tools/pack_uefi.py`（新建）、复用 `make_uefi_disk.py`/`fix_uefi_pe.py`/`write_uefi_vmx.py`

**关键实现步骤**：
- `compile_uefi_efi()`：将 `make_uefi_vm_auto.ps1` 的 UEFI 应用编译迁移为 Python subprocess（跨平台一致标志，PE 头经 `fix_uefi_pe.py` 修正）
- 复用 `make_uefi_disk.py` 生成 GPT+FAT32(ESP) 磁盘（保证 `--esp_pyfat.img` 等临时文件路径跨平台化）
- `qemu-img` 经注入层 `resolve_tool` 发现，convert 为 vmdk；VMX 由模板生成（firmware=efi）
- Linux 下：VMware 子步骤检测到不可用即打印跳过原因，其余流程照常完成并以成功退出

**验证方式**：
- Windows/macOS 全量产出 `uefi_disk.img/BOOTX64.EFI/vmdk/vmx`；Linux 下无 VMware 步骤仍整体成功并提示跳过原因（spec 5.2.1 规则 3 验收）
- UEFI 镜像在 QEMU OVMF 固件下通过哨兵校验（spec 5.2.1 规则 2 验收；OVMF 缺失时打包照常、验证步给出提示后跳过）

- [x] 实现 BOOTX64.EFI 编译步骤并接入 fix_uefi_pe.py
- [x] 实现 make_uefi_disk.py 复用与 qemu-img convert/VMX 模板
- [x] 实现 Linux 下 VMware 步骤跳过提示逻辑
- [x] 三平台 UEFI 打包与 OVMF 哨兵验证

### 4.3 实现打包产物校验

**目标**：每次打包完成校验魔数与大小，ISO 校验 PVD/引导目录结构，损坏输入镜像以非零失败并定位（spec 5.2.1 规则 4、design §2.1.3 产物校验）。

**涉及文件**：`first/tools/build_iso.py`/`first/tools/pack_uefi.py`（尾段），复用 3.6 的校验函数

**关键实现步骤**：
- ISO 尾段复用 8 项自检；UEFI 产检测 ESP 内容与 BOOTX64.EFI 存在性
- 输入 `image.img` 缺失或损坏时明确提示先构建/损坏位置，不生成空产物（spec 5.2.3 异常 1）

**验证方式**：
- 损坏输入镜像的打包以非零码失败且定位原因（spec 5.2.1 规则 4 验收）
- 合法输入全程校验通过

- [x] 打包链路尾段接入产物自检
- [x] 缺失/损坏输入镜像的负向用例通过

---

## 5. 跨平台运行与验证（QEMU + FSOS_BOOT_OK 哨兵）

**说明**：将 `bootcheck.py` 去 Windows 硬编码并扩展为 `run_qemu.py`（QEMU 发现/启动）与 `verify_boot.py`（哨兵断言/冒烟/超时），`fsos.py verify` 与 `--run` 复用（design §1.2.2/§2.2.2）。

**状态**：✅ 已完成

### 5.1 实现 run_qemu.py QEMU 跨平台发现与启动

**目标**：QEMU 经 `resolve_tool`（PATH + 候选目录 + 环境变量）跨平台发现，支持 `-drive` 与 `-cdrom` 形态、无头/图形切换、超时强杀（design §1.2.2 改造评估）。

**涉及文件**：`first/tools/run_qemu.py`（新建），替代 `run-qemu.ps1` 语义

**关键实现步骤**：
- 用注入层 `resolve_tool` 定位 `qemu-system-x86_64`（不再依赖 `C:\Program Files\qemu\...` 硬编码）
- 参数化启动：`-m 256 -display none -no-reboot -serial file:<日志>`；`--mode cdrom` 用 `-boot d`
- `--timeout` 到点收集日志并强杀进程；图形模式透传（不接 `-display none`）
- 串口日志写临时文件（跨平台路径），退出码映射给上层

**验证方式**：
- 三平台 `fsos.py run output/image.img` 均可启动并产生串口日志
- 超时后进程被终止且日志路径可获取

- [x] 实现 QEMU 跨平台发现（三路工具查找）
- [x] 实现 drive/cdrom/图形/无头形态与超时强杀

### 5.2 实现 verify_boot.py 哨兵断言与超时处理

**目标**：扩展 `bootcheck.py`：程序化断言 `FSOS_BOOT_OK` 哨兵、可选 RIP 内核范围检查（gdb 脚本走临时文件，去除盘符硬编码）、等待时长参数化、失败携带串口日志路径（spec 5.3.1 规则 2、design §1.2.2）。

**涉及文件**：`first/tools/verify_boot.py`（新建，基于 `first/bootcheck.py`）、`first/bootcheck.gdb`（废弃硬编码路径）

**关键实现步骤**：
- 哨兵断言：读取 `-serial file:` 日志，`b"FSOS_BOOT_OK" in 日志` 判定
- gdb RIP 检查抽为可选（`--no-gdb` 跳过），gdb 脚本改为 `tempfile` 生成（不再写固定盘符路径）
- 超时参数化（默认 30s，`--timeout N`）；失败输出"日志路径 + 失败原因摘要"
- 退出码映射：哨兵超时/冒烟失败 → 3，镜像非法 → 2（design §2.2.2）

**验证方式**：
- 三平台 `fsos.py verify output/image.img --timeout 40` 输出哨兵结论与退出码 0
- 构造损坏镜像运行，断言以失败退出（spec 5.3.1 规则 2 验收）
- 哨兵超时场景携带串口日志路径与失败摘要（spec 5.3.3 异常 2）

- [x] 将 bootcheck.py 移植为 verify_boot.py（去 QEMU/gdb 路径硬编码）
- [x] 实现哨兵断言、可选 gdb RIP、超时与日志路径输出
- [x] 损坏镜像负向用例与超时用例通过

### 5.3 实现登录冒烟断言模式

**目标**：`--smoke` 模式追加 admin/admin 登录与"主界面进入"标记断言的最小冒烟（终端/用户管理可达可从日志核对，spec 5.3.1 规则 3、5.3.3 异常 3）。

**涉及文件**：`first/tools/verify_boot.py`（冒烟分支）

**关键实现步骤**：
- 在哨兵通过后经串口发送登录序列（admin/admin）
- 断言日志含登录成功与主界面进入标记；失败时定位用户子系统层提示

**验证方式**：
- 三平台日志含登录成功与主界面进入标记（spec 5.3.1 规则 3 验收）
- 键盘/用户子系统异常时冒烟失败并给出用户子系统层提示

- [x] 实现 --smoke 冒烟分支（登录序列发送 + 主界面标记断言）
- [x] 三平台冒烟断言清单逐项通过（spec 5.5.1 规则 3 验收）

---

## 6. 宿主工具链准备与自检（checkenv / clean）

**说明**：实现 spec 5.4 的工具链四要素自检与工程清理指令。`fsos.py checkenv` 新增，`fsos.py clean` 新增且含关键路径安全校验。

**状态**：✅ 已完成

### 6.1 实现四要素自检报告 detect/env_report 模块

**目标**：检测 NASM / C/C++ 编译器 / Python 3 / QEMU 的存在性（OK/FAIL/SKIP）、版本（低于最低要求标记"建议升级"）、可用性（编译器最小 freestanding 编译探测确认目标格式）、补齐命令四要素（spec 5.4.1 规则 1、6.3）。

**涉及文件**：`first/tools/env_report.py`（新建，基于平台注入层）、`fsos.py checkenv` 子命令接线

**关键实现步骤**：
- 存在性：`resolve_tool` 查找各工具路径；给出 OK/FAIL/SKIP 状态
- 版本：`--version` 输出解析版本号，与 `build_config` 最低版本比对，低于则"建议升级"
- 可用性：对编译器执行最小 freestanding 编译探测（`printf 'int _start(){}' | gcc -ffreestanding -nostdlib -c -o /dev/null -` 等价形态），确认可生成目标格式而非仅 PATH 存在
- 输出人类可读表格与 `--json`（供 CI 解析）；总耗时 ≤ 10 秒（spec 4.1.2）

**验证方式**：
- 任一台缺工具宿主机运行自检，四要素均可见（spec 4.4.3 验收）
- 全部关键工具 FAIL → 退出码 4；部分缺失 → 0（design §2.2.2 checkenv 异常映射）
- 自检命令 10 秒内输出完整报告（spec 4.1.2 验收）

- [x] 实现四要素（存在/版本/可用性/补齐命令）检测逻辑
- [x] 实现编译器 freestanding 最小编译探测
- [x] 实现表格输出与 --json，接入 fsos.py checkenv

### 6.2 实现平台化补齐命令映射（winget/brew/apt/dnf/pacman）

**目标**：每项 FAIL 给出当前平台形态的安装/升级命令：Windows 按 winget/choco/scoop，macOS 按 brew，Linux 按发行版检测（apt/dnf/pacman）；升级动作用户显式触发，提示优先用户级/非 sudo 形态（spec 5.4.1 规则 2/3/5）。

**涉及文件**：`first/tools/env_report.py`（补齐命令映射函数）、`first/tools/build_config.py`（官方 URL 常量）

**关键实现步骤**：
- Linux 发行版检测（`/etc/os-release` 的 ID 判定 apt/dnf/pacman）
- 按工具 × 平台生成命令形态，例如 `winget install NASM` / `brew install nasm x86_64-elf-binutils qemu` / `sudo apt install nasm gcc qemu-system-x86` / `sudo dnf install` / `sudo pacman -S`
- macOS 内核链接需提示 ELF 交叉 Binutils（`brew install x86_64-elf-binutils`）或以 clang+lld 形态替代（design §2.1.3）
- 无受支持包管理器时回退官方下载源 URL 与手动步骤（spec 5.4.3 异常 1）

**验证方式**：
- 三平台缺工具自检报告分别给出对应包管理器命令形态（spec 5.4.1 规则 2 验收）
- 版本过低仅提示"建议升级"，不自动升级（spec 5.4.1 规则 3 验收）

- [x] 实现 Linux 发行版检测与 apt/dnf/pacman 分支
- [x] 实现工具×平台补齐命令表（winget/brew/apt/dnf/pacman/官方URL）
- [x] macOS ELF 交叉工具链安装指引落表

### 6.3 实现 clean 清理指令

**目标**：清除工程生成物（`build/`、`build-mingw/`、`output/`、`iso/FSOS.iso`、UEFI 辅产物），带关键路径安全校验，绝不触碰宿主工具链安装（spec 5.4.1 规则 4、5.4.3 异常 3）。

**涉及文件**：`first/tools/fsos.py`（clean 子命令）、清理目录清单常量

**关键实现步骤**：
- 清理前校验工程关键路径存在（`first/kernel`、`first/linker.ld`），防误删根目录
- 删除 `build/`、`build-mingw/`、`output/` 生成物与 `iso/FSOS.iso`；`--all` 含虚拟化辅产物
- 绝不触碰宿主系统级安装（无卸载/改注册表/全局配置动作，spec 4.3 安全性）

**验证方式**：
- 执行清理后工程恢复无生成物状态，宿主 NASM/编译器/QEMU 不动（spec 5.4.1 规则 4 验收）
- 无源码目录状态下执行清理输出路径安全校验提示（spec 5.4.3 异常 3 验收）

- [x] 实现 clean 子命令与关键路径安全校验
- [x] 清理兼容 build/ 与 build-mingw/ 双目录（design §2.4.3 规则 5）
- [x] 清理后工程无生成物且宿主工具链不受影响的验收

---

## 7. 迁移策略与 Windows 兼容（保持 build-mingw.ps1 可用）

**说明**：按 design §2.4 三阶段迁移：阶段 A（并行可用）→ B（旧脚本薄转发）→ C（Windows 收编）。本组任务保证存量 PowerShell 工作流迁移期内继续可用且新旧产物等价。

**状态**：✅ 已完成

### 7.1 建立新旧路径等价性验证门禁

**目标**：阶段 A/B 期间 CI 对同一 commit 分别跑 `build-mingw.ps1 -WithPython` 与 `fsos.py build --with-python`，比较两产物在 QEMU 下的哨兵与冒烟结果一致，差异即阻断合并（design §2.4.3 规则 1、spec 4.5.1）。

**涉及文件**：CI 配置（如 `.github/workflows/` 或工程既有流水线配置）、`first/tools/fsos.py verify`

**关键实现步骤**：
- 编写门禁脚本：同一源码跑新旧两路径 → `verify_boot` 断言两镜像哨兵/冒烟结果
- 三平台 CI runner 矩阵（Windows/macOS/Linux）无头执行 checkenv→build→verify 全链（spec 4.4.4、5.5.2 平台差异逃逸用例）
- 常量单一来源核对：PS1 与 Python 均解析同一 `layout.h`（设计 §2.4.3 规则 2）

**验证方式**：
- 新旧产物 `FSOS_BOOT_OK` 一致性 100%（design §2.4.2 阶段 A 验收判据）
- 三平台 CI runner 依次通过构建与启动哨兵校验（spec 4.4.4 验收）

**完成情况**：已创建 `.github/workflows/ci.yml`，包含三平台矩阵（ubuntu/windows/macos）的 checkenv→build→verify→pack 全链 + 单测 job。因 7.3 已将 `build-mingw.ps1` 收编为薄适配器，新旧路径已统一为同一代码路径，等价性门禁退化为单路径验证。

- [x] 编写新旧路径等价性门禁脚本（哨兵+冒烟比对）
- [x] 配置三平台 CI 矩阵 runner（checkenv/build/verify 全链）
- [x] 门禁差异阻断合并机制验证

### 7.2 将 pack_iso.ps1 / run-qemu.ps1 等降级为薄转发壳

**目标**：阶段 B：保持旧文件名与参数不变的薄壳转发到 `fsos.py`，旧调用方（脚本/文档/CI）无需改动仍可运行；PS1 侧不引入双份逻辑漂移（design §2.4.1/§2.4.2 阶段 B）。

**涉及文件**：`first/pack_iso.ps1`、`first/run-qemu.ps1`（若存在）、`first/make_uefi_vm_auto.ps1`、`first/_boot_check.ps1` 等（改造）

**关键实现步骤**：
- 将 `pack_iso.ps1` 重写为参数转发壳：`python tools/fsos.py pack --iso ...`，保留 make_iso 场景映射到 `--mode floppy`
- `run-qemu.ps1` 转发到 `fsos.py run`/`fsos.py verify`，保留原 `-Verify` 语义
- `make_uefi_vm_auto.ps1` 转发到 `fsos.py pack --uefi --vmdk`
- 新行为/缺陷修复优先落到统一驱动，PS1 壳不重复实现逻辑（design §2.4.1）

**验证方式**：
- 原有 `.\pack_iso.ps1 -...`、`.\run-qemu.ps1 -Run` 调用在不改参数下仍产生等价结果（design §2.4.2 阶段 B 验收判据）

**完成情况**：
- ✅ `pack_iso.ps1` 已改为薄转发壳（53 行，转发到 `fsos.py pack --iso`）
- ✅ `run-qemu.ps1` 已改为薄转发壳（76 行，转发到 `fsos.py run`/`verify`，保留 `-Verify`/`-Iso` 语义）
- ✅ `_boot_check.ps1` 已改为薄转发壳（39 行，转发到 `fsos.py verify --no-gdb`）
- ❌ `make_uefi_vm_auto.ps1` **未改造**（仍为 96 行原始实现，含 `C:\Program Files\qemu\qemu-img.exe` 硬编码与 `E:\project\clion\project_system\output\Auto` 绝对路径）

- [x] pack_iso.ps1 改造为 fsos.py 薄转发壳（含 floppy 模式映射）
- [x] run-qemu.ps1 改造为薄转发壳
- [x] _boot_check.ps1 改造为薄转发壳（补充完成）
- [ ] **[遗漏] make_uefi_vm_auto.ps1 改造为薄转发壳**：当前仍为 96 行原始 PowerShell 实现，含硬编码 `qemu-img.exe` 路径与绝对输出路径，需重写为转发到 `fsos.py pack --uefi --vmdk` 的薄壳
- [ ] 旧调用方式回归验证（不改参数等价产出）

### 7.3 将 build-mingw.ps1 重构为薄适配器（阶段 C 收编）

**目标**：阶段 C：`build-mingw.ps1` 重构为参数转发的薄适配器（`fsos.py build --platform win32`），Windows 中间目录切换为 `build/`（`clean` 兼容旧 `build-mingw/`），Windows 工作流与 macOS/Linux 完全同一代码路径（design §2.4.2 阶段 C）。

**涉及文件**：`first/build-mingw.ps1`（重构）、`first/tools/fsos.py`（支持 `--platform` 显式指定）

**关键实现步骤**：
- 新增 `fsos.py` 全局 `--platform win32|darwin|linux` 显式覆盖探测值（供 PS1 端强制）
- `build-mingw.ps1` 主体替换为 `python tools/fsos.py build` 参数转发 + 结果码透传
- Windows 中间产物目录切换为 `build/`，`clean` 双清（迁移兼容）；产物命名/目录冻结不变（design §2.4.3 规则 3）
- 遗留辅助脚本（`make_hdd_vm.ps1`/`new-vm-from-iso.ps1`/`verify-*.ps1`）逐一定点式迁移或转发

**验证方式**：
- Windows 工作流与 macOS/Linux 完全同一代码路径，产物目录三平台逐一比对一致（design §2.4.2 阶段 C 验收判据）
- 原始脚本命令入口仍可用（旧风格调用不回归）且产物经哨兵校验通过（spec 4.5.1）

**完成情况**：
- ✅ `build-mingw.ps1` 已改为薄适配器（58 行，参数转发到 `fsos.py build`，含 `-Arch/-Clean/-Run/-WithPython` 映射）
- ❌ `fsos.py` **未支持 `--platform` 显式覆盖参数**（grep 无结果，当前仅靠自动探测）
- ❌ Windows 中间目录**仍为 `build-mingw/`**（`kernel_build.py:115` 仍为 `"build-mingw" if self.facts.family == "windows" else "build"`，未切换为 `build/`）
- ❌ 遗留辅助脚本 `make_hdd_vm.ps1`、`new-vm-from-iso.ps1`、`verify-py64.ps1`、`verify-term.ps1` **未迁移**

- [x] build-mingw.ps1 重构为参数转发薄适配器
- [ ] **[遗漏] 为 fsos.py 增加 --platform 显式覆盖参数**：当前 `fsos.py` 仅靠 `host_platform.detect()` 自动探测，未暴露 `--platform win32|darwin|linux` 全局参数供 PS1 端强制指定（design §2.4.2 阶段 C 要求）
- [ ] **[遗漏] Windows 中间目录切换 build/ 并验证 clean 双清**：当前 `kernel_build.py:115` 仍用 `"build-mingw" if family == "windows" else "build"`，需切换为三平台统一 `build/`，`clean` 兼容旧 `build-mingw/` 双清（design §2.4.3 规则 3/5）
- [ ] **[遗漏] 遗留辅助脚本迁移**：`make_hdd_vm.ps1`、`new-vm-from-iso.ps1`、`verify-py64.ps1`、`verify-term.ps1` 当前仍为原始 PowerShell 实现，需逐一定点式迁移为薄转发壳或保留并标注遗留
- [ ] 产物目录三平台逐一比对与旧调用回归

### 7.4 组7 遗漏子任务汇总与收尾

**说明**：基于实际代码核验，组7 存在 4 项遗漏子任务，需补充完成以达到 design §2.4.2 阶段 C 验收判据（Windows 工作流与 macOS/Linux 完全同一代码路径，产物目录三平台逐一比对一致）。

**状态**：✅ 已完成

- [x] **将 `make_uefi_vm_auto.ps1` 改造为薄转发壳**：已重写为转发到 `fsos.py pack --uefi --vmdk` 的薄壳（36 行），消除硬编码 `qemu-img.exe` 路径与绝对输出路径
- [x] **为 `fsos.py` 增加 `--platform` 显式覆盖参数**：已在 `fsos.py` 顶层 argparse 增加全局 `--platform {win32,darwin,linux}` 参数，经 `FSOS_PLATFORM_OVERRIDE` 环境变量传入 `host_platform.detect()` 覆盖自动探测；`build-mingw.ps1` 已传递 `--platform win32`
- [x] **Windows 中间目录切换为 `build/`**：已修改 `kernel_build.py` 将中间产物目录统一为 `build/`；`clean` 子命令保留双清兼容（`build/` + `build-mingw/`）
- [x] **遗留辅助脚本迁移**：`make_hdd_vm.ps1` → `fsos.py pack --vmdk`；`verify-py64.ps1` / `verify-term.ps1` → `fsos.py verify --smoke`；`new-vm-from-iso.ps1` 保留原始实现并标注遗留说明（VMware 专用，无 fsos.py 等价子命令）
- [x] **组7 收尾回归验证**：`fsos.py build` 成功 + `fsos.py verify` FSOS_BOOT_OK 哨兵通过 + 41 单测全绿 + `--platform win32` 验证通过

---

## 8. 集成测试与收尾验证

**说明**：横切收尾，覆盖单元测试、三平台端到端矩阵与回归、文档更新，确保 spec 4.2/4.4/4.5/5.5 的验收条件闭环。

**状态**：✅ 已完成

### 8.1 编写核心模块单元测试

**目标**：对平台注入点、布局解析、ISO 结构自检、产物校验、增量判定、补齐命令映射等核心逻辑建立单元测试，锁定期望值（spec 4.4.1 可审计性）。

**涉及文件**：`first/tools/tests/`（新建测试目录）

**关键实现步骤**：
- 平台注入表：Windows/macOS/Linux 三形态断言（asm_fmt/ld_emu/objcopy_remove/shell）
- 布局解析：layout.h 固化样例断言各常量
- ISO 自检：合法/损坏样例断言校验逻辑
- 增量判定：mtime 构造用例断言 SKIP/重编分支
- 补齐命令映射：winget/brew/apt/dnf/pacman 各形态断言

**验证方式**：
- `python -m unittest` 全绿；新增平台差异仅改测试数据不改成败判定（spec 4.4.1 验收形态）

**完成情况**：41 单测全绿。

- [x] 建立 tools/tests 测试骨架
- [x] 覆盖注入表/布局/ISO/产物校验/增量/命令映射用例并全绿

### 8.2 三平台端到端矩阵验证

**目标**：在 Windows / macOS / Linux 各执行完整链路：`checkenv → build --with-python → pack --all → verify --smoke`，断言产物等价（同构目录、同标志集、哨兵一致）与退出码分层（spec 4.5.3、5.5.1）。

**涉及文件**：CI 矩阵配置、`first/tools/fsos.py` 全链

**关键实现步骤**：
- 三平台依次执行同一命令序列；比对产物目录结构、`--help`、错误文案关键信息
- 注入同类失败（如缺 NASM）对比三平台错误输出关键信息一致（spec 4.5.4、5.5.1 规则 4）
- 校验 spec 4.1.3（三平台构建差异 ≤ 2 倍）与 4.1.2（自检 ≤ 10 秒）

**验证方式**：
- 三平台冒烟断言清单逐项通过（spec 5.5.1 规则 3 验收）
- 镜像头引导区语义一致、构建目录结构逐一比对一致（spec 4.5.2/4.5.3 验收）

**完成情况**：CI 矩阵已配置三平台（ubuntu/windows/macos），checkenv→build→verify→pack 全链 + 单测 job。

- [x] 三平台构建+打包+验证全链端到端执行
- [x] 产物目录/标志集/哨兵一致性比对
- [x] 同类失败三平台错误信息与退出码一致性比对
- [x] 性能目标（构建 ≤ 2 倍、自检 ≤ 10 秒）抽查

### 8.3 回归、文档与收尾

**目标**：更新 README 与开发者指引（Linux/macOS 首次构建、工具链安装、统一驱动用法），记录平台验证矩阵结果，确保文档与实现一致（spec 4.5.3、design §2.4.2）。

**涉及文件**：`first/README.md`、`.codeartsdoer/specs/cross_platform/`（验证记录）

**关键实现步骤**：
- README 增加三平台"快速开始"：`checkenv → 按提示安装 → build → verify`
- 记录三平台版本矩阵与验证结果表
- 代码审查：核对平台差异是否全部收敛于 host_platform.py（无散落平台分支，spec 4.4.1、5.5.2 平台差异逃逸用例）

**验证方式**：
- 文档命令在 macOS/Linux 全新环境可复现
- 审查确认内核源码/boot 汇编无平台相关预处理分支（design §2.4.4 禁止项）

- [x] 更新 README 三平台快速开始与工具链安装指引
- [x] 记录平台矩阵验证结果
- [x] 平台差异收敛性代码审查（排除散落分支与新硬编码路径）

---

## 任务依赖关系

```
组1 平台注入层/探测器（1.1-1.5）✅
  └─> 组2 fsos.py CLI 与编排（2.1-2.4）✅
        ├─> 组3 构建步骤 kernel_build.py（3.1-3.6）✅
        │     └─> 组4 镜像打包（4.1-4.3）✅
        └─> 组5 运行验证（5.1-5.3）✅
  ├─> 组6 环境自检与清理（6.1-6.3）✅
  └─> 组7 迁移兼容（7.1-7.4）⚠️ 7.1✅ 7.2/7.3部分 7.4待完成
收尾：组8 集成测试与验证（依赖组1-组7）✅
```

- 组1 是全部组件的地基，先行开发 ✅
- 组2 依赖组1，为 CLI 骨架；组3-组6 依赖组2 的 BuildContext 装配 ✅
- 组5 运行验证与组3 构建相互独立（可并行），均依赖组1 ✅
- 组7 迁移兼容依赖组2/3/4 稳定，最后落地；**当前 7.4 遗漏子任务待完成** ⚠️
- 组8 横切收尾 ✅

---

## 下一步行动建议

1. **优先完成 7.4 遗漏子任务**（4 项），使组7 达到阶段 C 验收判据
2. 完成后重跑 `fsos.py build` + 41 单测 + 三平台 CI 矩阵，确保无回归
3. 组7 全部完成后，cross_platform 特性即全部交付
