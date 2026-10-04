// legacy_compat.h - 已删除 (死代码, 见 legacy_compat.c 顶部说明)
//
// 原内容声明了旧 gui.h API (gui_title_bar/gui_button/gui_textbox/
// gui_dialog_confirm/gui_dialog_alert) 的另一套签名, 与 gui.h:18-31 冲突。
// 全仓库无任何 #include "legacy_compat.h" 的调用方, 保留声明只会继续误导读者,
// 故一并移除; 文件仅为占位保留, 不再声明任何符号。
#ifndef LEGACY_COMPAT_H
#define LEGACY_COMPAT_H

typedef int legacy_compat_header_removed_placeholder_t;

#endif // LEGACY_COMPAT_H
