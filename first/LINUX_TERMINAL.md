# Linux 终端兼容进度（2026-11-15）

FSOS 保留自研内核，通过 Linux ELF / 系统调用兼容层运行真实 BusyBox，未替换为 Linux 发行版。图形终端和原有内核终端均使用此后端。

## 已接入

- 简单命令直接运行 BusyBox applet，包括 `ls`、`cat`、`uname`、`mkdir`、`rm`、`cp`、`mv`、`grep` 等；其可用程度仍取决于当前系统调用实现。
- 其他命令交由 BusyBox `ash -c`。实际启动验证覆盖 `echo`、`pwd`、`cd /home` 后再次 `pwd`、`ls /`。
- 每条命令独立启动，当前目录保留；Shell 变量和函数不跨命令保留。
- 输出异步轮询，过滤 ANSI CSI 控制序列；Ctrl+C 请求终止当前会话的进程，关闭窗口释放会话。
- 最多四个会话，每个输出缓冲区 16 KiB；缓冲区满时提示输出未完整保留。
- 旧编译器、解释器和开发界面退出默认构建；原版 VS Code 入口目前仅展示兼容状态，不提供替代编辑器。

## 尚未完成

这不是完整交互式 Linux 终端：标准输入目前返回 EOF，没有完整 PTY 或终端仿真。交互式程序、密码输入、作业控制尚不可用。每行命令受约 200 字节限制，直接 applet 调用最多八个参数（含命令名）。

尚无完整 `/bin` 可执行文件链接树。管道、重定向、变量展开等交由 ash 解析，但依赖外部命令解析及未完成的 ABI，不能视为已支持。不要以此版本执行重要服务器维护任务。

`ssh`、`scp`、`sftp` 会明确提示 OpenSSH 未安装，不建立远程连接。`code` 和桌面 VS Code 入口明确显示尚不可运行。后续需要补齐交互输入、PTY、进程与文件描述符语义，并验证 OpenSSH；完整原版 VS Code 还需要其运行时与图形依赖兼容。

## 本轮验证

- `python -B first/tools/fsos.py build` 构建成功。
- 141 项相关回归测试：140 项通过、1 项跳过。覆盖终端、ELF 加载、文件系统、网络资源生命周期、共享地址空间和 Dock 等；并非全仓测试通过声明。
- `python -B first/tools/verify_linux_terminal.py first/output/image.img --output build/linux-terminal-final-20261115`：QEMU 实际启动，通过上述命令输出、目录保持、SSH 状态提示及窗口关闭检查，串口未出现内核异常。
- 修复静态 PIE 的 `PT_DYNAMIC` 被误判为外部库依赖的问题；仅实际含 `DT_NEEDED` 的映像进入依赖加载流程。

上述运行验证来自 QEMU。VMware 与物理机上的驱动、网络及长期稳定性仍需各自验证。

## 2026-11-27 启动路径补充验收

BIOS 与 UEFI 的真实 BusyBox 基础命令、目录保持、SSH 未安装提示及关闭窗口已验收。
UEFI 打包现在包含与 BIOS 相同的 BusyBox ELF，并在 FAT 中保留其原始扇区，避免覆盖启动文件。

ISO 可以配套 FSOS 数据盘运行终端。从仓库根目录执行：

```bash
python first/tools/fsos.py verify iso/FSOS.iso --mode cdrom --data-disk output/image.img --no-gdb --assert-selftest 7 --assert-init-stages --settle 5
python first/tools/verify_linux_terminal.py first/output/image.img --cdrom first/iso/FSOS.iso --kernel-paths --output build/linux-terminal-iso
```

实测通过全部 7 项启动自检，以及 11 条终端命令（包括 `mkdir /home/kcheck`、进入该目录、
`cd ..` 与 `rmdir kcheck`）、SSH 状态提示和关闭窗口。证据在
`../build/development-20261127-iso-data/terminal-iso/results.json`。
QEMU 使用临时快照，验证不会把这些目录变更写回源镜像；仅挂光盘时仍无 ATA 数据盘，
`fsmount fail/notready`，不是独立 Live 系统。此轮未新增 OpenSSH、PTY 或完整 Linux 兼容能力。
