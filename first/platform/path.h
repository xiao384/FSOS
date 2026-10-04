// path.h - Path API (gui_full_upgrade Phase 15)
//
// 实现状态: 全部为纯字符串辅助函数 (first/platform/path.c), 已实现且不含桩。
// 注意: 本层只有 '/' 分隔符一种语义 (裸机无宿主路径形态), path_get_separator()
// 因此恒返回 '/'。
#ifndef PATH_H
#define PATH_H

#include <stdint.h>

// 路径连接: a + sep + b → dst (b 以 '/' 开头时不重复插入分隔符); 返回 1=已写入
int path_join(char* dst, int dst_size, const char* a, const char* b);

// 路径规范化: **仅折叠重复的 '/'** ("//a" -> "/a");
// 不消解 "." 与 ".." (需要真正消解时用 vfs_abs_path())
void path_normalize(char* path);

// 获取 home 目录 (约定值 "/", 静态常量, 不可释放)
const char* path_get_home(void);

// 获取 temp 目录 (约定值 "/tmp"; 该目录由内核 vfs_init() 在磁盘上创建,
// 因此可直接作为真实路径使用 —— 沙盒工作根即基于此)
const char* path_get_temp(void);

// 路径分隔符 ('/')
char path_get_separator(void);

// 是否绝对路径
int path_is_absolute(const char* path);

#endif // PATH_H
