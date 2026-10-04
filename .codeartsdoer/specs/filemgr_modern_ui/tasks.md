# 文件管理器现代化 UI 编码任务规划

> 组件名称：`filemgr_modern_ui`
> 改造对象：`first/user/filemgr.c` / `first/user/filemgr.h`
> 设计依据：`.codeartsdoer/specs/filemgr_modern_ui/spec.md` / `design.md`
> 构建命令：`python first/tools/fsos.py build`
> 验证命令：`python first/tools/fsos.py verify --timeout 25 --no-gdb`
> 约束：filemgr.h 公共 API 零变更；不破坏既有快捷键语义；所有视觉常量经主题令牌获取

---

## 任务依赖关系总览

```
1.基础设施 ──┬─► 2.布局模块 ──┬─► 4.侧边栏 ──┐
             │                ├─► 5.工具栏 ──┬─► 6.视图切换(按钮在工具栏)
             │                │              └─► 7.搜索过滤(搜索框在工具栏)
             │                ├─► 8.列表视图 ──┐
             │                └─► 9.图标视图 ──┤
             ├─► 3.导航状态机 ────────────────┤
             │                                └─► 10.主内容区分发
             ├─► 11.剪贴板 ──► 12.文件操作 ──► 13.右键菜单
             └─► 14.状态栏
                                              所有模块 ──► 15.事件路由集成 ──► 16.测试验证
```

- **必须串行**：1 → 2 → 其余模块；15 必须在 4/5/10/13 之后；16 必须最后
- **可并行**：3/11/14 可在 1 完成后并行；4/5/8/9 可在 2 完成后并行；6/7 可在 5 完成后并行

---

## 1. 基础设施改造（状态扩展 + 去硬编码 + 函数重命名）

> 为后续所有模块提供新增状态字段、主题令牌化的视觉常量、统一的模块前缀命名。本组任务是所有后续任务的前置依赖。

### 1.1 扩展静态全局状态字段
- [ ] 在 `first/user/filemgr.c` 现有静态全局变量区之后，新增以下字段（按 design 2.3.2.4 清单）：
  - `static int g_fm_view = 0;` —— 视图模式（0=列表，1=图标）
  - `static char g_fm_search[FS_NAME_SZ];` —— 搜索关键字
  - `static int g_fm_visible[FS_MAX_FILES];` —— 显示索引→真实索引映射表
  - `static int g_fm_visible_n = 0;` —— 过滤后可见项数
  - `static int g_fm_search_focused = 0;` —— 搜索框聚焦态
  - `static uint32_t g_fm_clip_dir = 0;` —— 剪贴板源目录 LBA
  - `static char g_fm_clip_name[FS_NAME_SZ];` —— 剪贴板源文件名
  - `static int g_fm_clip_is_move = 0;` —— 0=复制 1=移动
  - `static int g_fm_clip_valid = 0;` —— 剪贴板是否有数据
  - `static int g_fm_crumb_omit[9];` —— 面包屑各级省略标记
- [ ] 将 `g_fm_ctx_act` 数组容量从 `int[8]` 扩容为 `int[12]`（新增复制/移动/粘贴动作枚举 8/9/10）
- [ ] 验收：编译通过，现有功能行为不变（`python first/tools/fsos.py build` 成功）

### 1.2 视觉常量去硬编码，改用主题令牌查询
- [ ] 在 `first/user/filemgr.c` 顶部宏定义区，将硬编码视觉常量改造为主题令牌查询：
  - `FM_HDR_H`（36）→ `theme_get_metric(METRIC_TITLE_HEIGHT)`
  - `FM_FOOT_H`（30）→ `theme_get_metric(METRIC_ROW_HEIGHT)`
  - `FM_SIDE_W`（`g_fm_w>=480?110:0`）→ 抽取 `FM_SIDEBAR_THRESHOLD` 常量（480）并改由运行时函数 `fm_sidebar_w()` 计算（见任务 2.2）
  - 保留 `FM_ROW_H` 已有的 `theme_get_metric(METRIC_ROW_HEIGHT)` 查询
- [ ] 保留交互时序与容量硬编码常量：`FM_DOUBLE_CLICK_MS=400`、`FM_MAX_DEPTH=8`、菜单项上限 12（非视觉参数，不属主题令牌范畴）
- [ ] 新增 `FM_ICON_SIZE`、`FM_ICON_GAP`、`FM_CRUMB_SEP` 配置项定义（取自 `theme_get_metric(METRIC_ICON_SIZE)` / `theme_get_padding(PADDING_MD)` / 16px）
- [ ] 验收：`grep` 检查 filemgr.c 内无残留的硬编码视觉数值（36/30/110/480 除外作为阈值常量）；构建通过

### 1.3 统一模块前缀，重命名现有函数
- [ ] 在 `first/user/filemgr.c` 中将以下函数重命名（语义不变，仅统一 `fm_<模块>_<动作>` 前缀）：
  - `fm_enter` → `fm_nav_enter`
  - `fm_up` → `fm_nav_up`
  - `fm_refresh` → `fm_refresh`（保留，已符合命名）
  - `filemgr_ctx_exec` → `fm_ctxmenu_exec`
- [ ] 同步更新所有内部调用点（搜索原函数名逐一替换）
- [ ] 验收：构建通过；`grep fm_enter first/user/filemgr.c` 无残留旧名

---

## 2. 布局模块（fm_layout）

> 计算窗口四区几何并缓存，实现响应式侧边栏隐藏。是侧边栏/工具栏/主内容区/状态栏渲染的前置依赖。

### 2.1 实现 fm_layout_compute 计算四区几何
- [ ] 在 `first/user/filemgr.c` 新增 `static void fm_layout_compute(int x, int y, int w, int h);`
- [ ] 函数体内：
  - 更新 `g_fm_x/g_fm_y/g_fm_w/g_fm_h`
  - 计算工具栏矩形 `(x, y, w, FM_HDR_H)`
  - 计算侧边栏矩形 `(x, y+FM_HDR_H, fm_sidebar_w(w), h-FM_HDR_H-FM_FOOT_H)`
  - 计算主内容区矩形 `(x+fm_sidebar_w(w), y+FM_HDR_H, w-fm_sidebar_w(w), h-FM_HDR_H-FM_FOOT_H)`
  - 计算状态栏矩形 `(x, y+h-FM_FOOT_H, w, FM_FOOT_H)`
  - 将四区坐标缓存到新增静态变量 `g_fm_layout_toolbar/sidebar/content/status`（结构体或独立变量）
- [ ] 验收：四区坐标缓存可在后续模块读取；任意窗口尺寸下四区不重叠不越界

### 2.2 实现 fm_sidebar_w 响应式侧边栏宽度
- [ ] 新增 `static int fm_sidebar_w(int w);`
- [ ] 函数体：`return (w < FM_SIDEBAR_THRESHOLD) ? 0 : theme_get_padding(PADDING_PANEL) * 常数;`（常数取值使结果约 110px）
- [ ] 验收：窗口宽度 < 480 时返回 0（侧边栏隐藏）；≥ 480 时返回约 110px

### 2.3 在 filemgr_draw 入口接入布局计算
- [ ] 修改 `filemgr_draw` 入口，在主题令牌批量查询之前调用 `fm_layout_compute(x, y, w, h)`
- [ ] 保留现有 `g_fm_list0/g_fm_listH/g_fm_listX/g_fm_listW` 几何缓存更新逻辑（供 on_mouse 命中判定使用），改为从布局缓存派生
- [ ] 验收：构建通过；现有列表点击命中行为不变

---

## 3. 导航状态机模块（fm_nav）

> 目录进入/上级/跳转/刷新的状态流转。重构现有 fm_enter/fm_up，新增面包屑跳转与侧边栏跳转。

### 3.1 重构 fm_nav_enter / fm_nav_up
- [ ] 确认任务 1.3 重命名后的 `fm_nav_enter(const char* name)` 与 `fm_nav_up(void)` 行为契约：
  - `fm_nav_enter`：深度+1，当前目录压栈，dir 更新为子目录 LBA，sel/top 归零，refresh；深度 ≥ 8 时拒绝并 `set_msg("目录层级过深")`
  - `fm_nav_up`：深度-1，dir 弹栈，sel/top 归零，refresh
- [ ] 在 refresh 后追加 `g_fm_confirm=0; g_fm_delidx=-1; g_fm_ctx=0;` 归零（避免悬空确认态，design 1.2.4 约束）
- [ ] 验收：进入子目录→祖先栈与路径名栈一致；返回上级→状态自洽；层级达 8 时拒绝

### 3.2 实现 fm_nav_goto 面包屑跳转
- [ ] 新增 `static void fm_nav_goto(int depth);`
- [ ] 函数体：校验 `depth ∈ [0, g_fm_depth]`，回退祖先栈至指定深度（循环调用 `fm_nav_up` 至 `g_fm_depth == depth`），调用 `fm_refresh`
- [ ] 验收：点击面包屑第 K 级 → 当前目录变为第 K 级，深度更新为 K

### 3.3 实现 fm_nav_goto_lba 侧边栏跳转
- [ ] 新增 `static void fm_nav_goto_lba(uint32_t lba, const char* path_label);`
- [ ] 函数体：lba 为 0（无效）则直接返回；重置祖先栈与路径名栈，`g_fm_dir = lba`，`g_fm_depth = 0`，`g_fm_path[0] = path_label`，sel/top 归零，调用 `fm_refresh`
- [ ] 验收：侧边栏入口点击 → 主内容区切换至该目录，面包屑更新

### 3.4 fm_refresh 增加搜索过滤联动
- [ ] 在 `fm_refresh` 末尾追加调用 `fm_search_filter()`（任务 7 实现后），确保刷新后过滤映射表与当前 g_fm_search 一致
- [ ] 验收：导航后若搜索框非空，主内容区仍按关键字过滤显示

---

## 4. 侧边栏模块（fm_sidebar）

> 收藏位置分组 + 设备分组 + 当前位置高亮 + 磁盘容量标签。

### 4.1 构建侧边栏入口静态常量表
- [ ] 在 `first/user/filemgr.c` 新增侧边栏入口结构体定义与静态常量表：
  ```c
  typedef struct { const char* label; uint32_t dir_lba; int is_device; int valid; } fm_sidebar_entry_t;
  static fm_sidebar_entry_t g_fm_sidebar_entries[];
  ```
- [ ] 入口表内容（design 2.1.2 模块 A）：
  - 收藏位置分组：桌面、文档、下载、根目录（LBA_FS_DIR）
  - 设备分组：系统磁盘（对应根目录 LBA，is_device=1）
- [ ] 验收：入口表编译期初始化；每入口含 label/dir_lba/is_device/valid 四字段

### 4.2 在 filemgr_open 中定位收藏目录 LBA
- [ ] 修改 `filemgr_open`，对桌面/文档/下载三个入口调用 `fs_subdir_lba(LBA_FS_DIR, name)` 一次性定位并写入 `g_fm_sidebar_entries[i].dir_lba`；子目录不存在则 `valid=0`（禁用态）
- [ ] 根目录与设备入口 `dir_lba = LBA_FS_DIR`，`valid=1`
- [ ] 验收：filemgr_open 后入口表 LBA 已缓存；不存在的目录入口标记为禁用

### 4.3 实现 fm_sidebar_draw 渲染侧边栏
- [ ] 新增 `static void fm_sidebar_draw(int x, int y, int w, int h);`
- [ ] 函数体：
  - 侧边栏宽度为 0 时直接返回（响应式隐藏）
  - 绘制侧边栏底色（`COLOR_BG_TITLE` 令牌）
  - 渲染"收藏位置"分组标题 + 其下入口项
  - 渲染"设备"分组标题 + 系统磁盘入口 + 容量标签（调用现有 `app_gb` 格式化磁盘总容量，design 1.1.2 第 8 项）
  - 当前 `g_fm_dir` 匹配某入口 `dir_lba` 时，该入口以 `COLOR_ACCENT_SOFT` 高亮背景渲染
  - 禁用态入口以 `COLOR_DISABLED` 渲染
- [ ] 验收：侧边栏可见"收藏位置"与"设备"两个分组；当前目录对应入口高亮；设备入口显示容量

### 4.4 实现 fm_sidebar_hit 侧边栏命中判定
- [ ] 新增 `static int fm_sidebar_hit(int mx, int my);`
- [ ] 函数体：遍历入口表，按入口项几何矩形判定命中；命中且 `valid` 则调用 `fm_nav_goto_lba(entry.dir_lba, entry.label)`，返回 1；未命中返回 0
- [ ] 验收：点击"文档"入口 → 主内容区切换至文档目录，面包屑更新；点击禁用入口无反应

---

## 5. 工具栏模块（fm_toolbar）

> 后退按钮 + 面包屑路径栏 + 视图切换按钮 + 搜索框，四段式布局。

### 5.1 实现面包屑布局预计算 fm_crumb_layout
- [ ] 新增 `static void fm_crumb_layout(int x, int w_avail);`
- [ ] 函数体：
  - 逐级计算路径节点宽度，写入 `g_crumb_x[]/g_crumb_w[]`
  - 总宽度 ≤ 可用宽度：所有 `g_fm_crumb_omit[i]=0`
  - 总宽度 > 可用宽度：标记中间层级 `g_fm_crumb_omit[i]=1`，保留首节点（根）与当前节点可见可点击（design 1.1.2 第 4 项，spec 5.3.4）
- [ ] 验收：面包屑超宽时中间层级被省略，首尾节点可见可点击

### 5.2 实现 fm_toolbar_draw 渲染工具栏
- [ ] 新增 `static void fm_toolbar_draw(int x, int y, int w);`
- [ ] 函数体（从左至右四段，design 2.1.3.2）：
  - **后退按钮区**：独立按钮，`g_fm_depth==0` 时以 `COLOR_DISABLED` 渲染禁用态，否则正常态
  - **面包屑区**：调用 `fm_crumb_layout` 预计算后逐级渲染，省略层级以"…"显示，每级可点击区域记录到 `g_crumb_x/g_crumb_w`
  - **视图切换区**：两个按钮（列表/图标），当前 `g_fm_view` 对应按钮以 `COLOR_ACCENT_SOFT` 高亮
  - **搜索框区**：`CTRL_TEXTBOX` 控件，绑定 `g_fm_search` 缓冲，`g_fm_search_focused` 时聚焦态渲染
- [ ] 验收：工具栏自左至右可见后退/面包屑/视图切换/搜索框四段；根目录时后退禁用

### 5.3 实现 fm_toolbar_hit 工具栏命中判定与事件路由
- [ ] 新增 `static int fm_toolbar_hit(int mx, int my, int ldown);`
- [ ] 函数体（按 design 2.1.3.2 流程）：
  - `my` 不在工具栏高度内 → 返回 0
  - `mx` 在后退按钮区 → `g_fm_depth>0 ? fm_nav_up() : 无操作`，返回 1
  - `mx` 在面包屑区 → 遍历 `g_crumb_x/g_crumb_w` 命中第 K 级 → `fm_nav_goto(K)`，返回 1
  - `mx` 在视图切换区 → `g_fm_view ^= 1`，返回 1
  - `mx` 在搜索框区 → `control_on_mouse(搜索框)`，设置 `g_fm_search_focused=1`，返回 1
- [ ] 验收：四段区域点击均正确路由；后退在根目录时无反应

---

## 6. 视图模式切换（g_fm_view）

> 列表视图 ↔ 图标视图切换，会话内持久。

### 6.1 视图切换按钮逻辑接入
- [ ] 确认任务 5.3 工具栏命中中视图切换区已实现 `g_fm_view ^= 1`
- [ ] 在 `filemgr_key` 中新增快捷键分支（如 `v` 键）切换 `g_fm_view`，作为键盘等价入口
- [ ] 验收：点击视图切换按钮或按 `v` 键 → 主内容区立即以新模式重绘；当前选中项保持选中

### 6.2 视图模式会话内持久
- [ ] 确认 `g_fm_view` 在 `fm_nav_enter/fm_nav_up/fm_nav_goto/fm_nav_goto_lba/fm_refresh` 中均不重置（仅 filemgr_open 初始化为 0）
- [ ] 验收：导航至其他目录后视图模式沿用；关闭重开文件管理器恢复默认列表视图

---

## 7. 搜索过滤模块（fm_search）

> 搜索关键字维护 + 显示索引→真实索引映射表构建。

### 7.1 实现 fm_search_match 不区分大小写包含匹配
- [ ] 新增 `static int fm_search_match(const char* name, const char* keyword);`
- [ ] 函数体：不区分大小写的子串包含匹配（可复用 `cjk.h` 中的字符比较工具，或自行实现 tolower 后子串搜索）；返回 1=匹配，0=不匹配
- [ ] keyword 为空字符串时直接返回 1
- [ ] 验收：`fm_search_match("Doc.txt", "doc")` 返回 1；`fm_search_match("Doc.txt", "X")` 返回 0

### 7.2 实现 fm_search_filter 构建可见映射表
- [ ] 新增 `static void fm_search_filter(void);`
- [ ] 函数体（design 2.1.3.3）：
  - 重置 `g_fm_visible_n = 0`
  - 遍历 `g_fm_names[0..g_fm_n-1]`，对每项调用 `fm_search_match(name, g_fm_search)`
  - 命中项的真实索引追加到 `g_fm_visible[g_fm_visible_n++]`
  - `g_fm_search` 为空时构建恒等映射 `g_fm_visible[i]=i`，`g_fm_visible_n=g_fm_n`
  - 重置 `g_fm_sel=0; g_fm_top=0;`
- [ ] 验收：搜索框含关键字时 `g_fm_visible` 仅含匹配项索引；清空时恢复恒等映射

### 7.3 实现 fm_search_update 更新关键字并触发过滤
- [ ] 新增 `static void fm_search_update(const char* keyword);`
- [ ] 函数体：拷贝 keyword 到 `g_fm_search`（长度钳制 `FS_NAME_SZ-1`），调用 `fm_search_filter()`
- [ ] 验收：搜索框每键入一个字符后过滤结果刷新延迟 ≤ 80ms（spec 4.1.3）

### 7.4 搜索框输入事件路由
- [ ] 在 `filemgr_key` 中：当 `g_fm_search_focused==1` 时，键盘事件路由到搜索框：
  - 可见 ASCII 字符追加到 `g_fm_search`，调用 `fm_search_filter()`
  - 退格删除末字符，调用 `fm_search_filter()`
  - Esc 清空 `g_fm_search` 并失焦，调用 `fm_search_filter()`
  - Enter 失焦但保留过滤
- [ ] 验收：搜索框输入字符即时过滤；Esc 清空恢复全量；非法字符忽略（spec 5.7.3）

### 7.5 无匹配结果提示
- [ ] 在主内容区渲染（任务 10）中：`g_fm_search` 非空且 `g_fm_visible_n==0` 时，主内容区中央显示"无匹配结果"
- [ ] 验收：搜索无匹配时显示提示文字；清空搜索恢复显示

---

## 8. 列表视图模块（fm_listview）

> 列表视图渲染：列头 + 行渲染 + 选中高亮 + 经 g_fm_visible 间接寻址。

### 8.1 实现 fm_listview_draw 列表视图渲染
- [ ] 新增 `static void fm_listview_draw(int x, int y, int w, int h);`
- [ ] 函数体：
  - **列头区独立绘制**：名称列左对齐、大小/类型列右对齐，列头底加分隔线（design 1.1.2 第 5 项）
  - **行渲染循环**：遍历 `g_fm_visible[0..g_fm_visible_n-1]`，经间接寻址 `g_fm_names[g_fm_visible[i]]` 访问文件项
  - 每行名称前显示类型图标（文件夹/文件图标）
  - 文件夹大小列显示"文件夹"；文件显示字节数加单位
  - 选中行（`g_fm_sel`）以 `COLOR_ACCENT_SOFT` 背景渲染（design 1.1.2 第 6 项，替换原 `COLOR_HOVER`）
  - 滚动位置 `g_fm_top` 校正保证选中行可见
  - 空目录（`g_fm_visible_n==0` 且 `g_fm_search` 为空）显示"文件夹为空"
- [ ] 验收：列表视图显示列头、行图标、大小列；选中行为浅蓝高亮；空目录显示提示

### 8.2 列表视图命中判定
- [ ] 在 `filemgr_on_mouse` 列表区命中分支中，行号计算改为经 `g_fm_visible` 间接寻址：`real_idx = g_fm_visible[(my-g_fm_list0)/FM_ROW_H + g_fm_top]`
- [ ] 双击检测（400ms 时间窗口）保留现有逻辑，打开行为经间接寻址定位文件项
- [ ] 验收：搜索过滤后点击行 → 选中与操作作用于真实文件项；双击打开正确文件

---

## 9. 图标视图模块（fm_iconview）

> 网格排列图标 + 名称标签 + 选中高亮 + 滚动 + 双击打开。

### 9.1 实现 fm_iconview_draw 图标视图渲染
- [ ] 新增 `static void fm_iconview_draw(int x, int y, int w, int h);`
- [ ] 函数体（design 2.4.3）：
  - 列数 = `max(1, (w + FM_ICON_GAP) / (FM_ICON_SIZE + FM_ICON_GAP))`
  - 行数按列数推导，以行为单位滚动（`g_fm_top` 为首可见行）
  - 遍历 `g_fm_visible`，逐项计算网格坐标，绘制：
    - 图标：调用 `draw_icon_big`（shell.h），文件夹 kind=10，文件 kind=6（design 2.5.1）
    - 名称标签：`cjk_ui_text_ellipsis` 超长省略，宽度受限
  - 选中项（`g_fm_sel`）图标与标签区域以 `COLOR_ACCENT_SOFT` 高亮背景
- [ ] 验收：图标视图以网格排列；文件夹与文件图标不同；名称超长省略；选中项高亮

### 9.2 图标视图选中与滚动
- [ ] 在 `filemgr_key` 方向键分支中：`g_fm_view==1` 时，方向键 ↑↓ 移动选中（按项），←→ 在同行内移动或换行；超出视区时调整 `g_fm_top`
- [ ] 在 `filemgr_on_mouse` 主内容区命中中：`g_fm_view==1` 时，根据点击坐标反推网格行列 → 选中索引（经 `g_fm_visible` 间接寻址）
- [ ] 验收：方向键可在图标网格中移动选中；点击图标选中；选中移出视区自动滚动

### 9.3 图标视图双击打开
- [ ] 复用现有双击检测逻辑（`g_last_row_time + 400`），图标视图下双击打开行为与列表视图一致（文件夹进入、文件启动编辑器）
- [ ] 验收：双击文件夹图标进入；双击文件图标启动编辑器

---

## 10. 主内容区分发模块（fm_content）

> 按 g_fm_view 分发到列表或图标视图，处理空/无匹配提示。

### 10.1 实现 fm_content_draw 主内容区分发
- [ ] 新增 `static void fm_content_draw(int x, int y, int w, int h);`
- [ ] 函数体：
  - 绘制主内容区底色（`COLOR_BG_PANEL`）
  - `g_fm_search` 非空且 `g_fm_visible_n==0` → 中央显示"无匹配结果"，返回
  - `g_fm_n==0`（空目录）→ 中央显示"文件夹为空"，返回
  - `g_fm_view==0` → 调用 `fm_listview_draw`
  - `g_fm_view==1` → 调用 `fm_iconview_draw`
- [ ] 验收：列表/图标视图正确切换；空目录与无匹配显示对应提示

### 10.2 实现 fm_content_hit 主内容区命中判定
- [ ] 新增 `static int fm_content_hit(int mx, int my, int ldown);`
- [ ] 函数体：`g_fm_view==0` 走列表视图命中（任务 8.2）；`g_fm_view==1` 走图标视图命中（任务 9.2）；返回 1=消费
- [ ] 验收：两种视图下点击均正确选中

---

## 11. 剪贴板模块（fm_clipboard）

> 复制/移动源记录。

### 11.1 实现 fm_clip_set / fm_clip_clear / fm_clip_has_data
- [ ] 新增三个静态函数：
  ```c
  static void fm_clip_set(uint32_t src_dir, const char* src_name, int is_move);
  static void fm_clip_clear(void);
  static int  fm_clip_has_data(void);
  ```
- [ ] `fm_clip_set`：写入 `g_fm_clip_dir/g_fm_clip_name/g_fm_clip_is_move/g_fm_clip_valid=1`
- [ ] `fm_clip_clear`：`g_fm_clip_valid=0`，其余字段归零
- [ ] `fm_clip_has_data`：返回 `g_fm_clip_valid`
- [ ] 验收：复制后 `fm_clip_has_data()` 返回 1；清空后返回 0

---

## 12. 文件操作模块（fm_ops）

> 重命名/删除/新建/粘贴，封装 VFS 调用 + 错误码映射 + set_msg 提示。

### 12.1 实现 fm_op_rename 重命名
- [ ] 新增 `static int fm_op_rename(uint32_t dir, const char* old, const char* new_name);`
- [ ] 函数体：调用 `fs_rename_in(dir, old, new_name)`，按返回值映射提示（design 2.2.2.8 异常映射表）；成功后 `fm_refresh()`；返回 0=成功，<0=失败
- [ ] 验收：重命名成功 → 列表刷新；重名 → 提示"名称已存在"；空名 → 提示"名称不能为空"

### 12.2 实现 fm_op_delete 删除
- [ ] 新增 `static int fm_op_delete(uint32_t dir, const char* name, int is_dir);`
- [ ] 函数体：`is_dir` 调用 `fs_rmdir`，否则 `fs_remove_in`；按返回值映射提示；成功后 `fm_refresh()`；返回 0=成功，<0=失败
- [ ] 验收：删除文件 → 列表消失；删除非空文件夹 → 提示"文件夹非空"

### 12.3 实现 fm_op_newfile / fm_op_newdir 新建
- [ ] 新增 `static int fm_op_newfile(uint32_t dir, const char* name);` 和 `static int fm_op_newdir(uint32_t dir, const char* name);`
- [ ] `fm_op_newfile`：调用 `fs_write_in` 创建空文件，成功后 `fm_refresh()` 并 `wm_launch_app(5)` 启动编辑器打开新文件
- [ ] `fm_op_newdir`：调用 `fs_mkdir`，成功后 `fm_refresh()`
- [ ] 重名 → 提示"文件已存在"；数据区满 → 提示"数据区满"
- [ ] 验收：新建文件 → 列表含新项 + 编辑器启动；新建文件夹 → 列表含新项；重名拒绝

### 12.4 实现 fm_op_paste 粘贴（先写后删事务）
- [ ] 新增 `static int fm_op_paste(uint32_t target_dir);`
- [ ] 函数体（design 2.1.3.4 事务流程）：
  - `g_fm_clip_valid==0` → 提示"剪贴板为空"，返回
  - 源文件不存在（`fs_size_in` 检查）→ 提示"源文件不存在"，`fm_clip_clear()`，返回
  - 目标目录存在同名 → 提示"目标已存在同名文件"，返回
  - 目标目录满 → 提示"目标目录已满"，返回
  - `fs_read_in(源目录, 源名) → buf`
  - `fs_write_in(目标目录, 源名, buf)`
  - `g_fm_clip_is_move==1` → `fs_remove_in(源目录, 源名)`，`fm_clip_clear()`
  - `g_fm_clip_is_move==0` → 保留剪贴板（可多次粘贴）
  - `fm_refresh()`，提示"已粘贴"
- [ ] 验收：复制粘贴 → 目标目录出现副本，源保留；移动粘贴 → 目标出现，源消失；重名拒绝

---

## 13. 右键菜单模块（fm_ctxmenu）

> 菜单构建/渲染/执行，扩展复制/移动/粘贴动作。

### 13.1 扩展菜单动作枚举与 fm_ctxmenu_build
- [ ] 动作枚举扩展：1=打开 2=改名 3=删除 4=新建文件 5=刷新 6=新建文件夹 7=上级 8=复制 9=移动 10=粘贴
- [ ] 重构现有右键菜单构建逻辑为 `static void fm_ctxmenu_build(int mx, int my);`：
  - 右键在文件上：打开/改名/删除/复制/移动/新建文件/刷新
  - 右键在文件夹上：进入/改名/删除/复制/移动/新建文件夹/刷新
  - 右键在".."上：仅进入上级（禁止改名/删除/复制/移动，spec 5.13.7）
  - 右键在空白处：上级（非根时）/新建文件/新建文件夹/粘贴（`fm_clip_has_data()` 时）/刷新
- [ ] 菜单项数上限校验 ≤ 12（`g_fm_ctx_act` 已扩容）
- [ ] 验收：各右键位置菜单项符合 spec 5.13；".."项菜单仅含进入上级

### 13.2 实现 fm_ctxmenu_draw 渲染右键菜单
- [ ] 重构现有菜单渲染为 `static void fm_ctxmenu_draw(void);`
- [ ] 函数体：按 `g_fm_ctx_x/g_fm_ctx_y/g_fm_ctx_n/g_fm_ctx_act` 渲染菜单背景（`COLOR_BG_MENU` 圆角）+ 各菜单项文字；菜单位置超窗口边界时钳制回窗口内（复用现有 `fm_ctx_rect` 逻辑）
- [ ] 验收：菜单弹出位置贴合点击点；超边界时自动调整至窗口内

### 13.3 实现 fm_ctxmenu_exec 执行菜单动作
- [ ] 重构 `filemgr_ctx_exec`（任务 1.3 已重命名为 `fm_ctxmenu_exec`）为 `static void fm_ctxmenu_exec(int act);`
- [ ] 函数体按 act 分发：
  - 1=打开/进入：文件夹 → `fm_nav_enter`，文件 → `wm_launch_app(5)`
  - 2=改名：进入输入模式 `g_fm_mode=1, g_fm_op=0`，预填原名
  - 3=删除：进入删除确认态 `g_fm_confirm=1, g_fm_delidx=g_fm_sel`
  - 4=新建文件：进入输入模式 `g_fm_op=1`
  - 5=刷新：`fm_refresh()`
  - 6=新建文件夹：进入输入模式 `g_fm_op=2`
  - 7=上级：`fm_nav_up()`
  - 8=复制：`fm_clip_set(g_fm_dir, 当前项名, 0)`
  - 9=移动：`fm_clip_set(g_fm_dir, 当前项名, 1)`
  - 10=粘贴：`fm_op_paste(g_fm_dir)`
  - 执行后 `g_fm_ctx=0`（菜单关闭）
- [ ] 验收：各菜单项执行对应动作；执行后菜单关闭

---

## 14. 状态栏模块（fm_statusbar）

> 底部单行提示：默认项数提示 + 操作消息优先。

### 14.1 实现 fm_statusbar_draw 状态栏渲染
- [ ] 新增 `static void fm_statusbar_draw(int x, int y, int w);`
- [ ] 函数体：
  - 绘制状态栏底色（`COLOR_BG_PANEL`）
  - `g_fm_msg[0] != 0`（有操作消息）→ 显示 `g_fm_msg`（消息优先，spec 5.14.3）
  - 否则显示默认提示："X 项 · Enter 打开 · F2 改名 · Del 删除 · F5 刷新"（X 为 `g_fm_visible_n`）
  - 文字超长时 `cjk_ui_text_ellipsis` 截断保证单行不越界（design 2.6.5）
- [ ] 验收：无消息时显示项数与快捷键提示；有消息时显示消息

---

## 15. 事件路由集成（filemgr_draw / key / on_mouse / on_rmouse 重构）

> 将各模块接入 WM 公共回调，签名零变更。

### 15.1 重构 filemgr_draw 委托各模块
- [ ] 修改 `filemgr_draw(int x, int y, int w, int h)` 函数体为：
  ```c
  fm_layout_compute(x, y, w, h);
  /* 主题令牌批量查询 */
  fm_toolbar_draw(...);
  fm_sidebar_draw(...);
  fm_content_draw(...);
  fm_statusbar_draw(...);
  /* 模态输入框叠加层（g_fm_mode==1 时） */
  /* 右键菜单叠加层（g_fm_ctx==1 时） */
  ```
- [ ] 保留双缓冲约束：本函数不调用 `gfx_flip`（由 WM 统一翻转）
- [ ] 验收：构建通过；窗口画面呈现工具栏/侧边栏/主内容区/状态栏四区，互不重叠

### 15.2 扩展 filemgr_key 新增快捷键分支
- [ ] 在 `filemgr_key` 中新增分支（不破坏现有快捷键，design 2.6.2）：
  - `g_fm_search_focused==1` → 路由到搜索框输入（任务 7.4）
  - Ctrl+C → `fm_clip_set(g_fm_dir, 当前项名, 0)`（复制）
  - Ctrl+X → `fm_clip_set(g_fm_dir, 当前项名, 1)`（移动）
  - Ctrl+V → `fm_op_paste(g_fm_dir)`（粘贴）
  - `v` 键 → 切换 `g_fm_view`（任务 6.1）
- [ ] 保留现有分支：方向键/Enter/F2/Del/Esc/F5/u/退格/n/b 等
- [ ] 始终返回 1（消费事件）
- [ ] 验收：现有快捷键全部保留可用；新增 Ctrl+C/X/V 与 v 键工作

### 15.3 重构 filemgr_on_mouse 工具栏四段路由
- [ ] 修改 `filemgr_on_mouse` 工具栏命中分支：替换原 `bw=g_fm_w/4` 等分判定，改为调用 `fm_toolbar_hit(mx, my, ldown)`（任务 5.3）
- [ ] 侧边栏命中分支：替换原单一"系统文件"入口热区，改为调用 `fm_sidebar_hit(mx, my)`（任务 4.4）
- [ ] 主内容区命中分支：改为调用 `fm_content_hit(mx, my, ldown)`（任务 10.2）
- [ ] 面包屑命中已由 `fm_toolbar_hit` 内部处理
- [ ] 模态输入模式（`g_fm_mode==1`）消费所有背景点击（保留现有逻辑）
- [ ] 验收：工具栏/侧边栏/主内容区点击均正确路由；模态输入时背景点击不触发导航

### 15.4 扩展 filemgr_on_rmouse 菜单构建
- [ ] 修改 `filemgr_on_rmouse`：调用 `fm_ctxmenu_build(mx, my)`（任务 13.1）替换原内联菜单构建逻辑
- [ ] 右键菜单打开时点击菜单内 → `fm_ctxmenu_exec`；点击菜单外 → `filemgr_close_ctx`
- [ ] 验收：右键弹出含复制/移动/粘贴的菜单；点击菜单项执行动作；点击外部关闭

---

## 16. 测试验证

> 构建验证 + 自动化验证 + 各功能点人工验证。

### 16.1 构建验证
- [ ] 执行 `python first/tools/fsos.py build`，确认无编译错误与警告
- [ ] 验收：构建成功退出

### 16.2 自动化验证
- [ ] 执行 `python first/tools/fsos.py verify --timeout 25 --no-gdb`，确认系统启动与文件管理器加载无崩溃
- [ ] 验收：验证通过，无异常退出

### 16.3 公共 API 契约验证
- [ ] 确认 `first/user/filemgr.h` 内容未修改（六个函数签名零变更）
- [ ] `grep` 检查 WM 注册 filemgr 的回调表未受影响
- [ ] 验收：filemgr.h 与改造前完全一致；WM 回调表无修改

### 16.4 既有快捷键回归验证
- [ ] 逐项验证 spec 4.5.2 列出的快捷键：方向键↑↓/Enter/F2/Del/Esc/F5/R/u/退格/n/b
- [ ] 验收：所有既有快捷键行为与改造前一致

### 16.5 窗口布局验证
- [ ] 默认窗口尺寸下确认工具栏/侧边栏/主内容区/状态栏四区可见且不重叠
- [ ] 窗口宽度 < 480 时确认侧边栏自动隐藏，主内容区左边界贴合窗口左边界
- [ ] 窗口缩放时确认各区域自适应无越界
- [ ] 验收：四区布局符合 spec 5.1；响应式隐藏符合 spec 5.1.3

### 16.6 侧边栏导航验证
- [ ] 确认侧边栏可见"收藏位置"（桌面/文档/下载/根目录）与"设备"两个分组
- [ ] 点击各入口确认主内容区跳转至对应目录，面包屑更新
- [ ] 当前目录对应入口确认高亮
- [ ] 设备入口确认显示磁盘总容量
- [ ] 验收：符合 spec 5.2 全部业务规则

### 16.7 工具栏与面包屑验证
- [ ] 确认工具栏自左至右可见后退/面包屑/视图切换/搜索框
- [ ] 根目录时后退禁用；非根目录点击后退返回上级
- [ ] 面包屑按层级展示，点击某级跳转；超宽时中间省略首尾可见
- [ ] 验收：符合 spec 5.3 全部业务规则

### 16.8 列表视图与图标视图验证
- [ ] 列表视图确认列头、行图标、大小列、选中高亮、空目录提示
- [ ] 图标视图确认网格排列、类型图标、选中高亮、双击打开
- [ ] 视图切换按钮确认即时重绘且选中保持；导航后视图模式沿用
- [ ] 验收：符合 spec 5.4 / 5.5 / 5.6 全部业务规则

### 16.9 搜索过滤验证
- [ ] 搜索框输入关键字确认仅显示名称含关键字的项（不区分大小写）
- [ ] 清空搜索框确认恢复全量显示
- [ ] 无匹配确认显示"无匹配结果"
- [ ] 过滤状态下点击/操作确认作用于真实文件项
- [ ] 验收：符合 spec 5.7 全部业务规则

### 16.10 文件复制与移动验证
- [ ] 选中文件 → Ctrl+C/右键复制 → 导航至目标 → Ctrl+V/右键粘贴 → 确认副本出现且源保留
- [ ] 选中文件 → Ctrl+X/右键移动 → 导航至目标 → Ctrl+V/右键粘贴 → 确认目标出现且源消失
- [ ] 粘贴至同名目录确认拒绝并提示
- [ ] 对".."项右键确认菜单仅含进入上级，无复制/移动
- [ ] 验收：符合 spec 5.9 全部业务规则

### 16.11 右键菜单验证
- [ ] 右键文件/文件夹/空白处确认菜单项符合 spec 5.13.2/3/4
- [ ] 菜单弹出位置超边界确认自动调整至窗口内
- [ ] 点击菜单外或 Esc 确认关闭菜单
- [ ] 验收：符合 spec 5.13 全部业务规则

### 16.12 视觉风格验证
- [ ] 确认面板底色为深色、文字为浅色、选中/强调为蓝色（#4a9eff）
- [ ] 确认窗口/面板/控件边界呈圆角（12-16px）
- [ ] 确认无可见闪烁（双缓冲生效）
- [ ] `grep` 检查 filemgr.c 内无硬编码颜色值/圆角数值/间距数值（均经主题令牌）
- [ ] 验收：符合 spec 5.15 全部业务规则

### 16.13 性能验证
- [ ] 目录列表刷新确认 200ms 内完成（目录项上限 64）
- [ ] 视图模式切换确认 100ms 内完成重绘无闪烁
- [ ] 搜索过滤每键入一字符确认 80ms 内刷新
- [ ] 验收：符合 spec 4.1 性能约束

---

## 17. 交付确认

### 17.1 变更范围确认
- [ ] 确认仅修改 `first/user/filemgr.c`，未修改 `first/user/filemgr.h`
- [ ] 确认未修改 Kernel/Boot/Filesystem/VFS/Terminal/Editor/GUI/WM/Theme 等既有子系统文件
- [ ] 验收：变更范围符合 spec 4.5.4

### 17.2 设计与实现一致性核对
- [ ] 对照 design.md 2.7 验收映射表，逐项确认 spec 第 5 章 15 项核心能力均已实现
- [ ] 对照 design.md 2.6 兼容性方案，确认 API 契约/快捷键/右键菜单/子系统影响/低分辨率五项兼容性保障落实
- [ ] 验收：设计与实现一致，无遗漏需求