# Linux 用户态兼容资产检查（2026-11-15）

本轮保留 FSOS 自研内核。离线解析真实 OpenSSH ELF，补充可重复的资产检查工具，并修复随机源。**这不表示 OpenSSH 已完成连接或原版 VS Code 已经运行。**

## 已取得和验证的资产

Debian 官方 `openssh-client_9.2p1-2+deb12u10_amd64.deb` 保存在 `build/linux-runtime-assets/`，大小 993532 字节；未在 Windows 安装或执行。包 SHA256 已匹配 [Debian 官方下载页](https://packages.debian.org/bookworm/amd64/openssh-client/download)：

```text
42c250b8b9110382488c53c066a960bc564ddac2cb9e449f47b6cdbb5fc1cb60
```

下载地址和验证结果记录在同目录 `sources.json`。这是固定版本的兼容探针，不承诺它在未来仍是推荐版本。实际 `usr/bin/ssh` 为 1129504 字节的 x86-64 ET_DYN，SHA256 为 `04f2ff5f506a3f332e7adeb1478a4c551ae74acdd328e6fb5c2495664d4064e6`。

离线解析确认它需要：

- ELF 解释器 `/lib64/ld-linux-x86-64.so.2`。
- `libselinux.so.1`、`libgssapi_krb5.so.2`、`libcrypto.so.3`、`libz.so.1`、`libc.so.6`，以及这些库各自的递归依赖。
- `GLIBC_2.36` 等符号版本；重定位类型包括 `R_X86_64_COPY`。

以上来自下载包的实际 ELF 内容，不是把包管理器依赖直接当作单个程序的链接依赖。完整 JSON 为 `build/linux-runtime-assets/ssh-elf.json`。其他发行版/不同构建选项的 OpenSSH 会有不同依赖。[OpenSSH 官方构建说明](https://github.com/openssh/openssh-portable/blob/master/INSTALL)列明 C 标准库及可选加密、压缩、FIDO 等库；不能用减少算法或禁用校验来假装兼容完整客户端。

## 离线检查工具

在仓库根目录执行：

```powershell
python -B first/tools/inspect_linux_elf.py build/linux-runtime-assets/openssh-client_9.2p1-2+deb12u10_amd64.deb --member usr/bin/ssh --output build/linux-runtime-assets/ssh-elf.json
python -B first/tools/inspect_linux_elf.py first/tools/vendor/busybox.x86_64
```

工具仅解析文件，不调用 `ldd`、不执行 ELF、不将归档解压到文件系统。支持无 section header 的 ELF、`PT_INTERP`、`DT_NEEDED`、RPATH/RUNPATH、符号版本需求、TLS 大小、重定位类型及 SHA256。对截断头部、越界地址、未终止字符串/动态表报错。

提供 `--sysroot <本地根目录>` 可检查默认 Linux 库目录下的递归依赖是否存在；`--library-dir /opt/example/lib` 可追加明确的来宾路径。存在缺失时退出码为 1，格式/读取失败为 2。该检查不模拟 glibc 的完整搜索规则，不解析 `ld.so.cache`、RPATH/RUNPATH 继承或 `dlopen`，也不检查所需符号版本是否由目标库提供；因此“没有缺失文件”仍不是运行兼容证明。

## 真实运行仍需补齐

OpenSSH 首先需要真实库及解释器打包、动态链接和符号版本处理，然后验证 `ssh -V`、配置解析、DNS/TCP、密钥交换、主机密钥校验、身份认证、PTY/交互输入和退出清理。当前 `assets/chrome/manifest.json` 中库文件仍为 size=0 占位，不能当成已安装用户态。静态链接 OpenSSH 可以减少部署库数，但不能替代系统调用、文件权限、随机源和网络语义的实现。

原版 VS Code 的[官方系统要求](https://code.visualstudio.com/docs/supporting/requirements)包括 glibc 2.28、GLIBCXX 3.4.25 及更高版本。其[官方 Debian 依赖表](https://github.com/microsoft/vscode/blob/main/build/linux/debian/dep-lists.ts)还涉及 GTK、NSS、D-Bus、字体/文本布局、音频、X11/XCB 及图形扩展库。此轮未下载 Electron 整包。

FSOS 已有 X11 子集，但 `x11_server.c` 中 `QueryExtension`、`GetWindowAttributes`、`GetAtomName` 等请求仍进入未实现分支。像素呈现接口和能力位不能证明 Electron 可运行。后续必须以官方 VS Code 二进制的实际启动、窗口、文件读写、终端和输入行为逐项验收，不能用状态页代替原版应用。

## 随机源修复及验证

原先固定种子 xorshift 已从 `/dev/random`、`/dev/urandom` 和 `getrandom` 路径移除。现在先检查 CPUID，再读取 RDRAND/RDSEED 的 64 位结果；重试有界，缺乏硬件源返回 `ENOSYS`，暂时无法取得数据返回 `EAGAIN` 或已取得的短读长度。旧 seed API 不再改变输出。实现依据 [Intel DRNG 指南](https://www.intel.com/content/www/us/en/developer/articles/guide/intel-digital-random-number-generator-drng-software-implementation-guide.html)的特性位和进位标志约定。

这一步仍依赖平台正确提供硬件随机源，并没有实现 Linux 的完整熵池及阻塞等待语义。VMware/QEMU 若不暴露对应 CPU 能力，会明确失败，不会回退可预测随机。

25 项针对性测试通过：7 项离线 ELF/归档/路径边界测试，12 项随机源及设备测试，6 项 VFS/虚拟文件系统集成测试。随机测试注入硬件结果，验证成功、失败、短读和边界，不以随机分布统计代替安全性证明。未注入测试接口的生产 `devfs.c` 也已用 GCC 编译通过。
