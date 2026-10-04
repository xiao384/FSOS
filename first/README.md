# FSOS 使用与开发说明

一个从零编写的 **64 位 x86-64 长模式裸机操作系统**：自研引导链、抢占式调度器、
ring3 用户态与 `syscall/sysret`、VFS 与磁盘文件系统、UEFI GOP / VBE 图形栈、
窗口管理器与桌面应用族，并内嵌 **MicroPython 1.22** 运行时、自制 C / JVM 子集解释器
（以可加载 `.MOD` 模块按需载入）与 Linux ELF 兼容层。

> **版本标识**：本文件过去自称 “FSOS v0.2”，该标签已过期退役；当前状态以
> [`REPAIR_NOTES.md`](REPAIR_NOTES.md) 的日期与边界声明为准。
>
> 构建/验证的**唯一入口是 `tools/fsos.py`**（见下文「二、构建」）。仓库总览见
> 根目录 [`../README.md`](../README.md)，完整静态分析与已知缺陷清单见
> [`../PROJECT_ANALYSIS.md`](../PROJECT_ANALYSIS.md)。

---

## 一、验证状态（先读这一节）

[`REPAIR_NOTES.md:53`](REPAIR_NOTES.md) 的原文（权威表述）：

> - 本次验证针对 Windows/MinGW 与 QEMU BIOS 引导。尚未验证实体硬件、VMware、UEFI、Linux/macOS 宿主构建。

- **已验证**：Windows/MinGW 宿主构建（完整镜像 + CMake）；**QEMU BIOS 引导**（判据是串口哨兵
  `FSOS_BOOT_OK`，不是“没有异常”）；原生 ELF / Linux ELF / 子进程等待演示；宿主侧单元测试。
- **未验证**：UEFI 引导、VMware（vmdk/VMX 产物）、实体硬件、Linux/macOS 宿主构建、
  ISO / El Torito 引导、图形安装器写盘流程。
- 上表来自项目自身的记录文件；本文件整理时**没有重新运行**任何构建、测试或 QEMU。

---

## 二、构建

需要：**MinGW-w64 gcc/g++**（Linux 用 gcc/g++，macOS 用 x86_64-elf-gcc）、**NASM ≥ 2.14**、
GNU `ar` / `nm` / `objcopy` / `objdump`、**make 或 mingw32-make**、**python 3.12+**，
以及 Python 包 `pyfatfs` + `fs`（UEFI/vmdk 打包必需）、`Pillow`（截图/字体/壁纸工具）。
完整清单与安装提示见根目录 [`../requirements.txt`](../requirements.txt)。

在**仓库根目录**执行：

```bash
python first/tools/fsos.py checkenv    # 工具链 + Python 包自检（缺项给出安装命令）
python first/tools/fsos.py build       # → first/output/image.img（4GB 稀疏镜像）
python first/tools/fsos.py verify      # QEMU 启动 + FSOS_BOOT_OK 哨兵断言
python first/tools/fsos.py pack --iso  # → iso/FSOS.iso（El Torito）
python first/tools/fsos.py run         # 用 QEMU 窗口运行最近构建的镜像
python first/tools/fsos.py clean       # 清理构建中间/产物目录
```

- `first/*.ps1`（`build-mingw.ps1`、`pack_iso.ps1`、`run-qemu.ps1` …）现在都是转发到
  `fsos.py` 的**薄壳**。旧文档里的 `.\build-mingw.ps1 -WithPython` 等价于 `fsos.py build`
  —— 交付构建默认已含 MicroPython，只有 `-NoPython` / `--no-python` 才退回轻量桩构建。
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
| `output/CINT.MOD` / `output/JVM.MOD` | 可加载解释器模块（≤2MB，CRC32 校验） |
| `output/Auto/FSOS_UEFI.{vmdk,vmx}` | UEFI + VMware 产物（`pack --uefi --vmdk`） |
| `../iso/FSOS.iso` | El Torito ISO（`pack --iso`） |

最近一次已知内核产物体积：**约 2.84 MB**（2,840,336 字节 = 5,548 扇区，结束于 LBA 5,558）。
内核可用上限是 [`layout.h`](layout.h) 的 `KERNEL_MAX_SECTORS = LBA_USER_SB - LBA_KERNEL = 6991` 扇区（≈3.5MB）。
（该数字取自 `PROJECT_ANALYSIS.md` 的产物统计，本次整理未重新构建核对。）

---

## 三、运行

### QEMU（当前唯一被验证的路径）

```bash
python first/tools/fsos.py run
# 等价: qemu-system-x86_64 -drive file=first/output/image.img,format=raw,index=0,media=disk
python first/tools/fsos.py verify --timeout 30 --no-gdb   # 无头验证，断言 FSOS_BOOT_OK
```

**成功判据**是串口（COM1）出现 `FSOS_BOOT_OK`：内核在启动 3 个 ring3 进程之后、进入 GUI 主循环
之前写入。[`tools/verify_boot.py`](tools/verify_boot.py) 与 CI 都以它为准。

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
**重打包前请删除旧的 vmdk / `.nvram` / VMX**：残留 `.nvram` 会沿用错误的 EFI 配置，
旧 vmdk 里是旧内核。注意 `run-vmware.ps1` 仍在找过期的 `first/output/vmware/FSOS.vmx`。

### ISO

```bash
python first/tools/fsos.py pack --iso      # → iso/FSOS.iso
```

旧脚本 [`make_iso.py`](make_iso.py) 断言输入恰为 1.44MB 软盘镜像
（`assert len(floppy) == 1474560`），与当前 4GB 稀疏 `image.img` 不符，**请勿使用**；
请用 `pack --iso`（由 [`tools/build_iso.py`](tools/build_iso.py) 实现）。
ISO / El Torito **引导路径本身未验证**（分析报告另记录过引导加载器宏名不同步缺陷，
见 `PROJECT_ANALYSIS.md` P0-5）。

---

## 四、桌面与功能

图形桌面就是系统主界面（`user/wm.c` + `window.c` + `compositor.c` + `theme.c` + `shell.c`）：

- **窗口管理**：标题栏拖动、八方向缩放、最小化 / 最大化 / 还原、焦点与层级、窗口动画、
  任务栏与 Dock、吸附（snap）。窗口按钮从左到右为关闭 ×、最小化 —、最大化 □
  （最大化后显示两个重叠方框表示还原）。
- **桌面图标（7 个）**：此电脑、编辑器、Chrome、安全中心、系统日志、文档、FSOS 应用。
- **开始菜单（17 项）**：文件管理器、编辑器、终端、开发、设置、关于、用户、时钟、
  Python、C/C++、Java、磁盘工具、任务管理器、Chrome、安全中心、系统日志、注销。
- **桌面右键菜单**：打开终端、文件管理器、编辑器、磁盘工具、刷新桌面、自动排列图标、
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

文件管理器、编辑器（VSCode 风格多标签）、终端、开发（DevStudio 统一编辑
Python / C/C++ / Java，可切换 VSCode 风格编辑器）、设置、用户管理、时钟、关于、磁盘工具、
任务管理器、Chrome 风格浏览器（Omnibox + 真实 DNS/TCP/HTTP 下载并渲染）、
安全中心（明文口令 + XTEA 加密演示 + 审计）、系统日志查看器。

- **任务管理器**：作为普通窗口打开（开始菜单「任务管理器」或 `Ctrl+Alt+Del`），
  含性能面板与结束进程。
- **Python / C/C++ / Java 菜单项**：都打开 DevStudio 的对应语言模板，由自制子集解释器执行
  （`cint` / `jvm` 模块，非完整语言标准）。

### 终端（两个实现，注意区别）

1. **ring3 用户态终端**（`userland/terminal.c`，提示符 `FSOS> `）——**桌面/开始菜单/快捷键
   「终端」打开的就是它**（`wm.c` 的 `ACT_TERMINAL` → `kernel_spawn_userland("terminal")`），
   内核启动时也会派生一个。它是迁到用户空间的“内置 App”，崩溃只杀自己。
   命令集较小：`help`、`ls`、`cat <file>`、`echo <text>`、`about`、`whoami`、`sysinfo`、
   `clear`、`exit`。
2. **内核内 C 终端**（`user/terminal.c`，60+ 命令：`help`/`ls`/`cat`/`grep`/`wget`/`ping`/
   `ifconfig`/`bb`/`run`/`vtest`/`python`/`bt` …）。它作为 WM 应用注册在 `g_app[8]`，
   但**当前没有任何菜单/快捷键打开它**（唯一调用 `terminal_run()` 的 `screen_main()` 已无调用点），
   属于“已实现但当前不可达”。

> 因此 **`bt`（Better terminal）当前无法从桌面进入**；`python` 命令也在上面那个不可达的
> C 终端里，且它本身是空操作（`terminal.c` 调 `mp_fsos_run(MP_MODE_REPL)`，
> 而 `mp_entry.c` 在启用编译器时直接 `return 1`，可用的缓冲式 REPL `mp_fsos_run_buffered()`
> 没有调用方）。内嵌 MicroPython v1.22.0 确实以 `libfsos.a` 链接进内核，并通过 `krn` 模块
> 向 Python 暴露系统服务，但“输入 `python` 进 REPL”这条旧文档描述**与实现不符**。

### Better terminal（`apps/pt`，宿主侧仍可用）

一份核心 + 两个后端（宿主 PySide6 / 内核文本）。模块化源码由
`python tools/bundle_pt.py --frozen` 拼成单文件 `pyroot/bt.py` →
`micropython/ports/fsos/gen_frozen_fsos.c`；**改终端请改 `apps/pt`，不要手改 `pyroot/bt.py`**。
包管理能力：`pkg list` / `install <pkg>` / `run <pkg>` / `unzip [-l] <pkg>` / `pkg remove <pkg>`。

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
| 4,000,000 | CINT.MOD 模块窗口（1GB 预留） |
| 6,097,152 | JVM.MOD 模块窗口（1GB 预留） |
| 8,388,607 | 安装标记 `"PSB1"`（`DISK_SECTORS - 1`，由图形安装器写入） |

- 整盘 `DISK_SECTORS = 8388608` 扇区 = **4GB**（512B/扇区）；构建产物是**稀疏文件**。
- 内核加载于 `0x100000`；内核堆 `KHEAP_START=0x01800000` .. `0x1C000000`；
  用户空间 `0x20000000` .. `0xC0000000`（`USER_CODE_BASE=0x20020000`）；
  Linuxulator 自 `0x28000000` 起；MicroPython GC 堆是固定的 8MB 窗口 @ `0x01000000`。
- 解释器模块从固定高地址窗口按需映射（CINT@`0x40000000`、JVM@`0x80000000`），
  运行结束即清零并解除映射——**空闲内核中不含任何解释器代码**。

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

## 七、已知限制

- 教学性质：**GUI 与用户态程序都编译进内核**，`app_run()` 运行在 ring0；只有 3 个内嵌 ELF
  真正跑在 ring3。
- **没有真正的物理内存分配器**（`pmm_alloc_frame()` 是对 `kmalloc` 的包装），
  **系统调用不校验用户指针**（全树没有 `copy_from_user` / `copy_to_user`）。
- 多用户为“仿真”：角色只控制 GUI 功能开关，终端固定 root；密码明文存储
  （用户明确要求保留该格式；`crypto.c` 的 XTEA 只被演示按钮调用）。
- 沙盒安全子系统与更新器**未接线**（`sandbox_init()` 无调用点，`updater_verify()` 恒返回成功）。
- `python` 命令是空操作、内核 C 终端当前不可达（见上文）；C/C++ 与 Java 是自制子集解释器，
  不提供完整语言标准。
- 抗锯齿文字路径依赖 `g_scale > 1`，而 `g_scale` 在三条初始化路径中恒为 1（死代码）；
  实际的中文放大是 `cjk.c` 的最近邻整数拉伸。
- 终端 / REPL 中文输入不受支持（PS/2 键盘映射为 ASCII）。
- ATA 仅主通道 PIO 轮询（含 LBA48 能力位探测），无 DMA。
- `tools/tests/` 中至少 `test_terminal_app.py` 的若干断言与当前代码不一致
  （仍期望 `NAPP = 10` 与 `ACT_TERMINAL` 调用 `terminal_open()`），
  因此 `python -m pytest tools/tests` 预计会在该文件失败。

更完整的缺陷清单（含证据行号）见 [`../PROJECT_ANALYSIS.md`](../PROJECT_ANALYSIS.md) 第六节。

---

## 八、技术亮点

- 自定义 BIOS 引导扇区 + 二级 loader：分块 int13h 读内核 → 经保护模式小程序直接搬到 1MB+
  （避开 SeaBIOS 运行期清低内存造成的竞态）。
- 64 位长模式：PML4 / PDPT / PD 三级页表 + 2MB 大页恒等映射；`idt.c` 用 `cs & 3` 做 ring3
  故障隔离（用户态崩溃只杀进程，不拖垮内核）。
- **可加载解释器模块 ABI**：固定 VA 窗口 + `'OSM1'` 魔数 + ABI 版本 + 入口范围 + 大小一致性
  + CRC32 校验，10 秒执行预算，运行后清零并解除映射。
- **真实单元测试**：把内核 `.c` 连同桩化硬件头 `#include` 进宿主测试程序执行，
  能捕获真实回归（`tools/tests/`，历史记录 108 项通过，后续文档提到 133–135 项）。
- **产物守卫**：内核 / 模块魔数、引导扇区严格 512B、镜像尺寸 == `DISK_SECTORS*512`、
  模块 ≤2MB、LBA 区域重叠校验。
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
