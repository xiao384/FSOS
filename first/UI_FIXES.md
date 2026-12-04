# UI 与 Dock 修复记录

验证日期：2026-11-01。

## 修复内容

- Dock 右键支持显示、最小化、关闭、固定/移除和左右排序；固定偏好在重启后保留。移除固定不会关闭运行中的窗口。
- 将 Dock 状态推进与绘制分开，修复鼠标静止时没有提示、移开后留下文字或阴影、列表变化后仍命中旧图标、放大图标误抢相邻点击的问题。
- 统一窗口最小化与恢复流程，取消冲突的旧动画；防止正在关闭的用户窗口槽位过早复用，造成新窗口随后被旧动画关闭。
- 图形绘制遵守局部裁剪，按实际变化区域更新屏幕；透明圆角、阴影和模糊背景会清理正确范围，减少闪烁和不必要的整屏刷新。
- 用户态窗口提交稳定的画面快照，修复绘制与窗口刷新交错时出现不完整帧的问题；内容未变化时不触发重绘。
- 终端分别更新内容、输入行和光标，批量处理键盘事件；优化长输入、历史滚动及调整窗口大小后的重排。
- 空闲桌面不再因主动减少刷新而持续报告低帧率并写盘。仅在绘制持续占用采样周期时报告性能警告。
- 修复 BIOS 到内核交接期间过早开放中断的问题；当前 VMware 测试包已正常进入桌面。

## 验证结果

| 验证 | 结果 | 记录 |
| --- | --- | --- |
| Dock 回归 | 126 项通过 | `build/dock-bugfix-tests.log` |
| 图形、终端、输入与窗口回归 | 110 项通过 | `build/ui-regression-20261101.log` |
| B2 系统调用集成 | 修正测试链接依赖后 3 项通过 | `build/b2-regression-20261101.log` |
| 合成器、画面提交、Dock 窗口操作和动画集成 | 51 项通过 | `build/dock-integration-tests-20261101.log` |
| 完整镜像构建 | 通过 | `build/dock-build-20261101.log` |
| QEMU Dock 实际操作 | 640×480、1920×1080 均通过 | `build/dock-runtime-20261101/` |
| QEMU UI 稳定性 | 两种分辨率均通过 | `build/ui-stability-20261101/` |
| VMware 启动及网络冒烟测试 | 进入 GUI、取得 DHCP 地址、网关回应 | `build/dock-fixed-20261101/vmware-serial.log` |

各组测试存在重叠，不将上述数字累加为独立用例数。UI 回归日志包含一次测试链接失败，已在 B2 日志中复测通过。

UI 稳定性测试在普通窗口采样约 10 秒、最大化窗口采样约 5 秒，忽略时钟和输入行的预期变化，其余区域逐像素比较；两种分辨率分别检查 53/29 帧与 33/20 帧，均无意外变化。连续输入 65 个字符并核对回显均通过，测试耗时分别为 1.414 秒和 1.422 秒（包含自动输入与等待，不是单次按键延迟）。另验证了最大化/还原、拖动缩放、历史滚动、最小化/恢复、关闭以及打开设置。

这些结果覆盖所测场景和短时稳定性；尚未完成物理显卡或长时间高负载验收。VMware 验证范围为启动和网络，详细桌面交互由 QEMU 执行。

## 使用新测试包

在 VMware 中打开 `build/dock-fixed-20261101/FSOS-connectivity.vmx`。此目录使用本次构建生成的磁盘；不要用旧虚拟机中的旧磁盘判断新版本效果。移动测试包时保留整个目录。

需要重新验证时，在项目根目录执行：

```powershell
python -B first/tools/fsos.py build
python -B first/tools/verify_dock.py first/output/image.img --output build/dock-runtime-new
python -B first/tools/verify_ui_stability.py first/output/image.img --output build/ui-stability-new
python -B first/tools/connectivity_vm.py prepare --out build/dock-fixed-new
```

验证工具需要 QEMU、Pillow，以及与镜像同次构建的 `first/output/kernel.exe`。QEMU 使用一次性磁盘快照，不修改源镜像。
