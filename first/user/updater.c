// updater.c - 更新器实现 (gui_full_upgrade Phase 17)
//
// 诚实性说明 (勿改回"假装成功"):
//   9 阶段状态机里只有【沙盒准入】是真正实现的 (updater_install 入口)。
//   版本查询 / 下载 / 签名校验 / 备份 / 回滚 / 安装落盘都没有可用的实现基础:
//     * 无版本清单来源 (无远端 manifest, 无系统版本库);
//     * 无 TLS 与签名基础设施 (crypto.h 只有 XTEA 对称加解密, 无公钥/哈希/密钥库);
//     * 无版本化备份区与原子切换机制, 无包解包/注册表。
//   因此这些函数一律返回失败 (绝不返回"成功"), 也绝不报告未发生的进度。
#include "updater.h"
#include "sandbox_core.h"
#include "platform/platform.h"
#include <string.h>

// 备份文件约定位置 (回滚实装时使用; VFS 中 /var 由 vfs_init 创建)
#define UPDATER_BACKUP_PATH "/var/updater_backup.img"

static update_stage_t g_stage = STAGE_CHECK;

update_stage_t updater_get_stage(void) { return g_stage; }

// 版本检查: 返回 1=有新版本, 0=已是最新, -1=失败
int updater_check_version(const char* current, char* latest, int latest_size) {
    if (!current || !latest || latest_size <= 0) return -1;
    latest[0] = 0;      // 失败时不留下"最新版本=当前版本"这种误导性内容
    // 未实现: 没有版本清单可查。旧实现把 current 原样拷进 latest 并返回 0,
    // 等于宣称"已是最新版本", 属于伪造结论。
    return -1;
}

// 下载 (progress_cb: 0..100)
int updater_download(const char* url, const char* dst, void (*progress_cb)(int)) {
    (void)url; (void)dst; (void)progress_cb;
    // 未实现: 内核有 net_wget() 可做 HTTP GET, 但在 updater_verify() 无法校验
    // 完整性与真实性之前, 下载未经验证的更新包只会放大风险; 且本函数没有可用的
    // 落盘通道 (platform_save_file 未实现)。旧实现无视 URL 直接回调 100% 是纯伪造。
    // 这里连 progress_cb 都不调用: 没有发生的进度不许上报。
    return -1;
}

// 校验签名: 返回 0=校验通过, -1=失败/未实现
int updater_verify(const char* path, const char* signature) {
    (void)path; (void)signature;
    // 未实现: 没有签名校验基础设施 (无公钥、无哈希、无受信任密钥库)。
    // 旧实现无条件返回 1 —— "校验永远通过"会让调用方以为包已被验证, 是最危险的一类伪造。
    return -1;
}

// 备份当前版本: 返回 0=成功, -1=失败/未实现
int updater_backup(const char* backup_path) {
    (void)backup_path;
    // 未实现: 没有版本化备份区/原子切换机制, 无法备份当前系统
    return -1;
}

// 回滚: 返回 0=成功, -1=失败/未实现
int updater_rollback(const char* backup_path) {
    (void)backup_path;
    // 未实现: 没有备份来源可回滚 (见 updater_backup)
    return -1;
}

// 安装: 返回 0=成功, -1=失败 (被沙盒拒绝/待确认, 或安装本体未实现)
int updater_install(const char* package_path) {
    if (!package_path || package_path[0] == 0) return -1;

#if FSOS_SANDBOX_ENABLED
    // 唯一的沙盒准入插入点: STAGE_INSTALL 入口
    sandbox_package_t pkg;
    memset(&pkg, 0, sizeof(pkg));
    sandbox_str_copy(pkg.id, sizeof(pkg.id), package_path);
    sandbox_str_copy(pkg.source, sizeof(pkg.source), "network");
    sandbox_str_copy(pkg.path, sizeof(pkg.path), package_path);

    if (sandbox_is_available()) {
        sandbox_admit_decision_t decision;
        if (sandbox_admit(&pkg, &decision)) {
            if (decision.result == SANDBOX_ADMIT_DENY) {
                platform_notify("Software denied: sandbox verdict harmful");
                return -1;
            }
            if (decision.result == SANDBOX_ADMIT_CONFIRM) {
                // 待用户确认 != 允许: 未经显式确认就安装等于静默放行
                // (显式确认通道: sandbox_bypass_request 成功后才可继续)
                platform_notify("Software needs explicit confirmation; install aborted");
                return -1;
            }
            // ALLOW: 只有"完整且无害"的结论才可能走到这里
        } else {
            sandbox_admit_degraded(&pkg);
            platform_notify("Sandbox unavailable: admission degraded (audited)");
        }
    } else {
        sandbox_admit_degraded(&pkg);
    }
#else
    // 沙盒关闭: 准入代码不编译 (设计文档: 关闭时行为与现状一致, 即不阻断准入)。
    // 注意这只影响"准入门", 不代表安装本体已经实现。
#endif

    // 安装本体 (解包/落盘/注册) 未实现: 此处返回 0 就是伪造成功
    platform_notify("Package installation is not implemented");
    return -1;
}

// 完整流程: check → download → verify → backup → install → verify_install
// 返回 0=全流程成功, -1=失败 (失败阶段见 updater_get_stage)
int updater_run(const char* url, const char* signature) {
    if (!url || url[0] == 0) { g_stage = STAGE_FAILED; return -1; }

    char local[128];
    local[0] = 0;

    // 逐阶段推进: 任一阶段失败即停在失败阶段, 绝不跳过阶段伪造 STAGE_DONE。
    // (当前阶段实现状况见各函数注释; 实装一个阶段, 流程自然就往前走一步。)
    g_stage = STAGE_CHECK;
    if (updater_check_version("", local, sizeof(local)) != 1) {
        g_stage = STAGE_FAILED;
        return -1;
    }

    g_stage = STAGE_DOWNLOAD;
    if (updater_download(url, local, 0) != 0) {
        g_stage = STAGE_FAILED;
        return -1;
    }

    g_stage = STAGE_VERIFY;
    if (updater_verify(local, signature) != 0) {
        g_stage = STAGE_FAILED;
        return -1;
    }

    g_stage = STAGE_BACKUP;
    if (updater_backup(UPDATER_BACKUP_PATH) != 0) {
        g_stage = STAGE_FAILED;
        return -1;
    }

    // 沙盒准入在 updater_install 入口执行 (不再用 URL 冒充包路径重复准入)
    g_stage = STAGE_INSTALL;
    if (updater_install(local) != 0) {
        g_stage = STAGE_FAILED;
        return -1;
    }

    g_stage = STAGE_VERIFY_INSTALL;
    // 安装后校验同样未实现: 没有校验通过就不许报告成功
    g_stage = STAGE_FAILED;
    return -1;
}
