// sysconf.h - 系统配置 (root 可修改, 持久化到磁盘)
//
// 配置区位于 layout.h 的 LBA_SYSCONF (内核之后, 镜像末尾之前),
// 与内核镜像区 (LBA 9..约 2538) 物理隔离 -> 修改配置绝不会破坏核心.
//
// 这是"root 可自由修改除核心外一切"的落点:
//   主题/壁纸/主机名/自动启动项 等均可由 root 通过终端或脚本改写并保存.
#ifndef SYSCONF_H
#define SYSCONF_H

#include <stdint.h>
#include "layout.h"   // LBA_SYSCONF, DISK_SECTORS

#define SYSCONF_MAGIC     0x50434653u   // 'PSFC'
#define SYSCONF_SECTORS   4             // 与 layout.h 守卫一致

// 主题: 0=经典蓝 1=暗色 2=墨绿
#define THEME_BLUE   0
#define THEME_DARK   1
#define THEME_GREEN  2

typedef struct {
    uint32_t magic;
    uint8_t  theme;        // THEME_*
    uint8_t  wallpaper;    // COL_* 索引 (壁纸色)
    uint8_t  autostart;    // 预留: 自动启动应用位掩码
    uint8_t  flags;        // 预留
    char     hostname[16];
    uint8_t  dev_app;      // 开发软件选择: 0=内置 DevStudio, 1=宿主 VSCode
    uint16_t disp_w;       // 分辨率偏好宽度 (0=未设置, 沿用引导默认)
    uint16_t disp_h;       // 分辨率偏好高度
    uint8_t  disp_bpp;     // 分辨率偏好位深 (0/32/16)
    uint8_t  disp_pad;     // 对齐保留
    uint8_t  ui_version;   // 0xA1 = valid appearance preferences
    uint8_t  ui_mode;      // 0=dark, 1=light
    uint8_t  ui_accent;    // 0..3
    uint8_t  ui_effects;   // bit0=animation, bit1=reduced motion, bit2=transparency
    uint8_t  dock_version; // 0xD1 = valid ordered pinned application IDs
    uint8_t  dock_count;
    uint8_t  dock_apps[16];
    // pad[0..1] = UI 缩放千分比 (1000/1250/1500/2000; 0=未设置按 1000)。
    // 用两个 uint8_t 存储避免对齐填充, 保持 sysconf_t 512B ABI 与所有字段偏移不变。
    uint8_t  ui_scale_lo;
    uint8_t  ui_scale_hi;
    uint8_t  pad[453];     // 包含尾部对齐后恰好一个 512 字节扇区
} sysconf_t;

// 开发软件选择
#define DEV_APP_DEVSTUDIO 0
#define DEV_APP_VSCODE    1

// 加载: 从磁盘读; 无有效魔数则写入默认配置并保存.
void     sysconf_load(void);
// 当前配置 (加载后有效)
sysconf_t* sysconf(void);
// 持久化到磁盘, 返回 0 成功
int      sysconf_save(void);
// 显示偏好保存失败时恢复内存中的原值，不影响其他设置。
int      sysconf_save_disp(uint16_t w, uint16_t h, uint8_t bpp);
int      sysconf_save_ui(uint8_t mode, uint8_t accent, uint8_t effects);
// UI 缩放千分比: 0=未设置(按1000), 1000/1250/1500/2000。写失败回滚。
int      sysconf_ui_scale(void);
int      sysconf_save_ui_scale(int permille);
// Ordered app IDs 0..15, unique; failed writes restore the previous preference.
int      sysconf_save_dock(const uint8_t* apps, int count);
// 开发软件选择读写
int      sysconf_dev_app(void);
void     sysconf_set_dev_app(int v);
void     sysconf_set_disp(uint16_t w, uint16_t h, uint8_t bpp);
uint16_t sysconf_disp_w(void);
uint16_t sysconf_disp_h(void);
uint8_t  sysconf_disp_bpp(void);

#endif // SYSCONF_H
