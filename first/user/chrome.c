// chrome.c - Chrome 启动编排与降级决策实现
//
// 启动状态机: IDLE -> STARTING -> RUNNING / FAILED -> DEGRADED
// 前置条件门控: 查询 linux_caps, 任一缺失即降级到 browser.c 并提示原因
// 禁止在失败时置 CHROME_RUNNING (spec 5.4.1-10)
#include "chrome.h"
#include "browser.h"
#include "linux_caps.h"
#include "idt.h"
#include "syslog.h"
#include "gfx.h"
#include "vga.h"
#include "cjk.h"
#include "x11_server.h"
#include "x11_channel.h"

#define CHROME_FIRST_WINDOW_TIMEOUT_MS  5000
#define CHROME_PROGRESS_HINT_MS         1000
#define CHROME_MAX_RETRY                3
#define CHROME_BIN_PATH                 "/opt/chrome/chrome"

extern int linux_exec(const char* path);
extern int linux_execve_argv(const char* path, const char* const* argv, int argc,
                             const char* const* envp, int envc);

typedef struct {
    chrome_state_t          state;
    chrome_degrade_reason_t degrade_reason;
    uint32_t                start_ticks;
    int                     retry_count;
    int                     chrome_pid;
    int                     channel_idx;
    int                     first_window_seen;
} chrome_session_t;

static chrome_session_t g_session;

static chrome_degrade_reason_t caps_to_degrade(int missing){
    switch (missing){
        case LINUX_CAP_INTERP:   return CHROME_DEGRADE_DEPS;
        case LINUX_CAP_THREADS:  return CHROME_DEGRADE_THREADS;
        case LINUX_CAP_FUTEX:    return CHROME_DEGRADE_THREADS;
        case LINUX_CAP_SOCKETS:  return CHROME_DEGRADE_SOCKETS;
        case LINUX_CAP_GFX:      return CHROME_DEGRADE_GFX;
        case LINUX_CAP_MEM:      return CHROME_DEGRADE_MEM;
        default:                 return CHROME_DEGRADE_CRASH;
    }
}

static const char* degrade_reason_text(chrome_degrade_reason_t r){
    switch (r){
        case CHROME_DEGRADE_DEPS:    return "依赖装载能力不足";
        case CHROME_DEGRADE_THREADS: return "多线程能力不足";
        case CHROME_DEGRADE_SOCKETS: return "网络套接字能力不足";
        case CHROME_DEGRADE_GFX:     return "图形输出能力不足";
        case CHROME_DEGRADE_MEM:     return "可用内存不足";
        case CHROME_DEGRADE_CRASH:   return "本体异常退出";
        default:                     return "未知原因";
    }
}

// T6.3: 统一审计日志 — 时间戳 + pid + 事件 + 降级原因 (仅关键事件, 防刷屏)
static void chrome_audit(const char* event, chrome_degrade_reason_t r){
    syslog(SYSLOG_INFO, "[chrome][audit] t=%u pid=%d event=%s reason=%d",
           (unsigned)get_ticks(), g_session.chrome_pid, event, (int)r);
}

void chrome_open(void){
    linux_caps_t caps;
    linux_caps_get(&caps);
    int missing = linux_caps_first_missing(&caps);
    if (missing != LINUX_CAP_OK){
        g_session.state = CHROME_DEGRADED;
        g_session.degrade_reason = caps_to_degrade(missing);
        syslog(SYSLOG_WARN, "[chrome] 前置条件不满足, 降级到原生浏览器");
        browser_open();
        return;
    }
    g_session.state = CHROME_STARTING;
    g_session.degrade_reason = CHROME_DEGRADE_NONE;
    g_session.start_ticks = get_ticks();
    g_session.retry_count = 0;
    g_session.chrome_pid = -1;
    g_session.channel_idx = -1;
    g_session.first_window_seen = 0;
    syslog(SYSLOG_INFO, "[chrome] 能力位满足, 开始启动 Chrome 本体");
    static const char* c_argv[] = { CHROME_BIN_PATH, "--no-sandbox", "--disable-gpu", 0 };
    static const char* c_envp[] = { "DISPLAY=:0", "LD_LIBRARY_PATH=/opt/chrome/libs", "HOME=/home/user", 0 };
    int pid = -1;
    for (int attempt = 0; attempt <= CHROME_MAX_RETRY; attempt++) {
        pid = linux_execve_argv(CHROME_BIN_PATH, c_argv, 3, c_envp, 3);
        if (pid >= 0) break;
        if (pid == -12) {
            g_session.degrade_reason = CHROME_DEGRADE_MEM;
            syslog(SYSLOG_ERROR, "[chrome] OOM, 内存不足降级");
            break;
        }
        g_session.retry_count = attempt + 1;
        syslog(SYSLOG_WARN, "[chrome] 启动失败, 重试");
    }
    if (pid < 0) {
        if (g_session.degrade_reason == CHROME_DEGRADE_NONE)
            g_session.degrade_reason = CHROME_DEGRADE_CRASH;
        g_session.state = CHROME_DEGRADED;
        syslog(SYSLOG_ERROR, "[chrome] 启动失败, 降级到原生浏览器");
        chrome_audit("start_failed", g_session.degrade_reason);
        browser_open();
    } else {
        g_session.chrome_pid = pid;
        g_session.channel_idx = 0;               // 预留首个 X11 通道槽
        chrome_audit("started", CHROME_DEGRADE_NONE);
    }
}

void chrome_close(void){
    if (g_session.state == CHROME_DEGRADED || g_session.state == CHROME_FAILED){
        browser_close();
    }
    g_session.state = CHROME_IDLE;
    g_session.degrade_reason = CHROME_DEGRADE_NONE;
    g_session.start_ticks = 0;
    g_session.retry_count = 0;
}

void chrome_draw(int x, int y, int w, int h){
    if (g_session.state == CHROME_DEGRADED || g_session.state == CHROME_FAILED){
        browser_draw(x, y, w, h);
        return;
    }
    gfx_fill_idx(x, y, x+w-1, y+h-1, COL_WHITE);
    if (g_session.state == CHROME_IDLE){
        cjk_text(x+12, y+14, "Chrome 浏览器", COL_ACCENT, COL_WHITE);
        return;
    }
    if (g_session.state == CHROME_STARTING){
        // 双保险: 启动态先泵再检查首窗
        if (g_session.channel_idx >= 0)
            (void)x11_channel_pump(g_session.channel_idx);
        int seen = g_session.first_window_seen;
        if (!seen && g_session.channel_idx >= 0)
            seen = x11_channel_first_window_seen(g_session.channel_idx);
        if (seen) {
            g_session.first_window_seen = 1;
            g_session.state = CHROME_RUNNING;
        }
        cjk_text(x+12, y+14, "正在启动 Chrome...", COL_ACCENT, COL_WHITE);
        uint32_t elapsed = get_ticks() - g_session.start_ticks;
        if (elapsed > CHROME_PROGRESS_HINT_MS){
            cjk_text(x+12, y+34, "启动中，请稍候...", COL_DGRAY, COL_WHITE);
        }
        return;
    }
    if (g_session.state == CHROME_RUNNING){
        int dx0, dy0, dx1, dy1;
        if (x11_server_get_dirty_rect(&dx0, &dy0, &dx1, &dy1)){
            gfx_flip();
            x11_server_clear_dirty();
        }
        return;
    }
}

int chrome_key(int k){
    if (g_session.state == CHROME_DEGRADED || g_session.state == CHROME_FAILED){
        return browser_key(k);
    }
    if (g_session.state == CHROME_RUNNING){
        x11_server_inject_key(k, 1);
        return 1;
    }
    return 0;
}

int chrome_on_mouse(int mx, int my, int ldown){
    if (g_session.state == CHROME_DEGRADED || g_session.state == CHROME_FAILED){
        return browser_on_mouse(mx, my, ldown);
    }
    if (g_session.state == CHROME_RUNNING){
        static int prev_ldown = 0;
        if (ldown && !prev_ldown)
            x11_server_inject_mouse(mx, my, 1, 1);
        else if (!ldown && prev_ldown)
            x11_server_inject_mouse(mx, my, 1, 0);
        else
            x11_server_inject_mouse(mx, my, 0, 0);
        prev_ldown = ldown;
        return 1;
    }
    return 0;
}

// T4.3: 滚轮事件 -> X11 button 4(上滚) / 5(下滚)
int chrome_on_wheel(int delta){
    if (g_session.state == CHROME_DEGRADED || g_session.state == CHROME_FAILED)
        return 0;
    if (g_session.state == CHROME_RUNNING){
        int button = delta > 0 ? 4 : 5;
        x11_server_inject_scroll(190, 120, button);   // 窗口中心近似坐标
        return 1;
    }
    return 0;
}

int chrome_tick(void){
    if (g_session.state == CHROME_STARTING){
        // 泵一轮 X11 通道 (若有接入)
        if (g_session.channel_idx >= 0)
            (void)x11_channel_pump(g_session.channel_idx);
        // 首窗检测: 通道首窗标志 / 服务器首窗标志 / 显式注入
        int seen = g_session.first_window_seen;
        if (!seen && g_session.channel_idx >= 0)
            seen = x11_channel_first_window_seen(g_session.channel_idx);
        if (seen) {
            g_session.first_window_seen = 1;
            g_session.state = CHROME_RUNNING;
            syslog(SYSLOG_INFO, "[chrome] 首窗出现, 进入 RUNNING");
            return 1;
        }
        uint32_t elapsed = get_ticks() - g_session.start_ticks;
        if (elapsed > CHROME_FIRST_WINDOW_TIMEOUT_MS){
            syslog(SYSLOG_ERROR, "[chrome] 首窗超时, 降级");
            g_session.state = CHROME_DEGRADED;
            g_session.degrade_reason = CHROME_DEGRADE_CRASH;
            browser_open();
            return 1;
        }
        return 1;
    }
    if (g_session.state == CHROME_RUNNING){
        if (g_session.channel_idx >= 0)
            (void)x11_channel_pump(g_session.channel_idx);
        return 1;
    }
    if (g_session.state == CHROME_DEGRADED || g_session.state == CHROME_FAILED){
        return browser_tick();
    }
    return 0;
}

chrome_state_t chrome_get_state(void){
    return g_session.state;
}

chrome_degrade_reason_t chrome_get_degrade_reason(void){
    return g_session.degrade_reason;
}