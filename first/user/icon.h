// icon.h - 应用图标加载与统一渲染
//
// 图标格式 (磁盘文件区, 与 filesys.c 兼容):
//   offset 0: 'I','C','N','1' (magic, 4B)
//   offset 4: uint16 width
//   offset 6: uint16 height
//   offset 8: uint8 pixels[width*height]  (COL_* 调色板索引)
//
// 统一渲染器 icon_render_big() 覆盖 kind 0..21 全部图形, 取代
// 旧 wm.c draw_icon_big + icon.c icon_render 双份实现 (spec 5.3.2 消除风格孤岛)。
// 双路径: icon_draw() 从磁盘加载; 失败回退 icon_draw_builtin() 程序化绘制。
#ifndef ICON_H
#define ICON_H

#include <stdint.h>

#define ICON_SIZE 32           // 图标尺寸 32x32

// 内嵌图标 ID (程序化绘制, 磁盘无文件时回退)
// 兼容别名: 保留既有 0..5 编号, 供 icon_draw_builtin / app.c 使用 (task 7.1)
#define ICON_TERMINAL   0      // 终端
#define ICON_USERMGR    1      // 用户管理
#define ICON_DESKTOP    2      // 桌面
#define ICON_TASKMGR    3      // 任务管理器
#define ICON_LOCK       4      // 锁屏/注销
#define ICON_SOFTWARE   5      // 软件/包管理
#define ICON_COUNT      6

// 新类型追加编号；旧 kind 0..18 与 ICON_* 兼容编号保留。
#define ICON_KIND_EDITOR 19
#define ICON_KIND_SEARCH 20
#define ICON_KIND_LOCK   21
#define ICON_KIND_MAX    22

// ---- 统一图标模板 (task 6.1) ----
typedef struct {
    int grid;          // 设计网格基准 64，实际输出尺寸由调用者指定
    int radius;        // 设计网格上的外框圆角 14
    int content_min;   // 内容区占比下限 (%)
    int content_max;   // 内容区占比上限 (%)
} icon_template_t;
const icon_template_t* icon_template_get(void);

// ---- 统一图标底色令牌 (task 6.2) ----
// 单一来源, 取代 wm.c icon_bg_for_kind + icon_rgb_for_kind 双份映射
typedef struct {
    uint8_t index;     // 8bpp 调色板索引 (落在 0..165 已登记区间)
    uint8_t r, g, b;   // 真彩三元组 (LFB 路径)
} icon_color_t;
icon_color_t icon_palette_bg(int kind);

// ---- 统一图标渲染器 (task 7.1) ----
// 覆盖 kind 0..21 全部图形; kind 越界使用 FSOS 图形。
// 128x128 静态绘图缓冲；LFB 抗锯齿 / 8bpp 最近色降级。
// 保持实际请求尺寸（包括 16/20px），size<=0 不绘制。
// 零堆分配, 仅绘制在 (x,y)-(x+size-1,y+size-1) 范围内。
// 返回 1 (恒成功, 供兼容)。
int icon_render_big(int kind, int x, int y, int size);

// ---- 标签排布 (task 9.3) ----
typedef struct {
    int x;             // 标签起始 x (水平居中)
    int y;             // 标签起始 y (图标下方 + 12px 间距)
} icon_label_pos_t;
icon_label_pos_t icon_label_layout(int icon_x, int icon_y, int size, int label_width);

// ---- 磁盘加载 / 程序化回退 ----
// 从磁盘加载图标文件并绘制到 (x, y)。成功返回 1, 失败返回 0。
int icon_draw(const char* name, int x, int y);

// 程序化绘制内嵌图标 (id 见 ICON_*)。返回 1。
int icon_draw_builtin(int id, int x, int y);

// 便捷: 先试磁盘加载 (name), 失败回退内嵌 (id)。
int icon_draw_auto(const char* name, int id, int x, int y);

// 兼容外壳: 委托 icon_render_big(kind, x, y, ICON_SIZE)
void icon_render(int kind, int x, int y);

#endif // ICON_H
