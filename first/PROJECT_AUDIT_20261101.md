# 项目 BUG 审查记录（2026-11-01）

本轮审查确认 10 个产品缺陷，其中 4 个应优先修复。证据来自当前源码、实际 C 代码的宿主复现和 QEMU 桌面操作。仅新增审查记录及 `build/audit-20261101/` 中的隔离复现文件，未修改产品代码或原有测试。

文件系统复现使用内存模拟磁盘；桌面复现使用一次性 QEMU 快照。没有向实体磁盘写入，也没有修改用户原有虚拟机磁盘。

## 优先修复：数据完整性和资源生命周期

### A01 · P1：二级子目录中的文件会相互覆盖

- 位置：[filesys.c:72](E:/project/clion/project_system/first/kernel/core/filesys.c:72)。
- 触发：创建 `/a/b`，先在其中写入 `one.txt = FIRST`，再写入 `two.txt = SECOND`。
- 实测：两个目录项得到相同的数据起始扇区；重新读取 `one.txt` 得到 `SECOND`。
- 原因：`fs_alloc_lba()` 只扫描根目录及根目录下的一层目录，遗漏更深目录内已经占用的数据块。
- 修复方向：采用完整的占用位图或遍历所有目录层级；分配前验证范围和重叠，并处理目录循环与磁盘读取失败。
- 证据：[repro_files.log](E:/project/clion/project_system/build/audit-20261101/repro_files.log)。

### A02 · P1：移动二进制文件会破坏内容并删除源文件

- 位置：[filemgr.c:385](E:/project/clion/project_system/first/user/filemgr.c:385)。
- 触发：将通过二进制文件接口保存的文件复制或剪切到另一个目录。
- 实测：8 字节的测试文件被当作文本读取，只复制了长度前缀中的 1 个非零字节；剪切操作仍报告成功并删除源文件。目标二进制读取结果与原文件不同。
- 原因：文件管理器使用按 NUL 结束的 `fs_read_in()` / `fs_write_in()`，没有保留二进制落盘格式和精确长度。
- 修复方向：复制文件的类型与精确字节内容；确认目标完整写入后再删除源文件，并检查删除返回值。
- 证据：[repro_files.py](E:/project/clion/project_system/build/audit-20261101/repro_files.py)。

### A03 · P1：主线程退出会提前释放仍被其他线程使用的页表

- 位置：[sched.c:79](E:/project/clion/project_system/first/kernel/core/sched.c:79)，线程创建共享页表见 [sched.c:538](E:/project/clion/project_system/first/kernel/core/sched.c:538)。
- 触发：Linux 兼容进程创建共享地址空间的工作线程，主线程先退出，桌面随后回收退出线程。
- 实测：真实调度器、堆和页表实现中，页表分配已经释放，工作线程仍是 `TS_READY`，且仍保存该页表地址。
- 影响：工作线程再次运行可能访问已经回收的内存，导致崩溃。复现确认了提前释放，未在实机上触发崩溃。
- 修复方向：按地址空间维护引用计数，最后一个使用者退出时再释放；区分单线程退出与整个线程组退出。
- 证据：[repro_thread_lifecycle.log](E:/project/clion/project_system/build/audit-20261101/repro_thread_lifecycle.log)。

### A04 · P1：断网重连后，旧连接可能误读或关闭新连接

- 位置：[net.c:883](E:/project/clion/project_system/first/kernel/drivers/net.c:883)，调用方持有连接见 [linux_socket.c:78](E:/project/clion/project_system/first/kernel/core/linux_socket.c:78)。
- 触发：建立连接 A，关闭并重新开启网络，再建立连接 B；A 的调用方尚未释放旧句柄。
- 实测：A、B 得到相同的连接槽地址；用 A 的旧句柄读到了 B 的 `new-response`，关闭 A 后 B 无法继续发送。
- 原因：断网时立即将连接槽标记为空闲，调用方保存的指针却没有失效标识。
- 修复方向：为连接句柄增加代次校验，或保留已失效槽直到所有调用方释放；断网通知要同步清理上层连接状态。
- 证据：[network_repro.log](E:/project/clion/project_system/build/audit-20261101/network_repro.log)。

## 功能和界面缺陷

### A05 · P2：socketpair 返回两个相同的文件描述符

- 位置：[linux_socket.c:281](E:/project/clion/project_system/first/kernel/core/linux_socket.c:281)。
- 连续两次查找空闲 fd 时没有先预留第一个位置，因此复现返回 `[0, 0]`。第二个端点覆盖第一个，写入后另一端读取返回 `-11`，进程间通信失败。
- 修复方向：分配第一个 fd 后立即占位，第二个失败时完整回滚两个端点。
- 证据：`network_repro.log` 的 `socketpair` 行。空表复现使用 fd 0；实际编号取决于进程已有文件。

### A06 · P2：epoll 系统调用编号接错，正常 Linux 程序无法调用

- 位置：[linux_socket.c:62](E:/project/clion/project_system/first/kernel/core/linux_socket.c:62)、[linux_socket.c:329](E:/project/clion/project_system/first/kernel/core/linux_socket.c:329)。
- x86-64 Linux 的 `epoll_wait`、`epoll_ctl` 编号分别是 232、233；当前分发器漏掉它们，将控制操作放到了 293。编号依据：[Linux 官方源码中的系统调用表](https://raw.githubusercontent.com/torvalds/linux/master/arch/x86/entry/syscalls/syscall_64.tbl)。
- 实测：`epoll_create1` 成功，但按 232/233 调用等待和注册均返回 `-38`，现有的底层 epoll 逻辑没有被正常调用。
- 修复方向：按目标 ABI 校正分发编号和参数，增加从实际系统调用入口开始的集成测试。
- 证据：`network_repro.log` 的 `epoll` 行。

### A07 · P2：关闭动画后，用标题栏最小化会让键盘焦点停在隐藏窗口

- 位置：[wm.c:1094](E:/project/clion/project_system/first/user/wm.c:1094)。
- 触发：关闭界面动画，打开文件管理器和设置，再点击设置标题栏的最小化按钮。
- QEMU 实测：设置已最小化，文件管理器仍可见，但焦点仍是设置（编号 3）。键盘分发会跳过最小化窗口，导致可见窗口收不到正常输入，直到用户重新点击窗口。
- 原因：无动画分支只设置 `minimized`，没有像 Dock 最小化路径一样转移焦点。
- 修复方向：标题栏和 Dock 复用同一最小化收尾逻辑，覆盖动画关闭、动画创建失败两种情况。
- 证据：[UI 状态记录](E:/project/clion/project_system/build/audit-20261101/ui/results.json)。

### A08 · P2：事件队列满时，最后一次窗口缩放通知会永久丢失

- 位置：[sysgui.c:129](E:/project/clion/project_system/first/user/sysgui.c:129)、[wm.c:1515](E:/project/clion/project_system/first/user/wm.c:1515)。
- 触发：客户端暂时没有处理输入，队列积满 255 个按键事件，此时改变窗口大小。
- 实测：缩放通知被直接丢弃；按键全部取出后仍没有缩放事件，客户端表面保持旧尺寸。窗口管理器已经记录新尺寸，后续循环不会重发相同通知。
- 影响：例如终端等待网络响应期间输入积压，再最大化或拖动缩放，内容可能保持旧的排版和尺寸。
- 修复方向：单独保存待处理的最新尺寸，或通知入队成功后才更新窗口管理器记录，并提供失败重试。
- 证据：[repro_terminal_gui.log](E:/project/clion/project_system/build/audit-20261101/repro_terminal_gui.log)。

### A09 · P2：用户态终端 cat 静默截断文件和长行

- 位置：[terminal.c:136](E:/project/clion/project_system/first/userland/terminal.c:136)、[terminal.c:159](E:/project/clion/project_system/first/userland/terminal.c:159)。
- 实测：3072 字节文件只读取前 2048 字节；300 字节的单行只保留前 255 字节，没有提示内容被截断。RAMFS 支持 4096 字节文件，因此并非文件系统容量限制。
- 修复方向：循环读取到文件末尾，长行按显示宽度分段输出；读取错误和明确的显示限制应反馈给用户。
- 证据：`repro_terminal_gui.log` 的 `terminal cat` 行。

### A10 · P2：桌面右键菜单静止时仍不断整屏刷新

- 位置：[wm.c:1522](E:/project/clion/project_system/first/user/wm.c:1522)，其后的结构变化判断再次将 `g_ctx_open` 作为整屏刷新的条件。
- QEMU 实测：鼠标不动、没有输入时，桌面从空闲约 1 帧/秒变为菜单打开时约 10 帧/秒。源码确认每轮将整个屏幕标脏；这不是实际内容更新。
- 影响：右键菜单保持打开时持续增加合成工作，削弱前一轮局部重绘优化。此处证明多余刷新，没有宣称导致所有闪烁或测得固定 CPU 占用。
- 修复方向：只在菜单打开、关闭、移动或选中项变化时清理旧区域并重画菜单。
- 证据：`ui/results.json` 的 `idle_fps`、`menu_fps`。

## 测试结果和边界

- 执行现有 unittest 全部登记的 **763 项**：**760 通过、2 失败、1 跳过**，耗时约 464 秒。日志：[full-tests.log](E:/project/clion/project_system/build/audit-20261101/full-tests.log)。
- 两项失败均在 `test_linux_ld.py`，原因是测试适配层缺少 `linux_blob_open`、`linux_elf_parse` 等链接依赖；未运行到目标断言。在隔离脚本中补上这些依赖后两项均通过，原测试文件未修改。记录：[ld-fixture-recheck.log](E:/project/clion/project_system/build/audit-20261101/ld-fixture-recheck.log)。
- 一项物理内存帧测试按其既有条件跳过：宿主没有所需低地址物理内存映射。上述线程生命周期复现仅使用宿主安全的堆和页表节点，并未执行该跳过路径。
- 另外执行 `test_app_close.py` 中 unittest 不会发现的 5 个函数式检查，全部通过。
- 上述 10 项产品缺陷通过新增的定向复现或 QEMU 状态采样发现，不是把测试适配层链接失败当作产品故障。
- 本轮没有重新验证所有硬件、UEFI、Linux/macOS 宿主构建或长期负载；发现列表不是项目不存在其他 BUG 的保证。

建议顺序：先修 A01/A02 防止数据损坏，再修 A03/A04 资源生命周期，之后处理界面和 Linux ABI 问题，并将对应复现转为正式回归测试。
