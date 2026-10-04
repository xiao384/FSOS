# FSOS GUI 架构现状分析

> Phase 1 产出文档。基于 `first/user/` 62 个 C/H 文件实际扫描 + 8 份既有规格文档交叉比对。

## 1. 已交付模块清单

| 模块 | 文件 | 行数(估) | 职责 | 匹配度 |
|------|------|---------|------|--------|
| **Theme API** | theme_api.h, theme.c, theme.h | ~600 | 21 颜色令牌 + 17 度量令牌 + 4 圆角 + 6 间距 + 3 阴影 + 4 动画时长 | 75%（缺 blur_level_t/浅色主题/FSOS Identity） |
| **Font/Text** | cjk.c, cjk.h, cjk_font.h | ~1100+1.7M | UTF-8 中文渲染 + 16×16 点阵 + 文本测量 | 90%（缺 font_measure_text/font_get_glyph_metrics API 封装） |
| **Window Manager** | window.c, window.h, wm.c, wm.h | ~1600 | 窗口绘制/命中/约束/最大化/动画/焦点/Z-order | 85%（缺 Window Snap/Fullscreen/工作区计算） |
| **Compositor** | compositor.c, compositor.h | ~400 | 脏区跟踪 + 局部重绘 + 帧率 | 80%（缺 Surface Cache/模糊分级） |
| **Desktop Shell** | shell.c, shell.h | ~500 | 壁纸/桌面图标/顶栏/右键菜单/帮助覆盖 | 85%（缺拖拽/键盘导航/Auto Arrange） |
| **Dock/Taskbar** | taskbar.c, taskbar.h | ~300 | macOS 风格 Dock（居中悬浮+放大+阴影） | 95%（已改造完成） |
| **Launcher/StartMenu** | startmenu.c, startmenu.h | ~500 | 开始菜单（展开/收起/应用列表） | 50%（需扩展为 Spotlight+Launchpad+Start 混合） |
| **Animation** | animation.c, animation.h | ~200 | 动画创建/取消/进度查询 | 85%（缺 animations_enabled/reduced_motion 开关） |
| **Control** | control.c, control.h | ~700 | GUI 控件系统（Button/Label/TextBox 等） | 75%（缺 Slider/TreeView/ProgressBar/Tooltip） |
| **Input/Event** | event_queue.c, event_queue.h | ~400 | 事件队列 | 80%（缺统一 GUI_EVENT_* 枚举/Command Key Mapping） |
| **Icon** | icon.c, icon.h | ~1400 | 统一图标渲染器（kind 0..18） | 95%（已改造完成） |
| **Sidebar** | sidebar.c, sidebar.h | ~1200 | 控制中心侧边栏 | 90% |
| **Apps** | app.c, devstudio.c, editor.c, filemgr.c, terminal.c, taskmgr.c, disktool.c, installer.c, lang.c, module.c | ~5000+ | 10 个应用 | 70%（需统一控件/Theme 复用） |
| **GUI Framework** | gui.c, gui.h | ~500 | GUI 入口/初始化 | 85% |
| **Safe Callback** | safe_callback.c, safe_callback.h | ~100 | 回调异常隔离 | 100% |
| **其他** | pinyin.c, vm.c, vscode.c, aurora_wallpaper*.h, desktop.h, mod_abi.h | — | 输入法/VM/VSCode/壁纸数据/桌面兼容 | N/A |

## 2. 缺口模块清单

| 缺口模块 | 对应 Phase | 优先级 |
|----------|-----------|--------|
| blur_level_t 模糊分级 | Phase 2 | 高 |
| 浅色主题色板 | Phase 2 | 中 |
| FSOS Identity 令牌 | Phase 2 | 中 |
| font_measure_text/font_draw_text API | Phase 3 | 高 |
| Glyph Cache | Phase 3 | 中 |
| Window Snap（左/右半屏/Quarter） | Phase 4 | 中 |
| work_area_rect 工作区计算 | Phase 4 | 高 |
| Surface Cache | Phase 5 | 低 |
| Launcher 混合形态（Spotlight+Launchpad） | Phase 8 | 中 |
| animations_enabled/reduced_motion | Phase 9 | 中 |
| Slider/TreeView/ProgressBar/Tooltip 控件 | Phase 10 | 中 |
| File Manager Sidebar/Icon View/List View | Phase 11 | 中 |
| Editor 多 Tab | Phase 12 | 低 |
| Settings 页面（macOS 风格） | Phase 14 | 低 |
| Platform Abstraction Layer | Phase 15 | 中 |
| Path API / Platform API | Phase 15-16 | 中 |
| Installer/Updater/Uninstaller | Phase 17 | 低 |

## 3. 17 Phase 映射表

| Phase | 内容 | 前置依赖 | 可验证产出 |
|-------|------|---------|-----------|
| 1 | 架构分析 | 无 | 本文档 |
| 2 | Theme + Design Tokens | P1 | blur_level_t + 浅色主题 + FSOS Identity |
| 3 | Font / Text | P2 | font_measure_text + Glyph Cache |
| 4 | Window Manager + Snap | P2 | win_snap + work_area_rect |
| 5 | Compositor + Surface Cache | P4 | surface_cache + 模糊分级集成 |
| 6 | Desktop Shell | P4,P5 | 拖拽 + 键盘导航 + Auto Arrange |
| 7 | Dock / Taskbar | P6 | 已 95% 完成，微调即可 |
| 8 | Launcher / Search | P6,P7 | Spotlight+Launchpad+Start 混合 |
| 9 | Animation | P2 | animations_enabled + reduced_motion |
| 10 | Controls | P2,P9 | Slider/TreeView/ProgressBar/Tooltip |
| 11 | File Manager | P10 | Sidebar + Icon View + List View |
| 12 | Editor | P10 | 多 Tab + Modified Indicator |
| 13 | Terminal | P10 | 统一控件适配 |
| 14 | DevStudio/TaskMgr/Settings | P10 | Settings 页面 |
| 15 | Platform Abstraction Layer | P10 | platform/ 目录 + Path/Platform API |
| 16 | Host Compatibility | P15 | Windows/macOS/Linux 宿主桥接 |
| 17 | Installer/Updater/Uninstaller | P16 | 跨平台安装/更新/卸载 |

## 4. 既有成果与 macOS 主方向冲突点

| 既有成果 | macOS 方向 | 冲突 | 适配策略 |
|---------|-----------|------|---------|
| Dock（taskbar.c） | macOS Dock | ✅ 无冲突 | 已改造为居中悬浮+放大+阴影 |
| 窗口控件红黄绿 | macOS 左上角 | ✅ 无冲突 | 已改造完成 |
| 顶栏（shell.c） | macOS Menu Bar | ✅ 无冲突 | 已恢复顶栏+时钟 |
| 桌面图标右侧起排 | macOS 右侧 | ✅ 无冲突 | 已改造完成 |
| Start Menu | macOS Spotlight+Launchpad | ⚠️ 需扩展 | Phase 8 扩展为混合形态 |
| 8bpp 调色板 | macOS 真彩 | ⚠️ 降级 | 保留 8bpp 降级路径，LFB 优先真彩 |
| 像素风壁纸 | macOS 抽象壁纸 | ⚠️ 已有 aurora | aurora_wallpaper_full.h 已有高分辨率壁纸 |
| 无 Window Snap | Windows 11 Snap | ❌ 缺失 | Phase 4 新增 win_snap 模块 |
| 无模糊分级 | macOS 半透明 | ❌ 缺失 | Phase 2 新增 blur_level_t |
| 无浅色主题 | macOS 浅色 | ❌ 缺失 | Phase 2 新增浅色色板 |

## 5. 结论

FSOS GUI 基础设施已交付 85%+，macOS 风格改造已完成核心部分（Dock/顶栏/红黄绿/亚克力）。主要缺口在：
1. **基础设施**：模糊分级、浅色主题、Font API 封装、Window Snap
2. **应用层**：Launcher 混合形态、Settings 页面、File Manager 增强
3. **跨平台**：Platform Abstraction Layer、Path/Platform API、Installer

建议按 Phase 2 → Phase 4 → Phase 3 → Phase 8 → Phase 10 顺序推进，每阶段编译+测试+回归。