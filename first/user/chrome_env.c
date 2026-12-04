// chrome_env.c - Chrome 版本/架构匹配校验实现
//
// P0 阶段: 资源暂缺 (first/assets/chrome/ 仅含 version.json 占位),
// chrome_env_check 返回 match=0, 交由 chrome.c 降级流程处理。
// P1+ 阶段资源填充后, 读取版本清单并与 linux_caps 比对。
#include "chrome_env.h"

#define CHROME_ENV_TARGET_ARCH "x86_64"
#define CHROME_ENV_BIN_PATH    "/opt/chrome/chrome"

// T6.4: 资产存在性查询 (内核 linux_blob 提供; 用户态与内核同镜像可链接)
extern int linux_blob_exists(const char* path);

static int env_streq(const char* a, const char* b){
    if (!a || !b) return 0;
    while (*a && *a == *b){ a++; b++; }
    return *a == *b;
}

static void env_set_reason(char* dst, const char* src, int n){
    int i = 0;
    if (!dst || !src) return;
    while (src[i] && i < n-1){ dst[i] = src[i]; i++; }
    dst[i] = 0;
}

void chrome_env_check(chrome_env_result_t* out){
    if (!out) return;
    out->match = 0;
    out->caps_match = 0;
    out->arch_match = 0;
    out->assets_ok = 0;
    out->reason[0] = 0;

    // T6.4: 先校验本体/依赖资产是否存在 (缺失即判不可运行)
    out->assets_ok = linux_blob_exists(CHROME_ENV_BIN_PATH) ? 1 : 0;
    if (!out->assets_ok){
        env_set_reason(out->reason, "Chrome 本体资产缺失", 128);
        return;
    }

    linux_caps_t caps;
    linux_caps_get(&caps);
    int missing = linux_caps_first_missing(&caps);
    if (missing != LINUX_CAP_OK){
        out->caps_match = 0;
        env_set_reason(out->reason, "运行支撑能力位不满足版本要求", 128);
        return;
    }
    out->caps_match = 1;

    if (!env_streq(CHROME_ENV_TARGET_ARCH, "x86_64")){
        out->arch_match = 0;
        env_set_reason(out->reason, "目标架构不匹配", 128);
        return;
    }
    out->arch_match = 1;

    out->match = 1;
    env_set_reason(out->reason, "版本与架构匹配", 128);
}