# 自研内核完善记录（2026-11-15）

本轮保留 FSOS 自研内核，集中修复内存、进程、系统调用和文件系统的真实故障路径。没有将系统替换为 Linux，也不表示 Linux ABI 已完整实现。

## 修复范围

| 范围 | 原问题 | 当前行为 |
| --- | --- | --- |
| 分页 | 只看叶子权限，遗漏上级限制；解除映射时意外放宽权限；大页覆盖小页表造成泄漏 | 按整个页表层级计算有效 USER/RW/NX；取消映射不修改上级权限；替换映射释放原小页表和自有页帧 |
| 用户缓冲区 | 内核输出接口能写入只读用户页 | 新增可写区间检查，原生 READ/LIST、copy_to_user 及 Linux read/stat/getcwd/pipe/wait 等输出先验证再修改 |
| 内存分配 | BRK/mmap 中途失败留下已分配页；Linux BRK 可收缩到堆下界之外 | 失败回滚本次分配，保留旧断点/游标；拒绝越界收缩和长度回绕 |
| 进程创建 | 上下文耗尽仍创建可运行子进程；TLS 标志错误；fork 丢失堆游标 | 先预留上下文，失败释放；正确识别 TLS 标志并拒绝非法地址；继承堆与映射游标 |
| 进程等待 | 忽略 WNOHANG，非阻塞等待也会阻塞 | 活跃子进程返回 0 且不修改状态；退出状态只消费一次；未实现的进程组选项明确报错 |
| 管道与向量写 | 创建失败泄漏；端点读写方向错误；短写可能跳过数据 | 分配失败不留下资源；校验端点方向；区分暂时无数据、EOF、无读端；writev 返回原始输入的连续前缀 |
| 路径与文件 | 相对路径丢失 cwd、长路径截断、偏移溢出、二进制 NUL 丢失、短读暴露未初始化尾部 | 有界规范化路径，保留 cwd 和多层父目录语义；64 位偏移校验；精确长度写入与空洞补零；失败保留偏移和大小 |
| 目录操作 | 小缓冲枚举丢项；跨目录重命名只修改部分状态；删除目录忽略失败 | 目录游标可续读和复位；跨目录 rename 返回 EXDEV、不改变源数据；删除前检查内容，底层失败时保留目录 |

TLS 标志与等待标志核对依据是 Linux 官方的 [clone UAPI](https://raw.githubusercontent.com/torvalds/linux/master/include/uapi/linux/sched.h) 和 [wait UAPI](https://raw.githubusercontent.com/torvalds/linux/master/include/uapi/linux/wait.h)。旧测试中复制错误常量的模拟测试已被实际分支回归替代。

## 验证入口

在仓库根目录执行：

```powershell
python -B first/tools/fsos.py build
python -B first/tools/verify_linux_terminal.py first/output/image.img --kernel-paths --output build/kernel-hardening-final-20261115
```

新增实现级测试位于 `first/tools/tests/`：

- `test_kernel_linux_lifecycle.py`：实际 Linux 分发分支，覆盖管道反复失败、资源耗尽、TLS、wait、内存失败回滚、writev 与文件错误传递。
- `test_native_syscall_safety.py`：实际原生系统调用与 uaccess，覆盖只读/跨页输出、堆回滚、命令长度与会话边界。
- `test_paging_lifecycle.py`：实际页表与内核堆，覆盖逐级权限、取消映射和反复大页替换；新增五个用例在修复前均能复现失败。
- `test_vfs_boundaries.py`：实际 VFS，覆盖路径、二进制内容、文件偏移、错误保持、目录续读和删除。

最终相关回归共 101 项：100 项通过、1 项因宿主缺少低地址物理 RAM 映射跳过。内核构建通过，QEMU 最新镜像启动验证通过。构建与测试日志位于 `build/kernel-hardening-*-20261115.log`，QEMU 命令输出记录位于 `build/kernel-hardening-final-20261115/results.json`。启动测试使用临时磁盘，检查 BusyBox 命令、目录保持、嵌套路径、mkdir/rmdir、SSH 状态提示和窗口关闭，串口未出现内核异常。

已打包独立 VMware BIOS 测试配置：`build/kernel-hardening-20261115-vmware/FSOS-connectivity.vmx`。磁盘及配置检查通过；此轮未实际运行 VMware 或物理机。

## 仍有的限制

这轮验证不覆盖全部硬件、SMP、长期负载或整个 Linux ABI。管道目前仍采用返回 EAGAIN 的有限兼容行为，没有完整阻塞等待与 SIGPIPE 投递。完整线程组、信号、PTY、OpenSSH 和原版 VS Code 运行环境仍需后续开发。

跨目录 rename 尚无原子磁盘事务，现返回 EXDEV；上层工具可据此选择复制后删除。普通 VFS 精确长度文件写入仍受当前磁盘格式限制，上限为 16,380 字节。更大的文件存储和加载属于独立后续工作。
