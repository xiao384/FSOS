# Chrome 资源目录

本目录存放内置 Google Chrome 的本体、依赖库与资源文件。

## 当前状态 (P0)

资源暂缺, 仅含版本清单 `version.json`。构建不因资源暂缺而失败;
`chrome.c` 能力位门控检测到缺失后降级到原生浏览器 `browser.c`。

## 资源填充计划 (P1-P5)

- `chrome` — Chrome 本体二进制 (Linux x86_64, 静态 PIE)
- `libs/` — 依赖库 (libc, libpthread, libdl 等)
- `resources/` — Chrome 资源文件 (图标、字体、locale 等)
- `version.json` — 版本清单 (发行名称/版本/目标架构/最小能力位)

## 用户配置持久化

- 配置路径: `/home/user/.config/chrome` (系统只提供路径, 不写入内容)
- 数据路径: `/home/user/.local/share/chrome` (同上)