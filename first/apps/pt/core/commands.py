# ============================================================
# commands.py - 命令解析与分发
# 由 _upstream/commands.py 改造: 保留原有命令集合, 新增包管理命令,
# 并把 auto-output 的别名统一为小写 (原实现只认 Auto-output)。
# ============================================================
from core.config import config

history_cmd = []

# 可执行的命令
# 说明: reboot / drivers / whoami / hostname / cat 为系统终端补齐的命令,
#       把 krn 桥已暴露的内核能力接进 Better terminal (宿主机下会给出降级提示)。
AGREE_RUN = [
    'help', 'message', 'turn_off_system', 'echo', 'open', 'users',
    'auto-output', 'clear', 'cls', 'time', 'history', 'ls', 'cd', 'pwd',
    'mkdir', 'rm', 'unzip', 'install', 'pkg', 'run', 'theme',
    'reboot', 'drivers', 'whoami', 'hostname', 'cat',
]

# 必须有参数的命令
NEED_ARGS = ['open', 'cd', 'mkdir', 'rm', 'echo', 'auto-output',
             'unzip', 'install', 'run', 'theme', 'cat']

_USAGE = {
    'open': '用法: open <文件路径>',
    'cd': '用法: cd <目录路径>',
    'mkdir': '用法: mkdir <目录名>',
    'rm': '用法: rm <文件路径>',
    'echo': '用法: echo <文本>',
    'auto-output': '用法: auto-output <1(文件内容) 或 2(手动输入)>',
    'unzip': '用法: unzip <包名> 或 unzip -l <包名>',
    'install': '用法: install <包名>',
    'run': '用法: run <包名|文件>  (支持 .py/.sh/.bash/.cmd/.bat/.elf/.c/.cpp/.java)',
    'theme': '用法: theme <dark|light>',
}

# ============================================================
# theme 命令的宿主换肤钩子
#
# theme 的实现绝不能直接引用 host.* 里的名字:
#   tools/bundle_pt.py 拼合内核单文件时会剔除顶层跨模块 import (host/ 根本
#   不在拼合范围内), 而函数体内残留的调用点会抛 NameError —— NameError 不在
#   "try/except ImportError" 的覆盖范围内, 会一路击穿到内核 MicroPython 的
#   nlr (历史事故: 内核终端里输入 theme dark 打印异常并退回桌面)。
# 因此这里只保留一个"可选钩子", 不 import 任何 host 名字:
#   - 宿主机 PySide6 版由 host/ui_pyside6.py 调 register_theme_hook() 注入,
#     注入后 theme 命令立即实时换肤;
#   - 内核拼合版 / 纯 CLI 版没有 UI, 钩子保持 None, theme 命令退化为
#     "把选择记到 config.theme"。config 是拼合前后的同一个全局对象, 所以
#     这条路径不依赖任何可能被剔除的名字。
# ============================================================
THEME_NAMES = ('dark', 'light')      # 与 host/theme.py 的 THEMES 键一致
_theme_hook = None


def register_theme_hook(func):
    """宿主机注册换肤回调: func(name) -> bool, 返回是否切换成功。"""
    global _theme_hook
    _theme_hook = func


def run_cmd_text(text_input):
    # lstrip('\xef\xbb\xbf'): 从文件/管道喂入命令时常带 UTF-8 BOM, 不去掉会让
    # "第一条命令" 被当成未知命令 (内核键盘输入不会产生 BOM, 但脚本会)。
    # 注意: 不能用 '\ufeff' -- 内嵌 MP 为 ROM_LEVEL_MINIMUM, STR_UNICODE=0,
    #       '\uXXXX' 且值 >=0x100 的词法转义直接 SyntaxError。改用 BOM 的
    #       三个 UTF-8 字节 (\xef\xbb\xbf) 表示, 语义相同。
    text_input = (text_input or '').strip().lstrip('\xef\xbb\xbf').strip()

    # 多词命令 (含空格) 先整体匹配, 避免被按空格拆散
    if text_input == 'reboot bash':
        history_cmd.append('reboot bash')
        return config.root.reboot_bash

    if not text_input:
        return ''

    parts = text_input.split(maxsplit=1)
    cmd = parts[0].lower()
    args = parts[1] if len(parts) > 1 else ''

    # sudo 前缀: 临时以 root 权限执行后续命令
    if cmd == 'sudo':
        history_cmd.append('sudo')
        return config.root.sudo_run(args.strip())

    if cmd not in AGREE_RUN:
        return ('错误, 未存在命令\n'
                '你可以输入 help 来查询可用命令')

    if cmd in NEED_ARGS and not args.strip():
        return _USAGE[cmd]

    history_cmd.append(cmd)

    if cmd == 'help':
        return config.root.help
    if cmd == 'message':
        return config.root.message
    if cmd == 'turn_off_system':
        return config.root.turn_off_system
    if cmd == 'echo':
        return config.root.echo(args)
    if cmd == 'open':
        return config.root.open_file(args.strip())
    if cmd == 'users':
        return config.root.users(args)
    if cmd == 'auto-output':
        return config.root.auto_output(args.strip())
    if cmd == 'clear':
        return config.root.clear()
    if cmd == 'time':
        return config.root.time()
    if cmd == 'history':
        return config.root.history()
    if cmd == 'ls':
        return config.root.ls()
    if cmd == 'pwd':
        return config.root.pwd()
    if cmd == 'cd':
        return config.root.cd(args)
    if cmd == 'mkdir':
        return config.root.mkdir(args)
    if cmd == 'rm':
        return config.root.rm(args)
    if cmd == 'unzip':
        return config.root.unzip(args)
    if cmd == 'install':
        return config.root.install(args)
    if cmd == 'pkg':
        return config.root.pkg(args)
    if cmd == 'run':
        return config.root.run(args)
    if cmd == 'theme':
        return theme_cmd(args)
    # ---- 系统终端补齐的命令 ----
    if cmd == 'cls':                       # clear 的别名
        return config.root.clear()
    if cmd == 'reboot':
        return config.root.reboot()
    if cmd == 'drivers':
        return config.root.drivers()
    if cmd == 'whoami':
        return config.root.whoami()
    if cmd == 'hostname':
        return config.root.hostname(args)
    if cmd == 'cat':
        return config.root.cat(args.strip())
    return '命令 "' + cmd + '" 暂未实现'


def theme_cmd(args):
    """theme <dark|light> : 切换终端配色 (宿主机 PySide6 版会立即换肤)

    只依赖 THEME_NAMES / config / _theme_hook 三个本文件内的名字, 因此拼合
    进内核后行为同样确定 (见上方钩子说明)。"""
    a = (args or '').strip().lower()
    if a not in THEME_NAMES:
        return '用法: theme <' + '|'.join(THEME_NAMES) + '>'
    # 落点: config.theme —— host/theme.get_theme() 优先读它, 下次取色即生效
    config.theme = a
    if _theme_hook is not None:
        try:
            if not _theme_hook(a):
                return '主题切换失败'
        except Exception:
            return '主题切换失败'
    return '终端配色已切换为: ' + a


def cmd_history():
    if not history_cmd:
        return '尚无历史命令'
    return '已运行命令:\n' + '\n'.join(history_cmd)


# 兼容旧调用名
history = cmd_history
