# VMware acceptance build

Do not use stale `output/*.vmdk` files as GUI acceptance images.

## 默认产物 = UEFI / 目标 1920×1080（推荐）

在项目根目录执行：

```powershell
python first/tools/fsos.py build
python first/tools/connectivity_vm.py prepare
```

默认 `prepare` 生成 **UEFI（GOP 路径）** 虚拟机，目标分辨率 **1920×1080**：

- VMX 声明 `firmware = "efi"`、`svga.vramSize = 33554432`、`svga.maxWidth = 1920`、`svga.maxHeight = 1080`、`svga.autodetect = "FALSE"`
- 打开 `build/connectivity-vmware/FSOS-connectivity.vmx`
- 打包后自动运行显示自检，摘要行应为：
  `[connectivity] firmware=efi display=GOP target=1920x1080 vram=33554432 check=PASS`
- 启动后串口应包含 `[gfx] activating GOP native path 1920x1080` 与
  `[disp] path=GOP ... act=1920x1080 ...`

UEFI 产物缺失时 `prepare` 会自动执行 `python first/tools/fsos.py pack --uefi --vmdk`；
不希望自动打包时加 `--no-auto-pack`（此时缺产物退出码 4，且不产出 VMX）。

### BIOS 兼容路径

```powershell
python first/tools/connectivity_vm.py prepare --firmware bios
```

BIOS 走 VBE 路径，分辨率上限由固件提供的 VBE 模式列表决定，**不承诺 1920×1080**。
仅在需要对照 BIOS 行为，或目标固件不支持 UEFI 时使用；其余网络/蓝牙步骤与默认路径相同。

## 2026-11-01 Dock / UI 修复测试包

本次已构建并验证的虚拟机为 `build/dock-fixed-20261101/FSOS-connectivity.vmx`（路径相对项目根目录）。请在 VMware 中打开这个文件；移动时保留整个目录。测试机已停止，可以直接启动。

该包已在 VMware 中正常进入桌面、取得 DHCP 地址并收到网关回应；Dock 菜单、固定排序、重启保留、残影清理，以及终端输入和窗口操作已在 QEMU 的 640×480、1920×1080 下通过测试。详细结果见 `first/UI_FIXES.md`。

## 网络功能测试（推荐独立测试目录）

在项目根目录执行，先构建，再从新镜像生成独立 VMware 测试磁盘：

```powershell
python first/tools/fsos.py build
python first/tools/connectivity_vm.py prepare
```

打开 `build/connectivity-vmware/FSOS-connectivity.vmx`。这个配置默认使用 **UEFI、IDE 磁盘、e1000 网卡、NAT、1 GiB 内存**；磁盘和日志使用相对路径，可以整体移动目录。需要 BIOS 对照时显式加 `--firmware bios`（见上文“BIOS 兼容路径”）。

已有测试磁盘默认保留。重新测试新版本时，优先用新的目录：

```powershell
python first/tools/connectivity_vm.py prepare --out build/connectivity-vmware-new
```

只有确实不需要旧测试机中保存的文件时，关机后使用 `--replace`。工具会拒绝锁定中的虚拟机，以及存在快照磁盘、快照内存或挂起状态的目录。不要在虚拟机运行或挂起时替换磁盘。

### VMware 中的网络设置

保留 `ethernet0.virtualDev = "e1000"`，勾选“已连接”和“启动时连接”，先使用 NAT。FSOS 驱动当前针对 Intel e1000；切换成 VMXNET3 不会自动获得驱动支持。宿主机可以通过 Wi-Fi 上网，但客户机看到的仍是以太网适配器。

进入 FSOS 后打开“设置 → 网络”，检查网卡、链路、IPv4、网关和 DNS。已获得地址只表示完成地址配置；需要进一步测试网关和目标服务器才能确认通信。可关闭后重新打开网络，或重新申请 DHCP，观察真实状态是否更新。

原生终端支持以下命令：

```text
ifconfig
ifconfig down
ifconfig up
dhcp
dns example.com
ping <ifconfig 显示的网关地址>
wget http://<可达服务器地址>:<端口>/<路径>
```

`dhcp` 发起异步申请，稍后用 `ifconfig` 查看地址。`ping` 每次发送一个 ICMP 请求，可以使用 IPv4 或主机名。`wget` 显示不超过 4096 字节的 HTTP 正文，不写入磁盘；当前不支持 HTTPS。没有驱动、未接网线、未取得地址、超时或不完整响应都会返回错误，不生成演示数据。NAT 网关地址由 VMware 实际配置决定，不要照抄 QEMU 常见的 `10.0.2.2`。

若没有获得地址，检查 VMware 的 NAT/DHCP 服务、网卡是否连接以及 Windows 防火墙是否允许测试服务器。串口启动日志位于同目录的 `vmware-serial.log`。在有 DHCP 的局域网也可选择桥接模式，但必须保留 e1000 设备类型。

### 物理机部署范围

VMware NAT 是测试环境；FSOS 内核的 e1000 驱动直接操作 PCI 网卡，可以用于匹配其受支持设备 ID 的物理网卡。裸机必须有受支持的网卡、网线，以及 DHCP 服务或有效的静态 IPv4 配置。驱动的具体 PCI ID 以 `first/kernel/drivers/net_e1000.c` 为准；虚拟机通过测试不能替代实体网卡的 DMA、PHY、链路及持续收发验收。

**当前没有 Realtek 8822CE（PCI 10EC:C822）的原生 Wi-Fi 驱动，也没有通用 USB 网卡驱动。** Windows 能使用该无线网卡，并不表示直接启动 FSOS 后仍然能使用。实体机部署需使用已支持的 PCI/PCIe 有线网卡，或者继续为目标设备开发驱动。原始镜像的 BIOS/UEFI 引导方式还必须与机器固件配置匹配；本工具只生成 VMware 测试包，不向实体磁盘写入。

### 可选：通过 Windows 使用宿主蓝牙

只有需要 VMware 中的经典蓝牙搜索/配对时，才启用 Windows 桥接：

```powershell
python first/tools/connectivity_vm.py prepare --out build/connectivity-vmware-bt --bluetooth-windows
python first/tools/connectivity_vm.py serve-bluetooth
```

保持第二个命令运行，再启动该目录的虚拟机。COM2 通过本地命名管道连接 Windows 桥接；FSOS 蓝牙页中的搜索需要用户主动发起，配对由 Windows 原生确认界面完成。该方式依赖 Windows 宿主，并不是 FSOS 裸机 USB 蓝牙驱动；也不代表实现了 BLE、音频或 HID 数据协议。普通网络测试不需要启用它。

