# FSOS 代码运行能力与应用图标视觉修复 —— 编码任务规划（Feature: devstudio_icon_fix）

> **需求来源**：`.codeartsdoer/specs/devstudio_icon_fix/spec.md`（能力模块 5.1 代码运行入口与操作、5.2 Python 代码执行与结果呈现、5.3 应用图标视觉统一与美化）
> **设计来源**：`.codeartsdoer/specs/devstudio_icon_fix/design.md`
> **实现原则**：两条链路互不耦合，可并行；运行链不改 `lang_launch → mp_fsos_run_str` 契约，只在入口侧与降级侧加固；图标链收敛为「单一渲染器 + 单一 kind 编号 + 令牌驱动色组」。
> **硬性红线**：`app_t` 回调契约不变、既有快捷键语义不变、`user_verify` 鉴权/密码掩码/会话重置/终端权限语义不变、双显示路径（8bpp/LFB）与分辨率兼容。
> **任务编号**：主任务 `1..12` 顺序递增；子任务 `X.Y`；`- [ ]` 为待完成项。
> **依赖总览**：第 1、2 组为运行链基础设施；第 3、4、5 组依赖第 1、2 组；第 6 组为图标链基础设施；第 7、8、9 组依次依赖第 6 组；第 10 组为全量核对；第 11、12 组在所有实现完成后执行。

---

## 1. 打通交付构建的 Python 运行能力

> 对应需求 5.2.1、5.2.9；DFX 4.5.5。目标：默认交付构建实际具备执行 `.py` 的能力，`mp_available()` 返回 1。

- [ ] 1.1 在 `first/tools/kernel_build.py` 的 `step_micropython()` 中调整默认行为，使不带显式开关的交付构建链接真实运行时（`micropython/ports/fsos/mp_entry.c` 及其产物），仅在显式轻量模式下才编译 `mp_port/mp_stub.c`。
- [ ] 1.2 在 `first/CMakeLists.txt` 中核对/调整 `mp_port/mp_stub.c` 的加入条件，保证默认构建不链接桩实现、含运行时构建不重复链接两者。
- [ ] 1.3 在 `first/tools/fsos.py` 的 `build` 子命令中固化交付构建默认接入运行时的语义；保留一个显式的轻量构建开关（如 `--no-python` / `--stub`）用于受限构建，并在帮助文案中说明差异。
- [ ] 1.4 同步 `first/build-mingw.ps1` 的构建分支，使其与 `fsos.py` 的默认/轻量语义一致，避免两条构建入口行为分叉。
- [ ] 1.5 确认 `first/micropython/ports/fsos/mp_entry.c` 的 `mp_available()` 在交付构建下返回 1，且 `mp_fsos_run_str()` 可正常执行源码；若端口目录缺失，构建脚本需给出可读指引而非静默降级为桩。

## 2. 运行时不可用时的图形化可读降级

> 对应需求 5.2.4、5.2.7、5.2.10；DFX 4.2.1。目标：桩实现不再整屏文本直写、不再阻塞等待，改为经 console 通道回填给图形界面。

- [ ] 2.1 在 `first/mp_port/mp_entry.h` 新增只读接口声明 `const char* mp_unavailable_reason(void);`，并在注释中约定：真实构建返回 `NULL`，调用方不得释放返回值。
- [ ] 2.2 在 `first/mp_port/mp_stub.c` 实现 `mp_unavailable_reason()`，返回可读原因（如「当前构建未启用 Python 运行 / 请使用含运行时的交付构建」）。
- [ ] 2.3 在 `first/mp_port/mp_stub.c` 改造 `mp_fsos_run()`、`mp_fsos_run_str()`、`mp_fsos_run_buffered()`：删除 `vga_clear()`、`vga_draw_text()` 直写与 `kb_wait()` 阻塞，改为经 `console_emit()` 回填提示文本，界面保持可交互（不新增持久化数据）。
- [ ] 2.4 在 `first/micropython/ports/fsos/mp_entry.c` 实现 `mp_unavailable_reason()` 返回 `NULL`，保证真实构建下契约一致、可正常链接。
- [ ] 2.5 在 `first/user/devstudio.c` 的运行结果回填逻辑中接入 `mp_unavailable_reason()`：不可用时经 `console_clear()`/`console_emit()`/`console_drain()` 输出可读原因并保持既有失败语义（`g_run_rc != 0`），不得改变成功路径行为。
- [ ] 2.6 核对 `first/user/terminal.c` 的 `cmd_python()` 与 `mp_available()` 分派路径：不可用构建下终端给出与 DevStudio 一致的可读提示并回退内置 C 终端，不得出现整屏文本或死入口。

## 3. DevStudio 可见可点击的运行入口

> 对应需求 5.1.1、5.1.2、5.1.3、5.1.4、5.1.8。目标：工具栏与列表模式提供可见、可点击、键盘等价的运行控件。

- [ ] 3.1 在 `first/user/devstudio.c` 的工具栏绘制中新增可见「运行」控件（位于状态 chip 左侧的独立区域），列表模式与编辑模式均呈现，参与既有标题栏布局 `title_h`。
- [ ] 3.2 在 `first/user/devstudio.c` 新增工具栏命中测试 `devstudio_toolbar_hit(mx, my)`，并在 `devstudio_on_mouse()` 既有侧栏/代码区分派之前优先判定工具栏，命中即触发运行。
- [ ] 3.3 在 `first/user/devstudio.c` 的列表模式中，为选中文件项提供可点击的运行操作项，点击后沿用既有 `open_file()` 打开并立即发起运行（等价于 `Ctrl+R`）。
- [ ] 3.4 在 `first/user/devstudio.c` 中让键盘 `Ctrl+R`（列表模式 `devstudio.c` 对应分支与编辑模式 `k == 18` 分支）复用同一个运行触发函数，保证鼠标与键盘两入口行为严格等价，且不改变既有按键语义。
- [ ] 3.5 在 `first/user/devstudio.c` 为运行控件绘制可见反馈态（按下/禁用/运行中），禁止仅绘制不响应；鼠标点击区域之外不得产生副作用。

## 4. 运行会话状态机与结果呈现

> 对应需求 5.1.5、5.1.6、5.2.2、5.2.3、5.2.5、5.2.6、5.2.8、5.2.9；DFX 4.1.1、4.1.2、4.2.1、4.2.2。目标：统一 `idle/validating/running/done/failed/unavailable` 六态，对外仍以 `g_run_rc` 与 `g_output_len` 表达结果。

- [ ] 4.1 在 `first/user/devstudio.c` 实现统一运行入口 `devstudio_run_current()`，承载 `VALIDATING → RUNNING → DONE/FAILED/UNAVAILABLE` 状态迁移，作为工具栏点击与 `Ctrl+R` 的唯一实现体。
- [ ] 4.2 在 `first/user/devstudio.c` 实现 `devstudio_run_enabled()` 禁用态判定（无文件 / 类型不支持 / 运行中），并驱动运行控件的禁用视觉与「点击必反馈」行为，禁止静默忽略。
- [ ] 4.3 在 `devstudio_run_current()` 中前置类型校验：无文件时提示「请先新建或选择文件」，类型不支持时提示支持类型清单 `.py / .c / .cpp / .java`，均不进入运行态。
- [ ] 4.4 发起运行前先写「正在运行」状态并请求重绘，再同步调用 `lang_launch()`；保证 500ms 内可见运行中反馈，运行结束立即回填并恢复界面（不引入多线程）。
- [ ] 4.5 运行结果回填：成功且输出为空时呈显式空态提示（区别于失败）；输出多行时完整回填且不残留上次内容；失败时回填可读错误原因。
- [ ] 4.6 列表模式下运行结束后将结果回填至输出区，保证列表与编辑两种模式均有输出承载区（当前输出面板仅在编辑分支绘制）。
- [ ] 4.7 运行中重复发起时串行拒绝并提示「正在运行, 请稍候」，保证状态与输出不错乱。
- [ ] 4.8 加固 Python 侧执行时间预算：在 `first/user/lang.c` 的 `py_run()` 路径对齐 `first/user/module.c` 既有 10 秒预算语义，保证死循环程序可超时退出并恢复桌面（不改变既有成功路径行为）。
- [ ] 4.9 核对 `first/user/terminal.c` 的 `terminal_run()` 对 `.py` 的 `lang_launch()` 调用与 DevStudio 共用同一运行能力与提示语义（5.2.9 终端路径一致）。
- [ ] 4.10 在 `first/user/devstudio.c` 保持 `g_run_rc` 初值与 `0 成功 / 非 0 失败` 语义不变，确保既有工具栏状态 chip 与状态栏判定逻辑（`devstudio.c` 中 `g_run_rc == 0` 相关分支）继续成立。

## 5. 语言入口一键开工引导

> 对应需求 5.1.7。目标：从语言入口进入且文件区为空时，两次操作内得到可运行代码。

- [ ] 5.1 在 `first/user/devstudio.c` 的 `devstudio_open_language()` 中，当 `g_mode == M_LIST` 且文件数为 0 时，在列表区呈现「新建当前语言文件」引导卡，展示目标文件名（沿用 `main.py` / `main.c` / `Main.java` 既有命名）与可运行模板预览。
- [ ] 5.2 在引导卡上提供可点击的「创建并运行」入口：一次点击按 `templ_for()` 既有模板创建文件并直接发起运行，不引入新模板内容、不改变新建文件需用户显式触发的语义。
- [ ] 5.3 保持磁盘已有文件时 `devstudio_open_language()` 的既有列表语义不变（仅空列表时展示引导卡）。

## 6. 统一图标模板与色组令牌

> 对应需求 5.3.1、5.3.5、5.3.6、6.4；DFX 4.1.3、4.1.4、4.4.1。目标：模板与底色收敛为单一来源，全部令牌化、零动态分配。

- [ ] 6.1 在 `first/user/icon.h` 新增 `icon_template_t` 结构（`grid` / `radius` / `content_min` / `content_max`）与 `const icon_template_t* icon_template_get(void);` 声明，取值派生自 `first/user/theme.h` 的 `ICN_GRID` / `ICN_RADIUS` / `ICN_CONTENT_PCT_MIN/MAX`。
- [ ] 6.2 在 `first/user/icon.h` 新增 `icon_color_t`（`index` + `r/g/b`）与接口 `icon_color_t icon_palette_bg(int kind);`，作为图标底色的**单一来源**，取代 `first/user/wm.c` 中 `icon_bg_for_kind()` + `icon_rgb_for_kind()` 双份 kind 映射。
- [ ] 6.3 在 `first/user/icon.c` 实现统一图标色组表：按 kind 分类给出 8bpp 索引（必须落在已登记的 `0..165` 区间）与真彩三元组，色相协调、饱和度克制，禁止图标专用硬编码色散落。
- [ ] 6.4 使 `icon_palette_bg()` 随主题派生（主题切换后重新取色），满足 5.3.6「切换主题模式图标颜色协调变化」；色组为只读常驻、不随图标数量增长。
- [ ] 6.5 在 `first/user/theme.h` / `first/user/theme_api.h` 补充或对齐图标色组相关令牌定义，使模板圆角改为按 `size` 与 `ICN_GRID` 推导（下限 2px），替代 `wm.c` 现有 `size/5` 硬编码比例。

## 7. 统一图标渲染器与图形语义表

> 对应需求 5.3.2、5.3.3、5.3.4、5.3.8、5.3.9、5.3.11；DFX 4.1.4、4.5.2。目标：单一渲染器 `icon_render_big()` 覆盖全部图形，真彩路径 AA 平滑。

- [ ] 7.1 在 `first/user/icon.h` 新增 `int icon_render_big(int kind, int x, int y, int size);` 声明；在 `first/user/icon.c` 以 `wm.c` 的 `kind 0..18` 语义建立**单一 kind 编号表**，并保留 `icon.h` 既有 `ICON_*` 宏名作为兼容别名映射（不改动 `app.c` 等既有调用点）。
- [ ] 7.2 在 `icon_render_big()` 中实现真彩 LFB 路径：圆角底 + 顶部柔光渐变 + AA 内容图形（圆盘/圆角填充/AA 直线）+ 统一描边，斜线与圆弧边缘平滑无阶梯锯齿。
- [ ] 7.3 在 `icon_render_big()` 中实现 8bpp 路径：圆角底使用已登记索引，内容图形保证完整可辨，为第 8 组的过渡色混色预留绘制分派点。
- [ ] 7.4 建立内容图形语义表，为全部 kind 提供直观表达用途的图形（终端、用户、时钟、设置、Python、C/C++、Java、注销、开发、文件夹、磁盘、回收站、启动台、文档、任务管理器、软件、锁、桌面等），禁止以 `>_`、`$_` 字符拼贴充当主要图形。
- [ ] 7.5 在 `icon_render_big()` 中约束内容图形包围盒落在 `content_min..content_max` 有效内容区内、按 `size` 比例定位居中，不因平滑或装饰缩小内容区或裁剪图形；`kind` 越界时使用可辨识默认图形且不越界绘制。
- [ ] 7.6 保证 `icon_render_big()` 渲染过程零堆分配、不修改全局状态，仅绘制在 `(x, y)-(x+size-1, y+size-1)` 范围内，`size < 24` 时按 `24` 处理。

## 8. 8bpp 过渡色混色与双路径协调

> 对应需求 5.3.7、5.3.9、5.3.3；DFX 4.5.3。目标：修复 8bpp 线条不可见的存量缺陷，双路径观感一致。

- [ ] 8.1 修复 `first/user/wm.c` 中 `icon_line()` 在 8bpp 分支仅落端点像素的结构性缺陷，改为按 Bresenham 逐像素绘制，保证线条图形在 8bpp 下可见（对应 `wm.c` 中 `icon_line` 的 8bpp 分支）。
- [ ] 8.2 在统一渲染器的 8bpp 路径中引入过渡色混色：斜线/圆弧边缘使用与底色同色相的已登记过渡色填充边缘像素，禁止硬边纯色堆叠与未登记临时颜色；过渡色阶不足时退化为两层混色并保持风格提示。
- [ ] 8.3 分别核对真彩 LFB 与 8bpp 两路径下同一 kind 的外廓、圆角、底色、图形风格观感一致，两路径均完整可辨、无某一路径不可用。
- [ ] 8.4 保证柔化/平滑不牺牲辨识度：最小使用尺寸（如 26px）与降级渲染下仍可区分各应用用途。

## 9. 全量图标出入口接入与标签排布统一

> 对应需求 5.3.1、5.3.2、5.3.10；DFX 4.4.1、4.5.1。目标：所有出入口自动获得统一模板效果，`app_t` 契约与既有调用点零改动。

- [ ] 9.1 将 `first/user/wm.c` 的 `draw_icon_big()` 与 `draw_icon()` 改为兼容外壳，内部委托 `icon_render_big()`，保持既有签名与行为兼容（`draw_icon()` 委托 `size=26`）。
- [ ] 9.2 将 `first/user/icon.c` 的 `icon_render()` 改为兼容外壳，委托 `icon_render_big(kind, x, y, ICON_SIZE)`；`icon_draw_auto()` 的磁盘失败回退路径改走统一渲染器。
- [ ] 9.3 在 `first/user/icon.h` 新增标签排布接口 `icon_label_pos_t icon_label_layout(int icon_x, int icon_y, int size, int label_width);`，在 `first/user/icon.c` 实现统一的标签水平居中与图标—标签间距规则。
- [ ] 9.4 将 `first/user/shell.c` 的 `desktop_draw_icons()` 图标绘制改走统一渲染器，标签位置改由 `icon_label_layout()` 计算，取代现有 `x + 27 - tw/2` 与固定 `y+66` 手工排布。
- [ ] 9.5 将 `first/user/app.c` 启动器网格的 `icon_draw_auto()` 切换到统一渲染器，标签居中改由 `icon_label_layout()` 统一（取代 `ix + (ICON_SIZE - lw)/2`）。
- [ ] 9.6 核对 `first/user/startmenu.c`、`first/user/taskbar.c`、`first/user/filemgr.c` 的 `draw_icon_big()` 调用点在兼容外壳下自动获得统一模板效果，无接口变更、无调用点改动遗漏。
- [ ] 9.7 使 `first/user/icon.c` 的磁盘图标 `icon_draw()` 外廓与底色由模板裁剪/着色，保证磁盘图标与程序化图标风格一致；文件缺失/损坏/越界索引时沿用既有 `icon_sanitize()` 降级。
- [ ] 9.8 核对悬停/选中圆角高亮（`shell.c`、`taskbar.c`）在统一图标尺寸与模板圆角下仍完整、无裁剪、无重叠。

## 10. 兼容性红线核对

> 对应 DFX 4.5.1、4.5.2；需求 4.3、4.4。目标：逐条确认红线未被触碰。

- [ ] 10.1 核对 `first/user/wm.c` 应用表结构与注册/回调绑定未被改动，`app_t` 生命周期回调（绘制/键盘/鼠标/定时）契约不变。
- [ ] 10.2 核对 `first/user/devstudio.c` 的 `Ctrl+N/S/R`、`Enter`、`Esc`、方向键等既有快捷键分支逐条保留、语义不变，仅新增「复用同一运行触发函数」的间接层。
- [ ] 10.3 确认本特性全程未修改 `first/kernel/core/user.c`、登录流程、`first/user/terminal.c` 权限判定，鉴权/密码掩码/会话重置/终端权限语义保持不变。
- [ ] 10.4 核对新增对外能力函数均使用 snake_case 命名，与既有代码风格一致。
- [ ] 10.5 核对 8bpp 与真彩 LFB 两条显示路径在既有低分辨率基准与更高分辨率下图标与运行界面均完整、不重叠、不越界。
- [ ] 10.6 核对默认交付构建与轻量桩构建均能正常启动，运行能力差异经明确提示告知用户。

## 11. 测试与验证

> 覆盖全部需求与 DFX；单测位于 `first/tools/tests/`。

- [ ] 11.1 在 `first/tools/tests/` 新增运行入口单元测试（如 `test_devstudio_run_entry.py`），覆盖：无文件禁用态、类型不支持提示、运行中重复发起拒绝、`Ctrl+R` 与工具栏点击行为等价、`g_run_rc` 语义保持。
- [ ] 11.2 在 `first/tools/tests/` 新增图标统一渲染单元测试（如 `test_icon_unified_render.py`），覆盖：`icon_template_get()` 令牌取值、`icon_palette_bg()` 索引落在 `0..165`、单一 kind 编号与 `ICON_*` 兼容别名映射、`icon_label_layout()` 居中与间距规则、kind 越界降级。
- [ ] 11.3 新增 8bpp 双路径一致性测试或静态断言，覆盖 `icon_line` 逐像素绘制修复、8bpp 无未登记颜色、过渡色混色退化路径。
- [ ] 11.4 运行现有回归测试 `first/tools/tests/` 全量（含 `test_gui_compiler.py`、`test_ui_regression_v23.py`、`test_layout_parse.py` 等），确认无回归失败。
- [ ] 11.5 执行构建验证 `python first/tools/fsos.py build`，确认默认交付构建链接真实运行时且构建成功；再执行轻量构建开关验证桩构建仍可成功。
- [ ] 11.6 执行启动验证 `python first/tools/fsos.py verify --timeout 25 --no-gdb`，确认 `FSOS_BOOT_OK` 哨兵通过、镜像可启动。
- [ ] 11.7 实机（QEMU / VMware）端到端验证：运行一个含输出的 `.py` 文件产出正确输出；运行无输出程序呈成功空态；运行含语法错误程序呈可读错误；在不含运行时构建运行呈可读降级提示且界面可交互。
- [ ] 11.8 性能验证并记录指标：运行启动反馈 ≤500ms、单次运行界面冻结 ≤1s（不含程序自身耗时）、图标绘制未引入可感知帧率下降、连续多次运行内存不持续增长。
- [ ] 11.9 图标观感实机验收：桌面、启动器、Dock、开始菜单、文件管理器、窗口标题栏图标风格统一、图形语义清晰、标签居中一致；分别在真彩与 8bpp 路径观察风格协调、边缘有过渡。

## 12. 文档与交付说明

> 对应 DFX 4.4.3。目标：运行入口、构建差异与降级行为有可查文档。

- [ ] 12.1 更新运行入口相关说明文档，记录工具栏「运行」控件与列表模式运行操作项的可见形态、禁用条件与快捷键等价关系。
- [ ] 12.2 更新构建选项说明，记录默认交付构建含运行时、轻量桩构建的启用方式与行为差异（含不可用时的可读提示文案）。
- [ ] 12.3 汇总本次变更文件清单与新增接口清单（`mp_unavailable_reason`、`icon_template_get`、`icon_palette_bg`、`icon_render_big`、`icon_label_layout`），供审查与回归核对。

---

## 需求覆盖对照

| 需求条目 | 对应任务 |
|---------|---------|
| 5.1.1 运行入口可见 | 3.1 |
| 5.1.2 鼠标可用 | 3.2、3.3、3.5 |
| 5.1.3 键盘可用 | 3.4 |
| 5.1.4 列表模式可运行 | 3.3 |
| 5.1.5 入口状态正确 | 4.2 |
| 5.1.6 类型校验前置 | 4.3 |
| 5.1.7 语言入口可立即开工 | 5.1、5.2、5.3 |
| 5.1.8 禁止项（无隐形/静默入口） | 3.5、4.2 |
| 5.2.1 运行能力真实可用 | 1.1～1.5 |
| 5.2.2 无输出程序有明确结果 | 4.5 |
| 5.2.3 输出回填正确 | 4.5、4.6 |
| 5.2.4 输出可读呈现 | 2.3、2.5 |
| 5.2.5 错误可读 | 4.3、4.5 |
| 5.2.6 运行状态可感知 | 4.1、4.4 |
| 5.2.7 运行时不可用降级可读 | 2.1～2.6 |
| 5.2.8 不锁死桌面（超时） | 4.8 |
| 5.2.9 终端路径一致 | 4.9、2.6 |
| 5.2.10 禁止项（无全屏文本直写） | 2.3、2.5 |
| 5.3.1 模板统一 | 6.1、7.1、9.1～9.7 |
| 5.3.2 消除风格孤岛 | 7.1、9.1～9.6 |
| 5.3.3 图形语义清晰 | 7.4 |
| 5.3.4 视觉重心一致 | 7.5 |
| 5.3.5 配色协调克制 | 6.2、6.3 |
| 5.3.6 主题一致 | 6.2、6.4 |
| 5.3.7 双路径观感协调 | 8.1、8.2、8.3 |
| 5.3.8 抗锯齿平滑 | 7.2 |
| 5.3.9 可辨识性优先 | 7.5、8.4 |
| 5.3.10 标签对齐一致 | 9.3～9.5 |
| 5.3.11 禁止项（不裁剪/不缩小内容区） | 7.5、8.2 |
| 6.1 运行请求约束 | 4.1、4.3 |
| 6.2 运行结果约束 | 4.4、4.5、4.10 |
| 6.3 应用图标项约束 | 6.2、7.5、9.7 |
| 6.4 图标模板约束 | 6.1、6.5、7.2、7.3 |
| DFX 4.1 性能 | 4.4、6.4、7.6、11.8 |
| DFX 4.2 可靠性 | 2.3、4.7、4.8、9.7 |
| DFX 4.3 安全性 | 10.3 |
| DFX 4.4 可维护性 | 6.2、10.4、12.3 |
| DFX 4.5 兼容性 | 10.1～10.6、11.3 |