# 2026-10-01 构建与运行链路修复

本次修复保留工作区原有的桌面、图标与语言运行入口修改。

## 修改内容

- CMake 使用子项目目录解析源码和链接脚本，支持从仓库根目录配置。
- CMake 默认构建并链接 MicroPython；轻量模式仍由 `FSOS_NO_PYTHON=ON` 控制。
  IDE 产物放在自己的构建目录，避免覆盖镜像对应的正式内核。
- MicroPython 子构建复用正在运行的 Python，不再依赖 Windows `py` 启动器。
- 增量编译记录实际命令，编译选项变化时重新编译。
- 镜像打包修正模块键名，实际写入 CINT.MOD 和 JVM.MOD。
- 串口调试输出设定等待上限，覆盖页表、系统调用、驱动初始化与异常处理等路径。
- 页表映射支持拆分大页，克隆独立页表节点；调度回内核线程时恢复内核 CR3。
- 用户物理页从受内存上限约束的内核堆分配，避免在 256MB 虚拟机中访问 464MB 以上的固定地址。
- 原生 ELF 加载检查程序头、段边界及入口，并为代码分配物理页；每个新进程分配独立栈。
- Linux ELF 在新页表内映射段和栈，修正非页对齐段的复制和初始栈对齐。
- 修正系统调用入口的栈对齐与第 4～6 个参数传递，并区分 Windows/System V 调用约定。
- ATA 驱动等待真正就绪及每次传输完成，修正 LBA48 能力位；端口批量读写声明内存副作用。
- 恢复原生和 Linux 演示进程自检；关闭窗口时保留接收按键的窗口编号，避免回调移动焦点后关闭错误窗口。
- C/C++、Java 界面名称明确为子集解释器；CI 显式安装 pytest。

## 复现命令

最终验证：正式镜像构建、CMake 默认含 Python 构建均通过；轻量 CMake 构建也已验证。
256MB 与 1024MB QEMU BIOS 用户程序测试通过，禁用串口的 256MB 虚拟机成功进入桌面。
运行日志和无串口桌面截图位于仓库根目录 `build/repair-runtime-*.log`、`build/repair-no-serial.png`。

在仓库根目录执行完整构建及用户程序验证：

```powershell
python first/tools/fsos.py checkenv
python first/tools/fsos.py build
python first/tools/verify_runtime.py first/output/image.img --memory 256
python first/tools/verify_runtime.py first/output/image.img --memory 1024
```

运行验证使用 QEMU 临时快照，不修改生成的磁盘镜像。验证要求同时出现启动、原生 ELF、
子进程等待完成及 Linux ELF 输出，并继续运行 3 秒，期间不得出现内核异常。

```powershell
cmake -S . -B build/repair-cmake -G "MinGW Makefiles"
cmake --build build/repair-cmake -j 4
python -m pytest first/tools/tests -q
```

当前本地环境没有 pytest；验证时使用 unittest 执行 103 个测试，另将现有 5 个无参数函数式测试
包装成 FunctionTestCase 执行，共 108 项通过。新增测试实际编译并运行 ATA、串口和 ELF 校验的 C 代码，
另检查镜像模块所在扇区的实际内容及编译选项变化的缓存失效行为。

## 边界

- 本次验证针对 Windows/MinGW 与 QEMU BIOS 引导。尚未验证实体硬件、VMware、UEFI、Linux/macOS 宿主构建。
- 用户程序演示流程恢复不代表完整进程安全隔离。已补齐退出栈/页表回收、共享物理页引用计数和 PID 槽复用；系统调用用户指针检查、完整地址空间隔离、Linux 动态链接兼容仍需后续工作。
- 按用户明确要求保留原有密码存储格式，不引入密码哈希；这是产品选择，不列为待修复项。继续通过访问边界、资源管理和写盘校验落实“安全性与自由并存”。
- C/C++ 和 Java 为自制子集解释器，不提供完整语言标准或 Java SE 兼容性。
