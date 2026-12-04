// Official Visual Studio Code compatibility status. No editor/runtime fallback.
#include "vscode.h"
#include "cjk.h"
#include "gfx.h"
#include "theme_api.h"
#include "window.h"
#include "kb.h"
#include "filesys.h"

static char requested_file[FS_NAME_SZ];
static int scroll_row, visible_rows = 8;

void vscode_open(void) { requested_file[0] = 0; scroll_row = 0; }
void vscode_close(void) { vscode_open(); }
void vscode_open_file_in(const char* name, uint32_t dir) {
    (void)dir;
    int i = 0;
    if (name) while (name[i] && i < FS_NAME_SZ - 1) { requested_file[i] = name[i]; i++; }
    requested_file[i] = 0;
    scroll_row = 0;
}

static int row_count(void) { return requested_file[0] ? 10 : 8; }
static int max_scroll(void) {
    int n = row_count() - visible_rows;
    return n > 0 ? n : 0;
}
int vscode_key(int k) {
    if (k == KEY_ESC) return GUI_KEY_CLOSE;
    if (k == KEY_UP) scroll_row--;
    else if (k == KEY_DOWN) scroll_row++;
    else if (k == KEY_PGUP) scroll_row -= visible_rows;
    else if (k == KEY_PGDN) scroll_row += visible_rows;
    else if (k == KEY_HOME) scroll_row = 0;
    else if (k == KEY_END) scroll_row = max_scroll();
    else return 0;
    if (scroll_row < 0) scroll_row = 0;
    if (scroll_row > max_scroll()) scroll_row = max_scroll();
    return 1;
}
int vscode_take_skip(void) { return 0; }

void vscode_draw(int x, int y, int w, int h) {
    if (w <= 0 || h <= 0) return;
    uint8_t bg = theme_get_color_idx(COLOR_BG);
    uint8_t fg = theme_get_color_idx(COLOR_FG);
    uint8_t soft = theme_get_color_idx(COLOR_FG_SOFT);
    uint8_t accent = theme_get_color_idx(COLOR_ACCENT);
    gfx_fill_idx(x, y, x + w - 1, y + h - 1, bg);
    int line = theme_get_font_h(FONT_TOKEN_BODY) + 8;
    if (line < 20) line = 20;
    visible_rows = (h - 8) / line;
    if (visible_rows < 1) visible_rows = 1;
    if (scroll_row > max_scroll()) scroll_row = max_scroll();
    const char* rows[10] = {
        "Visual Studio Code",
        "NOT INSTALLED / NOT RUNNABLE",
        "兼容准备中，原版暂不能运行。",
        "此窗口是状态页，不是代码编辑器。",
        "FSOS 正在逐步兼容 Linux。",
        "图形与运行环境尚未完成。",
        "官方产品：code.visualstudio.com",
        "上下键滚动 · Esc 关闭",
        "文件尚未打开：",
        requested_file
    };
    // A file-open request must be visible before explanatory details.
    if (requested_file[0]) {
        rows[3] = "文件尚未打开："; rows[4] = requested_file;
        rows[5] = "此窗口是状态页，不是代码编辑器。";
        rows[6] = "FSOS 正在逐步兼容 Linux。";
        rows[7] = "图形与运行环境尚未完成。";
        rows[8] = "官方产品：code.visualstudio.com";
        rows[9] = "上下键滚动 · Esc 关闭";
    }
    for (int r = 0; r < visible_rows && r + scroll_row < row_count(); r++) {
        int index = r + scroll_row;
        int yy = y + 4 + r * line;
        if (yy + theme_get_font_h(FONT_TOKEN_BODY) > y + h) break;
        cjk_ui_text_ellipsis(x + 8, yy, rows[index], w > 16 ? w - 16 : 0,
                             index < 2 ? accent : (index == 2 ? fg : soft), bg);
    }
}
