// chrome_env.h - Chrome 版本/架构匹配校验接口
//
// 读取版本清单并与运行支撑能力比对, 不匹配即标记不可运行并降级 (spec 6.4-2, 4.5-7)。
// P0 阶段资源暂缺, chrome_env_check 返回 match=0。
#ifndef CHROME_ENV_H
#define CHROME_ENV_H

#include "linux_caps.h"

typedef struct {
    int  match;          /* 1=版本/架构与能力位匹配, 0=不匹配或资源暂缺 */
    int  caps_match;     /* 能力位是否满足版本清单要求 */
    int  arch_match;     /* 目标架构是否匹配 */
    int  assets_ok;      /* T6.4: 本体/依赖资产是否存在 (0=缺失) */
    char reason[128];    /* 不匹配原因 (可读文案) */
} chrome_env_result_t;

// 校验版本清单与运行支撑能力, 填入 result
void chrome_env_check(chrome_env_result_t* out);

#endif // CHROME_ENV_H