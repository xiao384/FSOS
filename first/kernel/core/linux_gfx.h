// linux_gfx.h - 图形输出 shim (P4)
//
// 将 Chrome 表面呈现到 FSOS 窗口系统 (对接 gfx.c)。
// 协议选择 (X11/Wayland/自建表面协议) 保留为独立扩展接口,
// 本模块提供表面创建/呈现/销毁的基础能力。
#ifndef LINUX_GFX_H
#define LINUX_GFX_H

#include <stdint.h>

// 图形输出是否可用 (1=可用, 0=不可用)
int  linux_gfx_available(void);

// 创建表面: width x height 像素, 成功返回 0 并把表面句柄存入 *out
// 错误: -EINVAL(尺寸越界) -ENOMEM(内存不足) -ENODEV(无可用图形设备)
int  linux_gfx_create_surface(int width, int height, void** out);

// 呈现表面: 将 pixels (RGBA, 4 字节/像素) 绘制到 FSOS 帧缓冲
void linux_gfx_present(void* surface, const void* pixels, int width, int height);

// 销毁表面, 释放资源
void linux_gfx_destroy(void* surface);

#endif // LINUX_GFX_H