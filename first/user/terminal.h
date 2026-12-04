// terminal.h - 系统终端 (Shell), 默认 root(最高)权限
#ifndef TERMINAL_H
#define TERMINAL_H

// 运行终端 (阻塞直到输入 exit / 按 ESC 返回桌面)
// 无论登录用户角色如何, 终端会话始终以 root 最高权限执行
void terminal_run(void);

// 原生窗口终端：由 Window Manager 驱动，不再阻塞桌面主循环。
// open/draw/key/mouse 分离后，终端成为普通 app_t，可关闭、最小化、切换焦点。
void terminal_open(void);
void terminal_draw(int x, int y, int w, int h);
int  terminal_key(int k);
int  terminal_on_mouse(int x, int y, int ldown);
int  terminal_on_tick(void);
void terminal_close(void);

// desktop_perf_fix T6: 帧内合并滚轮手势 (delta 正=上滚, 负=下滚; 返回 1=已消费)
int  terminal_wheel(int delta);
// desktop_perf_fix T6: 取用并清除终端累积最小脏区 (返回 1=有脏区)
int  terminal_take_dirty(int* x, int* y, int* w, int* h);

// 执行一条命令 (供 krn.run() 等复用), 等价于终端输入该行
void run_command(const char* line);

// root 运行时注册自定义命令 (name 唯一, line 为绑定的终端命令字符串 => 用户宏)
// 返回 0 成功, -1 重名/非法/表满。注册的命令属"非核心"扩展, 不改动内核。
// 例: term_register_cmd("hi", "echo hello") 之后在终端输入 hi 即执行 echo hello。
int term_register_cmd(const char* name, const char* line);

// 遍历当前命令表 (供 krn.list_cmds() 等使用)
int         term_cmd_count(void);
const char* term_cmd_name(int i);

// Linux 进程 TTY 桥: Linux ELF 的 stdout/stderr 输出到终端窗口, stdin 读终端输入
void term_tty_out(const char* s, int n);
int  term_tty_in(char* dst, int max);

// shell 环境变量查询 (execve 构造 envp 用)
const char* env_get(const char* name);

// 启动期 shell 自检 (由内核在 VFS 初始化后调用; 结果在 g_selftest_log, 供串口打印)
void term_shell_selftest(void);
extern char g_selftest_log[];
extern int  g_selftest_log_len;
extern int  g_selftest_fail;

#endif // TERMINAL_H
