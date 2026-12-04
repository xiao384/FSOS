// Official Visual Studio Code compatibility status; no installed editor yet.
#ifndef VSCODE_H
#define VSCODE_H
#include <stdint.h>

void vscode_open(void);
void vscode_close(void);
// Records an unavailable open request only; never reads or writes the file.
void vscode_open_file_in(const char* name, uint32_t dir);
void vscode_draw(int x, int y, int w, int h);
int  vscode_key(int k);                 // 返回 1 表示已消费
int  vscode_take_skip(void);            // VSCode 不启动全屏程序, 恒为 0

#endif // VSCODE_H
