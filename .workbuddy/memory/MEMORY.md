# 项目记忆 (project_system)

## PixelSandbox OS v0.2 — 64 位 x86-64 长模式裸机操作系统内核
- 超项目 project_system → 子项目 first/（C freestanding + NASM + MicroPython）
- 64 位长模式：两级引导（boot.asm 读 loader → loader.asm 三段读内核 + 页表 + 长模式）、2MB 大页 identity 映射 1GB
- 模块：idt/pic/pit 中断（MS x64 ABI）、vga mode13h、ps/2 键盘/鼠标（Shift/Ctrl 跟踪）、ata PIO LBA28、user 账户持久化、gui 对话框、app 登录/用户管理、terminal root shell、wm 窗口管理器
- 内嵌 MicroPython v1.22.0（64 位移植，终端 python/bt 命令，krn 模块桥接内核服务）
- 构建：`build-mingw.ps1 -WithPython`（-Arch x64 默认 / x86 回退）；运行：`run-qemu.ps1`（必须 qemu-system-x86_64）
- 验证：`verify-py64.ps1`（REPL 自动化）+ `run-qemu.ps1 -Verify`（串口）
- 关键坑（详见 2026-08-23 / 2026-08-30 记录）：
  - qemu-system-i386 不支持 64 位 guest，必须用 x86_64
  - SeaBIOS int13h 不写 VGA 显存 → 第二段缓冲必须用低端 RAM
  - MinGW x64 用 MS x64 ABI（中断传参 rcx/rdx/r8/r9 + shadow space）
  - jmp_buf 必须 >=128B，否则 nlr 缓冲溢出栈帧破坏 callee-saved 寄存器
  - ROM_LEVEL_MINIMUM 禁用了 input/str %，bt 依赖 input（已启用）、str % 未启用（体积限制，bt 用拼接）
- **磁盘布局约束（重要）**：内核在镜像中占 LBA 9 起约 2580 扇区；
  用户库持久化区固定在 **LBA 2800/2801**（`user.c: USER_SB_LBA`）。
  任何持久数据区都**绝不能**落在内核区间内——否则首次启动 `user_save()` 会覆盖内核代码，
  造成"第 1 次启动成功后镜像被写坏、之后每次启动崩溃"的假性间歇故障。
  `build-mingw.ps1` 已加硬校验（内核结束 LBA 不得 > 2800），内核变大时会构建报错。
- 已知限制：MicroPython str % 格式化不可用；screendump 对 mode13h 偏色（QEMU 显示层问题，非内核 bug）；无用户态隔离
