# 网络与蓝牙：使用范围和验收

FSOS 的有线网络由内核中的原生 PCI 网卡驱动收发数据，VMware 与物理机共用 IPv4 协议栈。VMware 的 NAT 使用宿主机现有网络；物理机启动 FSOS 后，则需要 FSOS 自己支持的网卡。宿主机能连 Wi-Fi，不表示这块 Wi-Fi 已有 FSOS 驱动。

## 支持范围

| 环境或设备 | 当前能力 | 验收边界 |
| --- | --- | --- |
| VMware，虚拟网卡设为 `e1000` | 原生以太网、DHCP、DNS、Ping、HTTP | 推荐的 VMware 测试配置；NAT 下宿主机可通过 Wi-Fi 或网线联网 |
| QEMU `e1000` / `e1000e` | 同一原生驱动与协议栈 | 用模拟设备验证寄存器收发与协议；不替代真机验收 |
| Intel PCI/PCIe 有线网卡，厂商 `8086`，设备 `100E`、`100F`、`10D3`、`1010`、`1004` | 驱动可识别并尝试初始化；成功后使用同一网络设置 | 实物型号、PHY、固件、启动方式仍需逐机验证，本轮没有进行裸机实测 |
| Realtek 8822CE，`10EC:C822` | 无原生无线驱动 | 已有无线设置和驱动接口，不能据此宣称能扫描或连接真实 Wi-Fi |
| 其他 Intel 型号、Realtek 有线、USB 网卡、VMXNET3 | 未提供对应驱动 | 显示无受支持适配器；不使用模拟联网结果替代 |
| 原生 COM2 HCI H4 蓝牙控制器 | 异步探测、经典蓝牙设备查询 | 需真实 H4 接口；未提供 USB 控制器或蓝牙音频/HID 配置栈 |
| Windows 宿主机蓝牙桥接 | 可选：通过 COM2 转发宿主机的经典蓝牙扫描和配对请求 | 依赖 Windows 驱动；不能在脱离 Windows 的裸机 FSOS 上使用 |
| Realtek USB 蓝牙，`0BDA:C123` | 原生 USB 路径未实现 | Windows 桥接与原生驱动属于不同能力 |

网络驱动当前使用低于 4 GiB 的 MMIO 窗口及恒等映射 DMA，尚未实现 IOMMU 配置、PCI 热插拔、电源休眠恢复、多网卡路由或链路聚合。启用网卡后，真实链路状态由硬件读取；失败初始化不注册可用网卡，也不生成虚假 MAC 地址。

## VMware 测试

在项目根目录生成独立的 BIOS 测试虚拟机：

```powershell
python -B first/tools/fsos.py build
python -B first/tools/connectivity_vm.py prepare --out build/network-test-vmware
```

在 VMware 中打开 `build/network-test-vmware/FSOS-connectivity.vmx`。这个配置使用 IDE 磁盘、`e1000` 网卡和 NAT，并在开机时连接网络。`prepare` 默认拒绝覆盖已有测试盘；下一次生成可选择新的输出目录，保留虚拟机内的数据。不要使用旧 VMDK 验收新内核。

已有 VMware 配置需要确认以下项目，修改前先关闭对应虚拟机：

```text
ethernet0.present = "TRUE"
ethernet0.virtualDev = "e1000"
ethernet0.connectionType = "nat"
ethernet0.startConnected = "TRUE"
```

开机后进入“设置 → 网络”，观察适配器、链路、IPv4、网关和 DNS。终端可使用：

```text
ifconfig
dhcp
ping <设置中显示的网关地址>
wget http://<可达的局域网服务器>/test.txt
ifconfig down
ifconfig up
```

DHCP 是异步操作，发起请求后稍后再次查看 `ifconfig`。`ping` 每次发送一个请求；`wget` 只显示不超过 4096 字节的 HTTP 正文，不写入磁盘，也不支持 HTTPS。当前终端每条输入最多 127 个字符。取得 IP 地址表示地址分配成功；是否能访问某个网站，还取决于路由、DNS、服务端和受支持协议。`vmware-serial.log` 可查看启动时的 DHCP 与网关 Ping 结果。

物理机部署使用同一系统镜像及网络设置，前提是整机启动、磁盘、显示、输入和受支持 Intel 有线网卡均可用。把网线连接至提供 DHCP 的路由器或交换网络，再按上面的步骤验证。仅拥有上述 Realtek 无线网卡的机器，目前不能通过它在裸机 FSOS 中联网。

## 网络状态与长期运行

- 网络关闭立即清除租用地址、ARP、DNS 缓存和活动连接，并停止协议收发；重新启用后申请 DHCP。
- 网线断开会清理旧地址和连接；恢复链路后自动重新申请。DHCP 初次请求失败后每隔 10 秒重新尝试，不需要反复开关网络。
- DHCP 根据服务器给出的租期执行 T1 单播续租、T2 广播重绑定。租期到期仍未续上，停止使用旧地址并重新申请。服务器没有提供 T1/T2 时按租期计算；没有租期选项时仅保守保留一小时。无限租期单独处理，毫秒计时器回绕不会提前丢失长租期。
- 有线和未来无线驱动之间切换时，刷新适配器名称、MAC、地址与连接，避免把上一条链路的配置继续发送到新网卡。
- `net_set_ip` 提供静态地址接口，静态地址可跨断线/重连和网络开关保留在当前会话中；尚未提供面向用户的静态地址编辑与跨重启保存界面。
- DHCP 回复的事务、客户端 MAC、服务器、选项长度经过检查；只有有效 ACK 能修改 DNS 等配置。无驱动、超时或响应损坏均返回真实失败。

DHCP 状态行为依据 [RFC 2131](https://www.rfc-editor.org/rfc/rfc2131)；e1000 初始化依据 [Intel 8254x 软件开发手册](https://www.intel.com/content/dam/doc/manual/pci-pci-x-family-gbe-controllers-software-dev-manual.pdf)。驱动使用硬件计时等待复位、检查 DMA 描述符所有权及对齐、读取真实链路和 MAC，并对 MMIO 使用不可缓存映射。

## 协议限制

已实现 IPv4、ARP、ICMP Echo、UDP/DHCP、DNS A 查询和基础主动 TCP/HTTP。HTTP 支持固定长度、分块和连接关闭定界的响应，下载过程共享 20 秒响应截止，慢速分块不会无限延长请求；同类 DNS、Ping、下载操作并发时返回忙/失败，避免互相覆盖等待中的结果。

TCP 接收缓冲排空后会通告窗口更新，也能跳过已收到的重传前缀。但当前 TCP 仍是基础实现，尚无完整发送重传、拥塞控制、监听服务、IPv6 传输、IP 分片重组、TLS/HTTPS 或 VPN。不能把普通 HTTP 的测试通过等同于所有现代网站可用。浏览器和下载接口在网络失败时返回失败，不填充模拟网页。

无线设置只调用实际驱动提供的能力。缺少扫描/连接回调或驱动拒绝请求时明确失败；连接等待最多 30 秒，关闭或取消后的迟到回复不会重新标记为已连接。无线密码不写入日志或磁盘。

## 可选 Windows 蓝牙桥接

```powershell
python -B first/tools/connectivity_vm.py prepare --out build/network-bt-test --bluetooth-windows
python -B first/tools/connectivity_vm.py serve-bluetooth
```

桥接启动后打开对应 VMX，在 FSOS 蓝牙设置中主动搜索、选择设备并配对；需要确认时使用 Windows 原生配对窗口。不会自动扫描附近设备或自动确认配对。蓝牙关闭表示软件会话关闭，不承诺切断宿主机射频电源；配对成功也不等于已经建立音频、键盘或数据连接。

## 本轮验证

最终整套回归运行 648 项，647 项通过、1 项按环境条件跳过，构建成功；日志见 `build/dock-network-final-tests.log` 和 `build/dock-network-final-build.log`。

2026-10-11，网络协议/驱动专项 12 项、无线状态专项 4 项、DNS 专项 44 项通过。这些测试直接编译生产 C 代码，并用可控帧和时钟覆盖：

- DHCP 续租、重绑定、过期、时钟回绕、无服务器重试、链路切换与静态地址恢复。
- 错误 MAC/事务/服务器、截断协议包、无效 DHCP 选项、配置污染防护。
- DNS/Ping 并发拒绝、真实分段 HTTP、容量边界、慢速分块超时。
- TCP 零窗口恢复、部分重叠重传；e1000 忙 DMA 槽、错误接收帧、真实链路读取、MAC/EEPROM、复位定时与非法 MMIO。

最终构建镜像已完成以下 QEMU 集成验证：

- `verify_network_devices.py`：`e1000`、`e1000-82545em`、`e1000e` 均能获取 DHCP 地址并 Ping 网关；无网卡时明确显示不可用。
- `verify_connectivity.py`：设置关闭/开启网络、用户态终端查看真实地址和 Ping、从本地服务器收到完整 HTTP 正文、断线清空地址并在重连后恢复 HTTP。窗口提交后立即触发重绘，结果无需再按一次键才显示。
- 蓝牙集成部分使用明确标注的测试控制器验证搜索/配对交互，没有扫描或配对真实附近设备。

日志分别位于 `build/network-devices-runtime.log`、`build/connectivity-runtime.log`，截图位于 `build/connectivity-runtime/`。最终 VMware 测试包位于 `build/dock-network-vmware/FSOS-connectivity.vmx`，VMDK 已与源镜像逐内容比较一致。自动化结果不代表已完成真实物理网卡或 VMware 应用内验收。
