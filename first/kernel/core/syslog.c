// syslog.c - 内核日志/审计实现 (见 syslog.h)
#include "syslog.h"
#include "kutil.h"
#include "vfs.h"
#include "diag_dump.h"
#include <stdarg.h>
#include <string.h>

extern uint32_t get_ticks(void);
extern int sched_current_pid(void);

typedef syslog_entry_t slog_t;

static syslog_entry_t g_ring[SYSLOG_RING_CAPACITY];
static syslog_entry_t g_sec[SYSLOG_SEC_CAPACITY];
static int    g_head = 0;
static int    g_count = 0;
static int    g_sec_head = 0;
static int    g_sec_count = 0;
static uint32_t g_seq = 0;
static int    g_dirty = 0;
static char   g_mod[SYSLOG_MOD_LEN] = "krnl";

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

static void ring_write(syslog_entry_t* ring, int cap, int* head, int* count,
                       const syslog_entry_t* entry) {
    ring[*head] = *entry;
    *head = (*head + 1) % cap;
    if (*count < cap) (*count)++;
}

static void ring_at(const syslog_entry_t* ring, int cap, int head, int count,
                    int idx, syslog_entry_t* out) {
    int slot = (head - count + idx + cap * 2) % cap;
    *out = ring[slot];
}

void syslog_init(void){
    g_head = 0; g_count = 0;
    g_sec_head = 0; g_sec_count = 0;
    g_seq = 0; g_dirty = 0;
    g_mod[0] = 'k'; g_mod[1] = 'r'; g_mod[2] = 'n'; g_mod[3] = 'l'; g_mod[4] = 0;
}

void syslog_mod_set(const char* mod) {
    if (!mod) return;
    int i = 0;
    for (; mod[i] && i < SYSLOG_MOD_LEN - 1; i++) g_mod[i] = mod[i];
    g_mod[i] = 0;
}

void syslog(int level, const char* fmt, ...){
    syslog_entry_t e;
    va_list ap; va_start(ap, fmt);
    e.ts_us = (uint64_t)get_ticks() * 1000u;
    e.seq = ++g_seq;
    e.level = (uint16_t)level;
    e.cpu = 0;
    e.pid = sched_current_pid();
    int i = 0;
    for (; g_mod[i] && i < SYSLOG_MOD_LEN - 1; i++) e.mod[i] = g_mod[i];
    e.mod[i] = 0;
    kvsnprintf(e.msg, sizeof(e.msg), fmt, ap);
    va_end(ap);
    ring_write(g_ring, SYSLOG_RING_CAPACITY, &g_head, &g_count, &e);
    if (level == SYSLOG_SECURITY)
        ring_write(g_sec, SYSLOG_SEC_CAPACITY, &g_sec_head, &g_sec_count, &e);
    g_dirty = 1;
}

int syslog_count(void){ return g_count; }

int syslog_security_count(void){ return g_sec_count; }

size_t syslog_bss_bytes(void) {
    return sizeof(g_ring) + sizeof(g_sec);
}

int syslog_read(int idx, int* level, char* buf, int bufsz){
    if(idx < 0 || idx >= g_count) return -1;
    syslog_entry_t e;
    ring_at(g_ring, SYSLOG_RING_CAPACITY, g_head, g_count, idx, &e);
    if(level) *level = e.level;
    k_strncpy(buf, e.msg, bufsz);
    return k_strlen(buf);
}

int syslog_read_ex(int idx, unsigned level_mask, const char* mod, syslog_entry_t* out) {
    if (!out || idx < 0) return 0;
    // SEC 保留环: level_mask 只含 SECURITY 且未指定模块时读取独立副本。
    if (level_mask == (1u << SYSLOG_SECURITY) && (!mod || !*mod)) {
        if (idx >= g_sec_count) return 0;
        ring_at(g_sec, SYSLOG_SEC_CAPACITY, g_sec_head, g_sec_count, idx, out);
        return 1;
    }
    int seen = 0;
    for (int i = 0; i < g_count; i++) {
        syslog_entry_t e;
        ring_at(g_ring, SYSLOG_RING_CAPACITY, g_head, g_count, i, &e);
        if (level_mask && !((1u << e.level) & level_mask)) continue;
        if (mod && *mod) {
            int match = 1;
            for (int k = 0; k < SYSLOG_MOD_LEN; k++) {
                if (e.mod[k] != mod[k]) { match = 0; break; }
                if (e.mod[k] == 0) break;
            }
            if (!match) continue;
        }
        if (seen == idx) { *out = e; return 1; }
        seen++;
    }
    return 0;
}

void syslog_flush(void){
    if(!g_dirty) return;
    vfs_mkdir("/", "/var", 0755);
    vfs_mkdir("/", "/var/log", 0755);
    int fd = vfs_open("/", "/var/log/messages", VFS_O_WRONLY|VFS_O_CREAT|VFS_O_TRUNC, 0644);
    if(fd < 0) return;
    static const char* lv[5] = {"INFO","WARN","ERRO","SECU","DBG"};
    static char buf[4096];
    int p = 0;
    for(int i=0;i<g_count;i++){
        syslog_entry_t e;
        ring_at(g_ring, SYSLOG_RING_CAPACITY, g_head, g_count, i, &e);
        int lvl = e.level;
        if(lvl < 0 || lvl >= SYSLOG_LEVELS) lvl = SYSLOG_INFO;
        const char* tag = lv[lvl];
        if(p > (int)sizeof(buf) - 120){ vfs_write(fd, buf, p); p = 0; }
        buf[p++]='['; while(*tag && p < (int)sizeof(buf)-1){ buf[p++]=*tag++; } buf[p++]=']'; buf[p++]=' ';
        const char* m = e.msg;
        while(*m && p < (int)sizeof(buf)-2) buf[p++] = *m++;
        buf[p++]='\n';
    }
    if(p > 0) vfs_write(fd, buf, p);
    vfs_close(fd);
    g_dirty = 0;
}

void kpanic(const char* msg){
    syslog(SYSLOG_ERROR, "KPANIC: %s", msg);
    dump_panic(msg, 0, 0, 0, 0, 0);
    for(;;) __asm__ volatile("cli; hlt");
}