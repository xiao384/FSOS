// config.c - 系统配置实现 (见 config.h)
#include "config.h"
#include "kutil.h"
#include "vfs.h"
#include "syslog.h"

#define CFG_MAX 48
#define CFG_K   32
#define CFG_V   64
static char g_k[CFG_MAX][CFG_K];
static char g_v[CFG_MAX][CFG_V];
static int  g_n = 0;

static void cfg_persist(void){
    vfs_mkdir("/", "/etc", 0755);
    int fd = vfs_open("/", "/etc/fsos.conf", VFS_O_WRONLY|VFS_O_CREAT|VFS_O_TRUNC, 0644);
    if(fd < 0) return;
    for(int i=0;i<g_n;i++){
        char line[CFG_K+CFG_V+4]; int p=0;
        const char* k=g_k[i]; while(*k && p<CFG_K) line[p++]=*k++;
        line[p++]='=';
        const char* v=g_v[i]; while(*v && p<(int)sizeof(line)-2) line[p++]=*v++;
        line[p++]='\n'; line[p]=0;
        vfs_write(fd, line, p);
    }
    vfs_close(fd);
}

void config_init(void){
    g_n = 0;
    vfs_mkdir("/", "/etc", 0755);
    int fd = vfs_open("/", "/etc/fsos.conf", VFS_O_RDONLY, 0);
    if(fd >= 0){
        char buf[768]; int got=0;
        while(got < (int)sizeof(buf)-1){
            int r = (int)vfs_read(fd, buf+got, sizeof(buf)-1-got);
            if(r <= 0) break;
            got += r;
        }
        vfs_close(fd);
        buf[got]=0;
        int i=0;
        while(i<got && g_n<CFG_MAX){
            while(i<got && (buf[i]=='\n'||buf[i]=='\r'||buf[i]==' '||buf[i]=='\t')) i++;
            if(i>=got) break;
            int ks=i; while(i<got && buf[i]!='=' && buf[i]!='\n') i++;
            if(i>=got || buf[i]!='='){ while(i<got && buf[i]!='\n') i++; continue; }
            int ke=i; i++;
            int vs=i; while(i<got && buf[i]!='\n') i++;
            int ve=i;
            int kl=ke-ks; if(kl>=CFG_K) kl=CFG_K-1; k_memcpy(g_k[g_n], buf+ks, kl); g_k[g_n][kl]=0;
            int vl=ve-vs; if(vl>=CFG_V) vl=CFG_V-1; k_memcpy(g_v[g_n], buf+vs, vl); g_v[g_n][vl]=0;
            g_n++;
        }
    }
    // 默认配置 (磁盘缺失时播种)
    if(g_n == 0){
        const char* dk[] = {"autologin","theme_mode","watchdog_enabled","encryption","log_level"};
        const char* dv[] = {"1","0","1","0","3"};
        for(int i=0;i<5 && g_n<CFG_MAX;i++){
            k_strncpy(g_k[g_n], dk[i], CFG_K);
            k_strncpy(g_v[g_n], dv[i], CFG_V);
            g_n++;
        }
        cfg_persist();
    }
    syslog(SYSLOG_INFO, "config: loaded %d keys", g_n);
}

const char* config_get(const char* key){
    for(int i=0;i<g_n;i++) if(k_strcmp(g_k[i],key)==0) return g_v[i];
    return 0;
}
int config_get_int(const char* key, int def){
    const char* v = config_get(key);
    if(!v || !*v) return def;
    int s=0, neg=0, i=0;
    if(v[0]=='-'){ neg=1; i=1; }
    if(v[i]<'0'||v[i]>'9') return def;
    while(v[i]>='0'&&v[i]<='9'){ s=s*10+(v[i]-'0'); i++; }
    return neg?-s:s;
}
int config_get_bool(const char* key, int def){
    const char* v = config_get(key);
    if(!v) return def;
    return (v[0]=='1'||v[0]=='t'||v[0]=='T'||v[0]=='y'||v[0]=='Y');
}
static int cfg_len(const char* s){ int n=0; if(s) while(s[n]) n++; return n; }

int config_set(const char* key, const char* val){
    if(!key || !val) return -1;   // 防御: 空指针会在 k_strcmp/k_strncpy 中直接崩溃
    // k_strncpy 会静默截断 (键 31 / 值 63). 截断本身是内存安全的, 但会让调用方
    // 以为写入成功而实际存了半截 —— 至少要让它在日志里可见。
    if(cfg_len(key) >= CFG_K)
        syslog(SYSLOG_WARN, "config: key truncated to %d chars", CFG_K-1);
    if(cfg_len(val) >= CFG_V)
        syslog(SYSLOG_WARN, "config: value truncated to %d chars", CFG_V-1);
    for(int i=0;i<g_n;i++){
        if(k_strcmp(g_k[i],key)==0){
            k_strncpy(g_v[i], val, CFG_V);
            cfg_persist();
            syslog(SYSLOG_INFO, "config: %s=%s", key, val);
            return 0;
        }
    }
    if(g_n < CFG_MAX){
        k_strncpy(g_k[g_n], key, CFG_K);
        k_strncpy(g_v[g_n], val, CFG_V);
        g_n++; cfg_persist();
        syslog(SYSLOG_INFO, "config: %s=%s", key, val);
        return 0;
    }
    return -1;
}
int config_set_int(const char* key, int v){
    char b[16]; k_itoa(v, b);
    return config_set(key, b);
}
int config_count(void){ return g_n; }
const char* config_key(int i){ return (i>=0 && i<g_n)? g_k[i] : 0; }
const char* config_val(int i){ return (i>=0 && i<g_n)? g_v[i] : 0; }
