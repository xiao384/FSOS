// font_stub.h - 字体查询占位实现 (chrome_browser_complete T2.6)
//
// 为 X11 OpenFont/ListFonts 提供固定字体列表与占位字形, 使字体查询不失败,
// 缺失字形降级为空心方块 (复用既有 cjk 基础设施, 不新增字体文件)。
#ifndef FONT_STUB_H
#define FONT_STUB_H

#include <stdint.h>

#define FONT_STUB_MAX_FACES 8

// 列出可用字体名 (拉丁 + CJK 占位), 返回实际写入数量 (<= max, <= FONT_STUB_MAX_FACES)
int font_stub_list(char names[][64], int max);

// 查询字体度量 (ascent/descent/max_advance), 成功返回 0
int font_stub_metrics(const char* name, int* ascent, int* descent, int* max_advance);

// 取字形位图 (w*h 单字节灰度/二值), 缺失字形写占位方块; 成功返回 0
int font_stub_glyph(const char* name, uint32_t codepoint,
                    uint8_t* out_bitmap, int w, int h);

// 重置 (测试用)
void font_stub_reset(void);

#endif // FONT_STUB_H