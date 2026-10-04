// legacy_compat.c - 已删除 (死代码, 且与 gui.c 符号冲突)
//
// 删除原因:
//   1) 本文件定义的 gui_title_bar/gui_button/gui_textbox/gui_dialog_confirm 与
//      gui.c:8-62 的同名函数签名不同 (旧 gui.h API vs 新组件 API), 而 CMakeLists.txt
//      用 file(GLOB ... user/*.c) 把两个文件都编进内核, 于是内核链接长期依赖
//      first/CMakeLists.txt:41 的 -Wl,--allow-multiple-definition 才能通过,
//      最终采用哪一份只取决于链接顺序(按字母序 gui.c 在前), 属于真实的重复符号隐患。
//   2) 全仓库没有任何文件 #include "legacy_compat.h", 也没有任何调用方使用旧签名
//      (gui_title_bar(5 参)/gui_textbox(6 参)/gui_dialog_confirm(2 参)/gui_dialog_alert);
//      现存的 gui_* 调用 (app.c:402,479 / taskmgr.c:191,208) 全部匹配 gui.h 的新签名。
//   3) 其实现本身也不可用: gui_dialog_confirm 不绘制任何内容直接 return 1,
//      gui_dialog_alert 是空函数 —— 一旦真被调用就是静默的错误行为。
//
// 因此这里只保留说明, 不再提供任何定义; 删除本文件与 legacy_compat.h 后,
// first/CMakeLists.txt 的 --allow-multiple-definition 里这一处冲突即可消除
// (该链接选项是否整体移除仍由 CMakeLists.txt 的维护者决定)。
//
// 保留一个空声明以避免"空翻译单元"(ISO C 要求至少一个声明):
typedef int legacy_compat_removed_dead_code_placeholder_t;
