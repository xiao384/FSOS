# FSOS 应用图标重设计

本轮直接更新原生图标代码，交付 21 种独立设计（22 个兼容编号；0 和 4 均为终端）。桌面、Dock、启动菜单以及旧应用入口共用同一套绘制结果。

## 设计与接入

- 统一圆角底板、低对比渐变、轻微底部阴影、稳定的图标专用配色。
- 文件夹为分层蓝色文件夹；编辑器为纸张与笔，与 C/C++ 代码括号图标分开。
- 终端为命令提示符面板，开发工具为紫色分栏工作区；设置采用三个调节器。
- FSOS 启动器采用原创 F 字形；搜索、锁定、软件、磁盘、文档、用户、时钟等同步更新。
- 深浅主题下图标本身保持相同颜色，避免旧实现将白色图案改成深色而降低辨识度。
- 未选中的桌面名称采用白字与暗色阴影，悬停/选中时跟随所在主题面板的文字色。

## 修改文件

|文件|改动|
|---|---|
|user/icon.c|统一全部原生图标；64 单位设计网格、128×128 固定缓冲、抗锯齿采样；8bpp 最近色降级；旧 builtin 入口改为委托统一渲染器。|
|user/icon.h|追加编辑器、搜索、锁定编号；保留旧编号及公开函数签名。|
|user/wm.c|桌面与启动器编辑器使用独立图标，注销映射锁定图标。|
|user/taskbar.c|开始、搜索也使用统一图标；修正编辑器映射。|
|user/shell.c|改善深色壁纸上的图标名称对比度。|
|tools/tests/test_icon_unified_render.py|更新图标类别数量。|

新增 `tools/tests/test_icon_design.py`、`tools/preview_icons.py`、`tools/verify_icons.py` 与本记录。预览工具编译实际 `icon.c` 并导出像素，总览不是另行绘制的效果图。

## 兼容与边界

- `icon_draw_auto` 仍优先使用用户提供的 ICN1 图标；本次重设计替换内置图标，不覆盖自定义图标文件。
- 不再把小于 24px 的请求强行放大；16/20px 菜单和拥挤 Dock 的图标保持原尺寸。
- 不分配堆内存，使用 64 KiB 静态绘图缓冲；适用于当前串行桌面绘制。新增并行绘制时需为缓冲增加隔离。
- 旧 `ICON_*` 六个编号通过明确映射保留原含义。新增 kind 19/20/21 分别为编辑器/搜索/锁定。
- 图标底色来自专用配色表，主题和强调色改变不影响图标识别；8bpp 使用既有 0–31 色板降级。

## 验证

- 完整镜像构建通过：`build/icon-design-build.log`。
- 136 项单元测试通过：`build/icon-design-tests.log`。新测试覆盖所有编号、无效编号、负坐标、12 种尺寸、LFB/8bpp、主题稳定性、旧入口和局部裁剪。
- QEMU 640×480、1920×1080 启动、桌面/Dock/启动菜单、编辑器启动和主题切换均通过，并验证浅色主题下四个桌面名称含清晰白色文字；最终截图与日志分别位于 `build/icon-runtime-preview/`、`build/icon-runtime.log`。
- 总览：`build/icon-preview/catalog.png`，包含深浅背景下 20/32/48/64px 的实际绘制结果。
- 本轮不改应用功能、密码存储、权限设置；未进行实体硬件或其他宿主系统的性能验收。

复现：

```text
python -B first/tools/fsos.py build
python -B -m unittest discover -s first/tools/tests
python -B first/tools/preview_icons.py
python -B first/tools/verify_icons.py first/output/image.img
```
