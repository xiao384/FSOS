// kutil.h - 内核内极小字符串/内存工具 (freestanding, 无 libc 依赖)
#ifndef KUTIL_H
#define KUTIL_H
#include <stdint.h>
#include <stddef.h>

static inline int k_strlen(const char* s){ int n=0; if(s) while(s[n]) n++; return n; }
static inline int k_strcmp(const char* a, const char* b){
    if(!a||!b) return (a==b)?0:1;
    while(*a && *a==*b){ a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}
static inline int k_strncmp(const char* a, const char* b, int n){
    for(int i=0;i<n;i++){ if(a[i]!=b[i]) return (int)(unsigned char)a[i]-(int)(unsigned char)b[i]; if(!a[i]) return 0; }
    return 0;
}
static inline void k_strncpy(char* d, const char* s, int n){
    int i=0; for(; i<n-1 && s && s[i]; i++) d[i]=s[i]; if(n>0) d[i]=0;
}
static inline void k_memcpy(void* d, const void* s, int n){
    uint8_t* p=(uint8_t*)d; const uint8_t* q=(const uint8_t*)s;
    for(int i=0;i<n;i++) p[i]=q[i];
}
static inline void k_memset(void* d, int v, int n){
    uint8_t* p=(uint8_t*)d; for(int i=0;i<n;i++) p[i]=(uint8_t)v;
}
static inline int k_memcmp(const void* a, const void* b, int n){
    const uint8_t* p=(const uint8_t*)a; const uint8_t* q=(const uint8_t*)b;
    for(int i=0;i<n;i++) if(p[i]!=q[i]) return (int)p[i]-(int)q[i];
    return 0;
}
// 十进制整数 -> 字符串, 返回长度
static inline int k_itoa(int v, char* buf){
    char t[12]; int n=0, neg=0;
    if(v<0){ neg=1; v=-v; }
    do { t[n++]='0'+(v%10); v/=10; } while(v);
    if(neg) t[n++]='-';
    for(int i=0,j=n-1;i<j;i++,j--){ char c=t[i]; t[i]=t[j]; t[j]=c; }
    for(int i=0;i<n;i++) buf[i]=t[i];
    buf[n]=0; return n;
}
#endif // KUTIL_H
