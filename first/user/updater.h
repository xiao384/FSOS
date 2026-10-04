// updater.h - 更新器接口 (gui_full_upgrade Phase 17)
//
// 诚实性契约 (与 updater.c 一致, 勿写成做不到的承诺):
//   * 当前**只有沙盒准入**真正实现 (在 updater_install 入口, 受 FSOS_SANDBOX_ENABLED 控制);
//   * 版本查询/下载/签名校验/备份/回滚/安装落盘均**未实现**, 一律返回失败:
//       -1 = 失败 (含"未实现"), updater_check_version 的 1/0 语义见下;
//   * 没有任何"已签名/已验证更新"的能力 (无公钥/哈希/密钥库), 不得宣称更新经过验证;
//   * 绝不上报未发生的进度, 也绝不把 no-op 报成成功。
#ifndef UPDATER_H
#define UPDATER_H

// ---- 更新阶段 ----
typedef enum {
    STAGE_CHECK = 0,
    STAGE_DOWNLOAD,
    STAGE_VERIFY,
    STAGE_BACKUP,
    STAGE_INSTALL,
    STAGE_VERIFY_INSTALL,
    STAGE_ROLLBACK,
    STAGE_DONE,
    STAGE_FAILED,
} update_stage_t;

// 版本检查: 返回 1=有新版本, 0=已是最新, -1=失败(当前: 未实现, 且 latest 置空)
int updater_check_version(const char* current, char* latest, int latest_size);

// 下载 (progress_cb: 0..100)
// 返回 0=成功, -1=失败(当前: 未实现, 且不会调用 progress_cb)
int updater_download(const char* url, const char* dst, void (*progress_cb)(int));

// 校验签名: 返回 0=通过, -1=失败(当前: 未实现 —— 恒失败, 绝不假装通过)
int updater_verify(const char* path, const char* signature);

// 备份当前版本: 返回 0=成功, -1=失败(当前: 未实现)
int updater_backup(const char* backup_path);

// 安装: 返回 0=成功, -1=失败
// 入口先做沙盒准入 (FSOS_SANDBOX_ENABLED=1 时): DENY/待确认(INCOMPLETE·SUSPICIOUS) 均返回 -1;
// 安装本体 (解包/落盘/注册) 当前未实现, 故即使准入 ALLOW 也返回 -1。
int updater_install(const char* package_path);

// 回滚: 返回 0=成功, -1=失败(当前: 未实现)
int updater_rollback(const char* backup_path);

// 完整流程: check → download → verify → backup → install → verify_install
// 返回 0=全流程成功, -1=失败; 失败停在哪个阶段由 updater_get_stage() 如实反映
// (当前因各阶段未实现, 必然停在 STAGE_CHECK 并返回 STAGE_FAILED)
int updater_run(const char* url, const char* signature);

// 获取当前阶段
update_stage_t updater_get_stage(void);

#endif // UPDATER_H
