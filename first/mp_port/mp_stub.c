// mp_stub.c - 未启用 MicroPython 时的占位实现
// 让内核在没有构建 MicroPython 的情况下仍能编译/运行。
// spec 5.2.7 / 5.2.10: 不可用时不再整屏文本直写、不再阻塞等待,
// 改为经 console 通道回填可读提示, 界面保持可交互 (由终端/DevStudio 输出面板显示)。
#include "mp_entry.h"
#include "module.h"   // console_emit / console_clear

// 桩实现: 本内核没有真正的 MicroPython, 终端应回退到内置 C 终端
int mp_available(void) {
    return 0;
}

// 不可用原因 (spec 5.2.7): 真实构建返回 NULL, 桩构建返回静态可读文案。
const char* mp_unavailable_reason(void) {
    return "当前构建未启用 Python 运行；请使用含运行时的交付构建 (默认已启用)。";
}

// 逐字符经 console 通道回填一行 (供输出面板显示), 不清屏、不阻塞。
static void stub_emit_line(const char* s) {
    for (; s && *s; ++s) console_emit(*s);
    console_emit('\n');
}

static void stub_emit_unavailable(void) {
    stub_emit_line("[python] MicroPython 未编译进本内核。");
    stub_emit_line(mp_unavailable_reason());
}

int mp_fsos_run(int mode) {
    (void)mode;
    stub_emit_unavailable();
    return 0;   // 占位构建无 MP -> 调用方回退到内置 C 终端
}

// 占位构建无 MicroPython, 预编译为空操作 (链接兼容)
void mp_fsos_prefetch(void) {}

// 占位构建不能执行 Python 源码
int mp_fsos_run_str(const char* src) {
    (void)src;
    stub_emit_unavailable();
    return -1;
}

int mp_fsos_run_buffered(void) {
    stub_emit_unavailable();
    return 0;
}
