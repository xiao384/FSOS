# 长期记忆 (MEMORY.md)

## 项目协作边界（最高优先）
- 工作目录：`E:\project\clion\project_system` 为多 agent 共享；`output\Auto` 是另一 agent 文件区，**绝不删改移**。
- 改动共享内核代码（`kernel.c`、ring3 路径、PML4 映射、`sched.c`/`paging.c`）或标注「并发 WIP」区域前，先向 Claude 编排者确认归属，避免与 GPT/DeepSeek 冲突。

## 系统品牌与命名
- 产品名：**FSOS（自由安全操作系统）/ Freedom Security OS**。旧名 PixelSandbox/PSOS/像素沙盒已退役（仅历史归档保留）。
- 标识映射：串口哨兵 `FSOS_BOOT_OK`；VM 产物 `output/Auto/FSOS_UEFI.{vmx,vmdk}`（主；`pack --uefi/--vmdk` 的实际输出目录）、`output/FSOS_HDD.{vmx,vmdk}`（早期 BIOS 兜底；当前 `pack --vmdk` 已隐式走 UEFI 打包，不再单独产出 HDD 产物）、`iso/FSOS.iso`。
- PowerShell 坑：中文字串会被编码 mangled，用 `-join([char]0x50CF,...)` 码点构造；`Remove-Item` 类命令需授权，超时就拆成小命令重试。

## 构建 / 验证方法论
- 无头验证只用 VMware：`& 'E:\vmare\vmrun.exe' start <vmx> [nogui]`；截图 `python first/tools/vnc_screenshot.py --host 127.0.0.1 --port 5901 --out f.png`。
- **QEMU 结论已更正（2026-10-01 修复后推翻）**：早期记录的“QEMU TCG 引导不了本镜像；ISO El Torito 路径会 triple fault，勿用”**不再成立**。现在的权威验证路径就是 QEMU **BIOS** 引导：`python first/tools/fsos.py verify`（串口 `FSOS_BOOT_OK` 哨兵断言），CI 也以它为准。
  - 已核实（`first/REPAIR_NOTES.md`，2026-10-01）：Windows/MinGW 构建 + QEMU BIOS 引导（256MB/1024MB）+ 用户程序演示（原生 ELF / Linux ELF / 子进程等待）。
  - 未核实：**实体硬件、VMware、UEFI、Linux/macOS 宿主构建**（原文见 `first/REPAIR_NOTES.md:53`）。
  - **ISO / El Torito 路径仍未验证**，不要拿它当验证依据；`iso_boot.asm` 的宏名不同步缺陷见 `PROJECT_ANALYSIS.md` P0-5。
- 成功标志：串口日志出现 `FSOS_BOOT_OK`（QEMU=`fsos.py verify`；UEFI=`output/Auto/vmware-uefi-serial.log`；BIOS/HDD=`vmware-hdd-serial.log`）。
- 本机 `python3` 是商店占位符，用 `python`(=Python313)；gcc=C:\mingw64\bin；qemu-img=C:\Program Files\qemu；vmrun=E:\vmare\vmrun.exe。
- 每次改内核必须 `build-mingw.ps1 -WithPython`（现为转发到 `tools/fsos.py build` 的薄壳）→ `first/output/kernel_clean.bin`（**~2.84MB**，2,840,336B，早期记录的 ~1.5MB 已过期）→ 删旧 VM 产物重打包（残留 `.nvram` 会用错 EFI 配置、旧 vmdk 是老内核）。
- 交互功能（终端点击、鼠标手感、文字观感、Python REPL/Better terminal）需用户在 VMware GUI 内手动实测。

## 启动架构
- 路径A（主，UEFI）：`first/boot/uefi/main.c`（64 位 PE32+，入口 `efi_main`）→ 从 ESP 根目录 `KERNEL.BIN` 读入 0x100000。`make_uefi_vm.ps1` → `output/FSOS_UEFI.{vmx,vmdk}`（`guestOS="other-64"` + `firmware="efi"`）。
- 路径B（兜底，BIOS/HDD）：`output/FSOS_HDD.{vmx,vmdk}`，boot.asm+loader.asm 从磁盘读内核。

## 内存布局
- 4GB 盘/VM；`layout.h` `DISK_SECTORS=8388608`。物理/虚拟恒等映射（loader 建 0..4GB 2MB 大页）。
- 内核 0x100000 起 (~1.6MB)；堆 `KHEAP_START=0x01800000`..`0x1C000000`（< 用户区 0x20000000）；内核栈 `0x1C000000..0x1D000000`，`rsp=0x1D000000`。
- 模块窗口：CINT `0x40000000`，JVM `0x80000000`；盘内 LBA `LBA_MOD_CINT=4000000`、`LBA_MOD_JVM=6097152`。

## UEFI / 显示
- GOP 颜色：PixelFormat `0=RGBX`（低字节=R）、`1=BGRX`（低字节=B）。palette 以 0xRRGGBB 小端存，**仅 `fmt==0` 需要 R/B 交换**。
- DAC 6bit→8bit：palette 值最大 63，GOP 必须 `v*255/63` 扩展，否则整体暗 4 倍。
- 字体：ASCII 用内置 `boot/uefi/font8x8.h`（UEFI 下 0xB0000 不可靠）。CJK 用 `user/cjk_font.h` 16×16 点阵（2026-09-13 升级并加抗锯齿）。
- 呈现管线：
  - 旧路径：320×200 后台缓冲 → `gfx_gop_present()` 按整数倍 `g_gop_scale` 居中放大上屏。
  - 新路径（2026-09-13，为消除像素风）：GOP 原生分辨率下逻辑坐标仍 320×200，但图元经 `g_scale`（整数倍）放大写入原生缓冲；字形走双线性覆盖混合（`gfx_glyph_aa`、`gfx_draw_cjk_aa`）；逻辑屏居中偏移 `g_off_x/g_off_y`。wm.c 无需改动。
- 鼠标：`mouse.c` `SENS_FP=85/256≈1/3` 逻辑像素/宿主计数；指针白身+黑描边。

## MicroPython / Better terminal
- 端口 Makefile 含内核头目录 `-I$(KERNEL)/kernel/drivers -I$(KERNEL)/kernel/core -I$(KERNEL)/user`。
- 内嵌 BT：`apps/pt/*` → `tools/bundle_pt.py --frozen` → `pyroot/bt.py` + `micropython/ports/fsos/gen_frozen_fsos.c`；改 BT 代码先跑 bundle 再构建。
- `tools/test_pt.py` 42/42 通过（2026-09-12 修复 FakeKrn 后）。

## 快捷键（wm.c g_hotkeys[] 表驱动）
Win=开始菜单、Alt+Tab 切换、Alt+F4 关窗、Win+D 桌面、Ctrl+Alt+Del 任务管理器、Win+R/E/L、Win+L 注销、Ctrl+Alt+T 终端、F1 帮助覆盖层。

## 输入 / 渲染关键机制
- wm 主循环脏帧制：仅在鼠标/键盘/提示条/RTC 变化时整帧重绘。
- MP 终端支持最小 VT100（ESC[K/nD/nC）；stdin 扩展键映射成 readline 序列。
- 默认账户：admin/admin、guest/guest；终端恒 root。
- cint/jvm 是教学级迷你解释器。

## 当前会话结论
- 2026-09-12 基线：UEFI VM 无头启动成功，GUI 正常；Better terminal 42/42；QEMU 仍不支持（**该条已被 2026-10-01 修复推翻：QEMU BIOS 引导现为权威验证路径，见「构建 / 验证方法论」**）。
- 2026-09-13：为消除像素风，GOP 原生路径改为 `g_scale` 放大图元 + `g_off_x/y` 居中 + 8×8/16×16 字体抗锯齿（ASCII/CJK）。wm.c 无改动；VNC 截图显示桌面居中、文字边缘平滑。
- 2026-09-13：桌面图标外框由 `COL_TASK_HI` 改为 `COL_WHITE`，消除用户感知的绿色边框。
- 2026-09-20：整合 GPT 的 FSOS_LanguageStudio v27 树（终端滚动/滚轮/合成器/DevStudio 等），已构建+启动验证通过。
- 仍待用户 VMware GUI 内手动验证：鼠标手感、CJK 文字观感、窗口/任务栏交互。
