// syslog.c - 内核日志/审计实现 (见 syslog.h)
#include "syslog.h"
#include "kutil.h"
#include "vfs.h"
#include <stdarg.h>

#define SYSLOG_MAX  256
#define SYSLOG_LINE 100
typedef struct { int level; char msg[SYSLOG_LINE]; } slog_t;

static slog_t g_log[SYSLOG_MAX];
static int    g_head = 0;     // 下一个写入槽
static int    g_count = 0;    // 已记录条数 (<=SYSLOG_MAX)
static int    g_dirty = 0;    // 自上次 flush 以来是否有新增

// ---- 极小变参格式化 (仅覆盖所需转换符) ----
static int kvsnprintf(char* out, int sz, const char* fmt, va_list ap){
    int p = 0;
    while(*fmt && p < sz-1){
        if(*fmt != '%'){ out[p++] = *fmt++; continue; }
        fmt++;
        if(*fmt == 's'){
            const char* s = va_arg(ap, const char*); if(!s) s="(null)";
            while(*s && p < sz-1) out[p++] = *s++;
        } else if(*fmt=='d' || *fmt=='i'){
            int v = va_arg(ap,int); char b[12]; int n=k_itoa(v,b);
            for(int i=0;i<n && p<sz-1;i++) out[p++]=b[i];
        } else if(*fmt=='u'){
            unsigned v = va_arg(ap,unsigned); char b[12]; int n=0;
            if(v==0) b[n++]='0';
            while(v){ b[n++]='0'+(v%10); v/=10; }
            for(int i=0,j=n-1;i<j;i++,j--){ char c=b[i]; b[i]=b[j]; b[j]=c; }
            for(int i=0;i<n && p<sz-1;i++) out[p++]=b[i];
        } else if(*fmt=='x' || *fmt=='X'){
            unsigned v = va_arg(ap,unsigned); char b[12]; int n=0;
            const char* hx="0123456789abcdef";
            if(v==0) b[n++]='0';
            while(v){ b[n++]=hx[v&0xF]; v>>=4; }
            for(int i=0,j=n-1;i<j;i++,j--){ char c=b[i]; b[i]=b[j]; b[j]=c; }
            for(int i=0;i<n && p<sz-1;i++) out[p++]=b[i];
        } else if(*fmt=='c'){
            out[p++] = (char)va_arg(ap,int);
        } else if(*fmt=='%'){
            out[p++] = '%';
        } else {
            out[p++] = *fmt;
        }
        fmt++;
    }
    out[p] = 0; return p;
}

void syslog_init(void){
    g_head = 0; g_count = 0; g_dirty = 0;
}

void syslog(int level, const char* fmt, ...){
    va_list ap; va_start(ap, fmt);
    slog_t* e = &g_log[g_head];
    e->level = level;
    kvsnprintf(e->msg, sizeof(e->msg), fmt, ap);
    va_end(ap);
    g_head = (g_head + 1) % SYSLOG_MAX;
    if(g_count < SYSLOG_MAX) g_count++;
    g_dirty = 1;
}

int syslog_count(void){ return g_count; }

int syslog_read(int idx, int* level, char* buf, int bufsz){
    if(idx < 0 || idx >= g_count) return -1;
    int slot = (g_head - g_count + idx + SYSLOG_MAX*2) % SYSLOG_MAX;
    if(level) *level = g_log[slot].level;
    k_strncpy(buf, g_log[slot].msg, bufsz);
    return k_strlen(buf);
}

void syslog_flush(void){
    if(!g_dirty) return;
    vfs_mkdir("/", "/var", 0755);
    vfs_mkdir("/", "/var/log", 0755);
    int fd = vfs_open("/", "/var/log/messages", VFS_O_WRONLY|VFS_O_CREAT|VFS_O_TRUNC, 0644);
    if(fd < 0) return;
    static const char* lv[5] = {"INFO","WARN","ERRO","SECU","DBG"};
    // 整批写入: 过去每行调用一次 vfs_write, 而 vfs_write 每次都要读回并重写整个文件,
    // 256 行即 O(n^2) 次全文件重写 —— 而本函数由看门狗每秒调用一次。
    // 改为累积到分块缓冲后批量提交, 调用次数从数百降到个位数。
    static char buf[4096];
    int p = 0;
    for(int i=0;i<g_count;i++){
        int slot = (g_head - g_count + i + SYSLOG_MAX*2) % SYSLOG_MAX;
        // level 存在日志条目里, 属于可被外部写入的数据; 索引 5 元素表前必须校验,
        // 否则越界读到相邻内存当作字符串指针 -> 内核崩溃。
        int lvl = g_log[slot].level;
        if(lvl < 0 || lvl > 4) lvl = SYSLOG_INFO;
        const char* tag = lv[lvl];
        // 单行最长 1+4+1+1+(SYSLOG_LINE-1)+1 = 107 字节, 预留 170 保证一整行装得下。
        if(p > (int)sizeof(buf) - 170){ vfs_write(fd, buf, p); p = 0; }
        buf[p++]='['; while(*tag && p < (int)sizeof(buf)-1){ buf[p++]=*tag++; } buf[p++]=']'; buf[p++]=' ';
        const char* m = g_log[slot].msg;
        while(*m && p < (int)sizeof(buf)-2) buf[p++] = *m++;
        buf[p++]='\n';
    }
    if(p > 0) vfs_write(fd, buf, p);
    vfs_close(fd);
    g_dirty = 0;
}

void kpanic(const char* msg){
    syslog(SYSLOG_ERROR, "KPANIC: %s", msg);
    // 刻意不在此调用 syslog_flush(): 致命错误可能正来自 VFS/堆, 在 panic 路径上
    // 再进入这些子系统会以二次故障取代停机, 反而更难定位。串口与屏幕的寄存器/异常
    // 现场由 idt.c 负责输出, 那才是 panic 的诊断通道。
    // 单次 `hlt` 会被 NMI/SMI 唤醒, 随后执行原本末尾的 for(;;) 空转 (发热且不再停机)。
    // 必须循环重新关中断并停机, 使任何唤醒都立即再次休眠。
    for(;;) __asm__ volatile("cli; hlt");
}
