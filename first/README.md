# FSOS 使用与开发说明

一个从零编写的 **64 位 x86-64 长模式裸机操作系统**：自研引导链、抢占式调度器、
ring3 用户态与 `syscall/sysret`、VFS 与磁盘文件系统、UEFI GOP / VBE 图形栈、
窗口管理器与桌面应用族，以及 Linux ELF 兼容层（BusyBox 命令子集）。

> **语言运行时现状**：**当前交付构建不包含任何内嵌语言运行时**。MicroPython 1.22 源树、
> 自制 C / JVM 子集解释器仅作为遗留源码保留，不参与编译、不进入镜像；`mp_port/` 只保留
> "不可用"桩（`mp_available()` 恒返回 0）。历史上"默认内嵌"的说法已失效，不要再据此推断功能。
> 事实以 [`../README.md`](../README.md) 与构建脚本为准。
>
> **版本标识**：本文件过去自称 "FSOS v0.2"，该标签已过期退役；当前状态以
> 根目录 [`../README.md`](../README.md) 的验证状态为准。
>
> 构建/验证的**唯一入口是 `tools/fsos.py`**（见下文「二、构建」）。仓库总览见
> 根目录 [`../README.md`](../README.md)。[`../PROJECT_ANALYSIS.md`](../PROJECT_ANALYSIS.md) 是
> **修复前的历史基线快照**（不是当前缺陷清单），当前修复记录见 [`../FIXES.md`](../FIXES.md)；
> 引用时请明确区分。

---

## 一、验证状态（先读这一节）

**权威来源**：根目录 [`README.md` 第五节](../README.md#五验证状态诚实声明)。
`REPAIR_NOTES.md`（2026-10-01）是当时的记录，只覆盖 Windows/MinGW + QEMU BIOS，
其"未验证/已验证"清单已被后续工作部分更新，**不要把它当成当前唯一权威**。

- **已验证**（2026-11-27 本机实测）：构建通过，内核 2,053,856 字节；QEMU BIOS 与 UEFI
  启动、初始化及全部 7 项自检通过，UEFI GOP 为 1920×1080；另已验证关闭 HPET 后的 PIT 回退。
  BIOS / UEFI 的真实 BusyBox 基础命令、SSH 未安装提示与关闭窗口验收通过。
- **测试**：开发前全量 1278 项 unittest 通过（1 项跳过）；上一轮相关 109 项通过，
  本轮 timer / ISO 数据盘等相关 103 项全部通过，未再次运行全量。
  当前日志在 `../build/development-20261127-iso-data/`，原镜像备份在 `../build/development-20261127-203644/`。
- **ISO**：配套数据盘的全部 7 项自检、BusyBox 基础命令及嵌套目录操作通过；仅挂光盘时无 ATA 数据盘，
  `fsmount fail/notready`，不能通过包含文件系统在内的完整自检。
- **已验证**（2026-10-01 历史记录）：Windows/MinGW 宿主构建；QEMU BIOS 引导（256MB/1024MB）；
  原生 ELF / Linux ELF / 子进程等待演示。
- **未验证**：VMware 运行（vmdk/VMX 已生成）、实体硬件、Linux/macOS 宿主构建、
  图形安装器写盘流程。
- 上表标注日期与来源；引用任何"已验证"结论前先核对日期，过期结论不得当作当前事实。

---

## 二、构建

需要：**MinGW-w64 gcc/g++**（Linux 用 gcc/g++，macOS 用 x86_64-elf-gcc）、**NASM ≥ 2.14**、
GNU `nm` / `objcopy` / `objdump`、**python 3.12+**，
以及 Python 包 `pyfatfs` + `fs`（UEFI/vmdk 打包必需）、`Pillow`（截图/字体/壁纸工具）。
完整清单与安装提示见根目录 [`../requirements.txt`](../requirements.txt)。
`ar`、`make` 仅供遗留运行时的独立构建，当前交付构建不需要。

在**仓库根目录**执行：

```bash
python first/tools/fsos.py checkenv    # 工具链 + Python 包自检（缺项给出安装命令）
python first/tools/fsos.py build       # → first/output/image.img（4GB 稀疏镜像）
python first/tools/fsos.py verify      # QEMU 启动 + FSOS_BOOT_OK 哨兵断言
python first/tools/fsos.py pack --iso  # → first/iso/FSOS.iso（El Torito）
python first/tools/fsos.py run         # 无头启动验证（最长等待 120 秒）
python first/tools/fsos.py clean       # 清理构建中间/产物目录
```

- `first/*.ps1`（`build-mingw.ps1`、`pack_iso.ps1`、`run-qemu.ps1` …）都是转发到
  `fsos.py` 的**薄壳**。**旧参数 `-WithPython` / `-NoPython` / `--no-python` 已全部移除**；
  `fsos.py build --with-python` 会被明确拒绝（运行时已退役，不存在"含 Python"的构建变体）。
  不要再向用户推荐这些参数。
- `FSOS_SKIP_USERLAND=1` 可跳过 `userland/` 用户态程序构建；`FSOS_CC` / `FSOS_CXX` /
  `FSOS_NM` / `FSOS_OBJCOPY` / `FSOS_AR` / `FSOS_CROSS_PREFIX` 覆盖工具选择。
- 退出码：`0` 成功 / `1` 构建失败 / `2` 产物校验失败 / `3` 运行验证失败 /
  `4` 工具链缺失 / `5` 参数非法。

### 产物

| 路径 | 内容 |
|------|------|
| `output/kernel.bin` / `output/kernel_clean.bin` | 平坦内核（已裁掉 Multiboot2 前导空洞） |
| `output/image.img` | **4GB 稀疏**可启动磁盘镜像（`DISK_SECTORS = 8388608`） |
| `output/boot.bin` / `output/loader.bin` | 引导扇区（严格 512B）/ 二级引导 loader |
| `output/Auto/FSOS_UEFI.{vmdk,vmx}` | UEFI + VMware 产物（`pack --uefi` 或 `pack --vmdk`，后者隐式启用前者） |
| `iso/FSOS.iso` | El Torito ISO（`pack --iso`） |

> **已移除的产物**：`output/CINT.MOD` / `output/JVM.MOD` 不再由构建链生成。
> `output/` 下若残留同名文件，是历史构建遗留，不会被写入新镜像。

内核体积上限见 [`layout.h`](layout.h) 的
`KERNEL_MAX_SECTORS = LBA_USER_SB - LBA_KERNEL = 6991` 扇区（≈3.5MB）。
历史记录中的"约 2.84 MB"来自更早的构建，**不作为当前值**；实际体积以本次
`fsos.py build` 输出为准。

---

## 三、运行

### QEMU（当前唯一被验证的路径）

```bash
python first/tools/fsos.py verify --timeout 30 --no-gdb   # 无头验证，断言 FSOS_BOOT_OK
python first/tools/fsos.py verify --no-gdb --assert-selftest 7 --assert-init-stages --settle 2
# 交互式窗口运行（临时快照）：
qemu-system-x86_64 -drive file=first/output/image.img,format=raw -snapshot -m 256
```

**成功判据**是串口（COM1）出现 `FSOS_BOOT_OK`：内核在启动原生 ring3 演示后、进入 GUI 主循环
之前写入。[`tools/verify_boot.py`](tools/verify_boot.py) 与 CI 都以它为准。
验证默认使用临时磁盘快照；每次运行独立保存串口、QEMU stderr 和 JSON 报告到
`first/build/verify/`。`--serial-out <路径>` 可额外导出串口日志，`--no-hpet` 可验证定时源回退。
观察期间的致命内核异常会使验证失败；自检记录中的合法 `skip` 会单独报告。
启动哨兵不代表所有桌面或 BusyBox 功能已验收。

### 启动流程与登录

当前构建（[`user/app.c`](user/app.c) 的 `PSBX_AUTO_DESKTOP = 1`）会**自动以第一个
root/admin 账户登录并直接进入图形桌面**，不再先显示登录界面；桌面注销/退出后才回到登录界面，
重新登录再进桌面。

| 用户名 | 密码 | 角色 |
|--------|------|------|
| admin | admin | 管理员 |
| guest | guest | 普通用户 |

> 首次启动（或磁盘用户数据损坏时）会自动重建以上默认账户。
> 旧版“启动后按 Enter、输入 admin 进主菜单，再用 T/M/G/P/L 键选功能”的流程
> （`app.c` 的 `screen_main()`）在当前代码中**已无任何调用点**，请勿按旧文档操作。

### VMware（产物可生成，但未验证）

```bash
python first/tools/fsos.py pack --uefi --vmdk
# 产物: first/output/Auto/FSOS_UEFI.vmdk + FSOS_UEFI.vmx（UEFI 固件, guestOS=other-64）
```

用 VMware Workstation/Player 打开 `first/output/Auto/FSOS_UEFI.vmx`。
重打包会更新 vmdk/VMX，需保留旧状态时先备份；已有虚拟机可能沿用 `.nvram` 中的旧 EFI 配置。
`run-vmware.ps1` 优先查找 `first/output/Auto/FSOS_UEFI.vmx`，
仅在新产物不存在时回退到旧的 `first/output/vmware/FSOS.vmx`。

### ISO

```bash
python first/tools/fsos.py pack --iso      # → first/iso/FSOS.iso
python first/tools/fsos.py verify iso/FSOS.iso --mode cdrom --data-disk output/image.img --no-gdb --assert-selftest 7 --assert-init-stages --settle 5
```

旧脚本 [`make_iso.py`](make_iso.py) 断言输入恰为 1.44MB 软盘镜像
（`assert len(floppy) == 1474560`），与当前 4GB 稀疏 `image.img` 不符，**请勿使用**；
请用 `pack --iso`（由 [`tools/build_iso.py`](tools/build_iso.py) 实现）。
2026-11-27 已修复模式切换、远跳指针与入口段选择子，并验证 BIOS El Torito 启动至桌面。
当前 ISO 不提供完整数据盘；仅挂光盘时文件系统自检失败，BusyBox/持久化不可据此验收。
`--data-disk` 显式附加已有 FSOS raw/VMDK 数据盘，以临时快照运行；仅接受 BIOS 光盘启动，
不允许光盘失败后回退硬盘。`fsos.py verify` 的相对镜像路径以 `first/` 为基准。

---

## 四、桌面与功能

图形桌面就是系统主界面（`user/wm.c` + `window.c` + `compositor.c` + `theme.c` + `shell.c`）：

- **窗口管理**：标题栏拖动、八方向缩放、最小化 / 最大化 / 还原、焦点与层级、窗口动画、
  任务栏与 Dock、吸附（snap）。窗口按钮从左到右为关闭 ×、最小化 —、最大化 □
  （最大化后显示两个重叠方框表示还原）。
- **桌面图标（7 个）**：此电脑、Visual Studio Code、Chrome、安全中心、系统日志、文档、FSOS 应用。
- **开始菜单（13 项）**：文件管理器、Visual Studio Code、终端、设置、关于、用户、时钟、
  磁盘工具、任务管理器、Chrome、安全中心、系统日志、注销。
- **桌面右键菜单**：打开终端、文件管理器、Visual Studio Code、磁盘工具、刷新桌面、自动排列图标、
  关于本机、关机、重启。

### 快捷键（`wm.c` 的 `g_hotkeys[]` 表，14 项）

| 快捷键 | 功能 |
|--------|------|
| `Win` | 开始菜单 |
| `Alt+Tab` / `Shift+Alt+Tab` | 切换窗口 / 反向切换 |
| `Alt+F4` | 关闭窗口 |
| `Win+D` | 显示桌面 |
| `Win+T`、`Win+R`、`Ctrl+Alt+T` | 终端 |
| `Win+E` | 文件管理器 |
| `Win+I` | 设置 |
| `Win+L` | 注销 |
| `Ctrl+Alt+Del` | 任务管理器 |
| `Ctrl+Alt+L` | Linux 兼容性测试 |
| `F1` | 快捷键帮助层 |

> 热键用“修饰键完全相等”比较（`mods == g_hotkeys[i].mods`），多按一个修饰键即失效。

### 应用

文件管理器、终端、设置、用户管理、时钟、关于、磁盘工具、
任务管理器、Chrome 风格浏览器（Omnibox + 真实 DNS/TCP/HTTP 下载并渲染）、
安全中心（明文口令 + XTEA 加密演示 + 审计）、系统日志查看器。

- **任务管理器**：作为普通窗口打开（开始菜单「任务管理器」或 `Ctrl+Alt+Del`），
  含性能面板与结束进程。
- **Visual Studio Code**：当前入口展示兼容性状态页，原版 VS Code 尚不能运行。
  Python / C/C++ / Java 菜单项已移除，旧动作 ID 转到该状态页；遗留 DevStudio 源码不代表可用语言环境。

### 终端（两个实现，注意区别）

1. **ring3 用户态终端**（`userland/terminal.c`，提示符 `fsos$ `）——**桌面/开始菜单/快捷键
   「终端」打开的就是它**（`wm.c` 的 `ACT_TERMINAL` → `kernel_spawn_userland("terminal")`），
   按需派生。命令通过 `fsos_shell` 异步交给真实 BusyBox ELF；兼容层仍只覆盖部分 Linux 能力。
   本轮实测命令及限制见 [`LINUX_TERMINAL.md`](LINUX_TERMINAL.md) 和第一节。
2. **内核内 C 终端**（`user/terminal.c`）保留在 `g_app[8]`，但当前无桌面菜单/快捷键入口。
   历史同步 mini-shell 自检与异步 BusyBox 不兼容，启动时明确报告
   `shell-selftest status=skip reason=legacy-sync-shell-retired`；真实命令使用 QEMU 终端验收脚本验证。

`bt` / Better terminal 无桌面入口，交付内核不链接 MicroPython，不能通过 `python` 进入内嵌 REPL。

从仓库根目录复现基础终端验收（报告包含逐命令输出；默认临时快照）：

```bash
python first/tools/verify_linux_terminal.py first/output/image.img --output build/linux-terminal-bios
python first/tools/verify_linux_terminal.py first/output/uefi_disk.img --firmware uefi --output build/linux-terminal-uefi
# ISO 启动 + 临时数据盘，含嵌套目录创建/切换/删除：
python first/tools/verify_linux_terminal.py first/output/image.img --cdrom first/iso/FSOS.iso --kernel-paths --output build/linux-terminal-iso
```

### Better terminal（`apps/pt`，遗留源码与宿主工具）

历史实现包含宿主 PySide6 / 内核文本两个后端。模块化源码曾由
`python tools/bundle_pt.py --frozen` 拼成单文件 `pyroot/bt.py` →
`micropython/ports/fsos/gen_frozen_fsos.c`；修改这套遗留应用应改 `apps/pt`，不要手改生成的 `pyroot/bt.py`。
该冻结流程不再进入交付构建，不能用来修改当前 BusyBox 终端。宿主工具本轮未验收。

- 逐字节对照副本在 `apps/pt/_upstream/`，由 [`tools/sync_pt.py`](tools/sync_pt.py) 维护。
  外部原项目目录默认 `D:\better terminal_project\pt`，**可用环境变量 `FSOS_PT_UPSTREAM`
  或 `--src` 覆盖**；目录不存在时 [`tools/test_pt.py`](tools/test_pt.py) 的“原项目完好性”
  一节会**自动跳过**（不再判失败）。
- `python tools/test_pt.py`：终端应用宿主侧自检。
- `python tools/check_env.py`：pt 应用的宿主环境自检（PySide6 等，可选）。

---

## 五、磁盘布局（唯一权威定义：[`layout.h`](layout.h)）

`layout.h` 记录了本项目最昂贵的一课：用户库曾硬编码在 LBA 64/65，而内核镜像自 LBA 9 起，
于是「保存数据」等于「覆盖内核代码」——首次启动写盘就把内核写坏，之后每次启动都读到坏内核，
表现为**偶发启动失败**，极难定位。因此规定：所有持久化区域必须集中在 `layout.h` 定义、
位于内核之后、彼此不重叠，并由构建脚本做重叠校验。

| LBA | 用途 |
|-----|------|
| 0 | 引导扇区（512B） |
| 1..8 | 二级引导 loader（`LOADER_SECTORS = 8`） |
| 9 .. 6999 | 内核镜像（上限 `KERNEL_MAX_SECTORS = 7000-9 = 6991` 扇区） |
| 7000 | 用户库超级块（`LBA_USER_SB`） |
| 7001 | 用户库记录 `UserRec[16]`（`LBA_USER_REC`） |
| 7020 | 系统配置区（`LBA_SYSCONF`，4 扇区：主题 / 配色 / 分辨率 / 开发工具偏好） |
| 7040 | krn 文件系统目录（`LBA_FS_DIR`，4 扇区） |
| 7060 .. 9107 | krn 文件系统数据（`LBA_FS_DATA`，`FS_DATA_SECS = 2048` 扇区 = 64 文件 × 32 扇区） |
| 9300 / 9312 | 大二进制原始区（`LBA_BIGBIN_HDR` / `LBA_BIGBIN`，静态 busybox 等） |
| 4,000,000 | 历史 CINT.MOD 窗口（1GB 预留，不再打包模块） |
| 6,097,152 | 历史 JVM.MOD 窗口（1GB 预留，不再打包模块） |
| 8,388,607 | 安装标记 `"PSB1"`（`DISK_SECTORS - 1`，由图形安装器写入） |

- 整盘 `DISK_SECTORS = 8388608` 扇区 = **4GB**（512B/扇区）；构建产物是**稀疏文件**。
- 内核加载于 `0x100000`；内核堆 `KHEAP_START=0x01800000` .. `0x1C000000`；
  用户空间 `0x20000000` .. `0xC0000000`（`USER_CODE_BASE=0x20020000`）；
  Linuxulator 自 `0x28000000` 起；历史 MicroPython 的 8MB 窗口 @ `0x01000000` 仍被 PMM 保留。
- 解释器模块不再编译或写入交付镜像。UEFI 将持久化区和 BusyBox 原始区涉及的 FAT 簇
  标为坏簇保留，避免分配给 `BOOTX64.EFI` 或 `KERNEL.BIN`。

### 引导内存布局（[`boot/loader.asm`](boot/loader.asm)）

| 区域 | 用途 |
|------|------|
| `0x500` | 引导扇区存入的启动盘号（loader 读取） |
| `0x7C00-0xBBFF` | BIOS 预载的镜像前 16KB（含引导扇区与 loader） |
| `0x7E00-0x8E00` | loader 自身（`org 0x7E00`） |
| `0x9000-0xEFFF` | 页表区：PML4@`0x9000`、PDPT@`0xA000`、PD0..PD3@`0xB000-0xE000`（2MB 大页恒等映射） |
| `0x10000` | int13h 分块读内核的低端缓冲（每块再经保护模式小程序搬到 1MB+） |
| `0x100000+` | 内核最终位置（块加载时即就位，不再二次搬运） |
| `0x90000` | 引导期临时栈（低于 1MB） |
| `0xB0000` | 从 VGA ROM 拷来的 8x8 字体（mode13h 不使用的高 64KB 显存） |
| `0x1D000000` | 长模式内核栈顶（向下增长） |

---

## 六、项目结构

```
first/
├── layout.h              # 磁盘布局唯一权威定义
├── REPAIR_NOTES.md       # 修复记录与验证边界（权威）
├── tools/                # 构建 / 打包 / 验证工具链（Python，约 1.4 万行）
│   ├── fsos.py           # 唯一入口: checkenv / build / verify / pack / run / clean
│   ├── host_platform.py  # 宿主平台差异的唯一分支点（三平台 × 32/64 注入表）
│   ├── kernel_build.py   # 内核构建编排（增量缓存 + 产物守卫 + LBA 重叠校验）
│   ├── make_uefi_disk.py / pack_uefi.py / build_iso.py
│   ├── env_report.py     # checkenv 实现
│   ├── tests/            # 宿主侧单元测试（把真实 .c 编译进来执行）
│   └── _*.py             # 一次性调试脚本（已 .gitignore，不在构建路径上）
├── boot/                 # boot.asm / loader.asm / iso_boot.asm / uefi/main.c
├── kernel/core/          # 内核核心：kernel.c / sched / paging / vfs / elf / linux ...
├── kernel/drivers/       # gfx / vga / kb / mouse / ata / serial / idt / pic / pit ...
├── user/                 # 窗口管理器 / 桌面 / 应用 / CJK 字体 / 语言运行时桥接
├── platform/             # 平台层（部分仍是占位实现）
├── userland/             # ring3 用户态程序（crt0.asm + libc + gui + 3 个程序）
├── apps/pt/              # Better terminal 移植（core / host / kernel / pkg / _upstream）
├── pyroot/               # bt.py 与 gen_frozen.py
└── micropython/ports/fsos/   # MicroPython 裸机端口（NASM setjmp / chkstk）
```

---

## 七、已知限制（术语界定）

先明确术语，避免把不同层级的问题混为一谈：
- **隔离架构**：指 ring0/ring3 边界与地址空间保护的整体设计；
- **用户指针校验**：指 syscall 入参/出参缓冲区的范围与权限检查；
- **物理帧分配器**：指 PMM 是否基于真实物理内存位图而非内核堆别名。

- **隔离仍不完整**：GUI 与多数内建应用运行在 ring0；ring3 进程已有独立页表和调度时的
  CR3 切换，不能再描述为全部共享同一地址空间，但仍需持续核查用户映射和 syscall 边界。
- **用户指针校验**：2026-11-15 已新增 `uaccess_write_ok` 等检查并接入多条 syscall
  （见 [`KERNEL_HARDENING_20261115.md`](KERNEL_HARDENING_20261115.md)），但**尚未覆盖全部路径**。
- **物理帧分配器**：PMM 已使用真实页帧位图和引用计数；当前主要依赖物理内存总量和
  固定保留区，尚未完整按逐段 E820/UEFI 内存图管理可用范围。
- 多用户为"仿真"：角色只控制 GUI 功能开关；密码明文存储（用户明确要求保留）。
- **语言运行时已移除**：`python` 命令不再提供内嵌 REPL；内核 C 终端注册了但无桌面入口；
  不存在 C/C++/Java 解释器功能。
- 中文放大用最近邻整数拉伸；抗锯齿路径未启用（旧的 `g_scale>1` 说法来自历史基线）。
- 终端中文输入不受支持（PS/2 键盘映射为 ASCII）。
- ATA 仅主通道 PIO 轮询（含 LBA48 能力位探测），无 DMA。
- **测试状态**：2026-11-27 开发前全量 1278 项通过（1 项跳过）；本轮相关 103 项通过。
  旧文档中 "test_terminal_app.py 会失败"的说法已过时。

[`../PROJECT_ANALYSIS.md`](../PROJECT_ANALYSIS.md) 第六节是**修复前基线**，
只用于理解历史根因；当前状态请以 [`../FIXES.md`](../FIXES.md)、本文件第一节与近期
`*_20261115.md` 文档为准。

---

## 八、技术亮点

- 自定义 BIOS 引导扇区 + 二级 loader：分块 int13h 读内核 → 经保护模式小程序直接搬到 1MB+
  （避开 SeaBIOS 运行期清低内存造成的竞态）。
- 64 位长模式：PML4 / PDPT / PD 三级页表 + 2MB 大页恒等映射；`idt.c` 用 `cs & 3` 做 ring3
  故障隔离（用户态崩溃只杀进程，不拖垮内核）。
- **Linux ELF 兼容层**：运行真实 BusyBox 命令子集；支持范围与未完成能力单独记录，
  不等于完整 Linux 用户空间。
- **真实单元测试**：把内核 `.c` 连同桩化硬件头 `#include` 进宿主测试程序执行，
  能捕获真实回归（`tools/tests/`，测试数量与执行范围见第一节）。
- **产物守卫**：引导扇区严格 512B、镜像尺寸 == `DISK_SECTORS*512`、
  LBA 区域重叠、UEFI FAT 文件完整性与 ISO 加载器页表边界校验。
- **单一构建驱动** `fsos.py`：退出码分层（0/1/2/3/4/5）+ 跨平台注入表 + 增量构建缓存；
  旧 PowerShell 编排已全部退化为转发壳，消除了双构建系统漂移。
- `layout.h` 的故障笔记与 `REPAIR_NOTES.md` 的诚实边界声明。

---

## 九、文档导航

| 文档 | 内容 |
|------|------|
| [`../README.md`](../README.md) | 仓库总览、构建/运行、验证状态 |
| [`REPAIR_NOTES.md`](REPAIR_NOTES.md) | 2026-10-01 修复记录与**验证边界**（权威） |
| [`../PROJECT_ANALYSIS.md`](../PROJECT_ANALYSIS.md) | 全项目静态分析（P0/P1/P2 + 建议行动） |
| [`GUI_DESIGN_FOUNDATION.md`](GUI_DESIGN_FOUNDATION.md) | GUI 设计系统审计与**当前权威完成度**（17 阶段口径） |
| [`GUI_UPGRADE.md`](GUI_UPGRADE.md) | 历史实施记录（“十阶段已落地”的结论已被上文取代） |
| [`apps/pt/README.md`](apps/pt/README.md) | Better terminal 移植说明 |
| [`../.codeartsdoer/specs/`](../.codeartsdoer/specs) | 13 个规格目录（需求意图唯一记录） |
