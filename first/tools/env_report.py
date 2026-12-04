#!/usr/bin/env python3
"""env_report.py - 宿主工具链自检报告 (cross_platform 任务 6.1/6.2)

检测下列项目, 每项给出 OK/MISSING + 版本 + 补齐命令 (winget/brew/apt):
  1. 核心工具链: NASM / C/C++ 编译器 / Python 3 / QEMU
  2. 构建后续步骤实际要用的工具: GNU nm / objcopy / objdump
     (objdump 随默认用户态程序构建必需; FSOS_SKIP_USERLAND 可跳过)
     GNU ar / make 为遗留 MicroPython 工具, 仅报告、不阻塞
  3. 打包/辅助工具: qemu-img (UEFI/vmdk 打包)
  4. Python 包: pyfatfs / fs (UEFI 磁盘生成), Pillow (截图/字体工具),
     可选 PySide6 (pt 应用的宿主 GUI)

阻塞判定: 只有"核心工具链 + 构建后续步骤工具"缺失才让 checkenv 失败 (退出码 4);
qemu-img 与 Python 包缺失只影响 UEFI/vmdk 打包与辅助工具, 报告为 MISSING 但不阻塞
build/verify/pack --iso (CI 只装工具链, 不装 pip 包)。
"""
import importlib
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from host_platform import detect, new  # noqa: E402
from build_config import BuildConfig  # noqa: E402


def _parse_version(text):
    """从命令输出中提取版本号 x.y.z 或 x.y。"""
    m = re.search(r"(\d+\.\d+(?:\.\d+)?)", text)
    return m.group(1) if m else None


def _cmp_version(a, b):
    """比较版本号, 返回 -1/0/1。"""
    ta = tuple(int(x) for x in a.split("."))
    tb = tuple(int(x) for x in b.split("."))
    return (ta > tb) - (ta < tb)


def _run_version(tool, args):
    try:
        cp = subprocess.run([tool] + args, capture_output=True, text=True, timeout=10)
        return (cp.stdout or "") + (cp.stderr or "")
    except Exception:
        return ""


def check_tool(name, names, min_ver, facts):
    """检查单个工具: 存在性 + 版本。返回 dict。"""
    path = facts.tools[name] if name in facts.tools else facts.resolve_tool(names)
    result = {"name": name, "path": path, "ok": bool(path), "version": None,
              "needs_upgrade": False}
    if path:
        # 版本探测对所有工具都做 (ar/nm/objcopy 等无最低版本要求, 但版本对排障有用)
        text = _run_version(path, ["--version"])
        ver = _parse_version(text)
        result["version"] = ver
        if min_ver and ver and _cmp_version(ver, min_ver) < 0:
            result["needs_upgrade"] = True
    return result


def check_python_package(module):
    """探测 Python 包能否导入 (未安装或导入链损坏都算不可用)。"""
    try:
        if module in ("pyfatfs", "fs"):
            # 使用磁盘生成器的兼容路径，并导入实际使用的类。
            # 子进程隔离其 pkg_resources shim 和全局 warnings 过滤器。
            tools_dir = os.path.dirname(os.path.abspath(__file__))
            probe = (
                "import sys; sys.path.insert(0, %r); "
                "import make_uefi_disk; "
                "from pyfatfs.PyFat import PyFat; "
                "from pyfatfs.PyFatFS import PyFatFS; import fs"
            ) % tools_dir
            cp = subprocess.run([sys.executable, "-B", "-c", probe],
                                capture_output=True, timeout=10)
            return cp.returncode == 0
        importlib.import_module(module)
        return True
    except Exception:
        return False


def check_compiler_usability(facts, inject):
    """编译器最小 freestanding 编译探测: 确认可生成目标格式。"""
    cc = facts.tools.get("cc")
    if not cc:
        return False
    import tempfile
    src = tempfile.NamedTemporaryFile(mode="w", suffix=".c", delete=False)
    src.write("int _start() { return 0; }\n")
    src.close()
    obj = src.name + ".o"
    try:
        argv = [cc, "-ffreestanding", "-nostdlib", "-c", "-o", obj, src.name]
        cp = inject.shell_cmd(argv, capture_output=True)
        ok = cp.returncode == 0 and os.path.isfile(obj)
        if ok:
            with open(obj, "rb") as stream:
                header = stream.read(20)
            ok = header[:2] == b"\x64\x86" if inject.is_windows() else (
                header[:5] == b"\x7fELF\x02" and header[18:20] == b"\x3e\x00")
        return ok
    except Exception:
        return False
    finally:
        for f in (src.name, obj):
            try:
                os.unlink(f)
            except OSError:
                pass


_INSTALL_HINTS = {
    "windows": {
        "nasm": "winget install nasm",
        "cc": "winget install mingw",
        "cxx": "winget install mingw",
        "python": "winget install Python.Python.3.12",
        "qemu": "winget install SoftwareFreedomConservancy.QEMU",
        "ar": "winget install mingw  # MinGW 含 ar/nm/objcopy/objdump",
        "nm": "winget install mingw  # MinGW 含 ar/nm/objcopy/objdump",
        "objcopy": "winget install mingw  # MinGW 含 ar/nm/objcopy/objdump",
        "objdump": "winget install mingw  # MinGW 含 ar/nm/objcopy/objdump",
        "make": "winget install mingw  # 提供 mingw32-make",
        "qemu-img": "winget install SoftwareFreedomConservancy.QEMU",
    },
    "macos": {
        "nasm": "brew install nasm",
        "cc": "brew install x86_64-elf-gcc",
        "cxx": "brew install x86_64-elf-gcc",
        "python": "brew install python3",
        "qemu": "brew install qemu",
        "ar": "brew install x86_64-elf-gcc  # binutils 含 ar/nm/objcopy/objdump",
        "nm": "brew install x86_64-elf-gcc  # binutils 含 ar/nm/objcopy/objdump",
        "objcopy": "brew install x86_64-elf-gcc  # binutils 含 ar/nm/objcopy/objdump",
        "objdump": "brew install x86_64-elf-gcc  # binutils 含 ar/nm/objcopy/objdump",
        "make": "xcode-select --install  # 提供 make",
        "qemu-img": "brew install qemu",
    },
    "linux": {
        "nasm": "sudo apt install nasm  # 或 sudo dnf install nasm / sudo pacman -S nasm",
        "cc": "sudo apt install gcc  # 或 sudo dnf install gcc / sudo pacman -S gcc",
        "cxx": "sudo apt install g++  # 或 sudo dnf install gcc-c++ / sudo pacman -S gcc",
        "python": "sudo apt install python3  # 或 sudo dnf install python3",
        "qemu": "sudo apt install qemu-system-x86  # 或 sudo dnf install qemu-kvm",
        "ar": "sudo apt install binutils  # 或 sudo dnf install binutils",
        "nm": "sudo apt install binutils  # 或 sudo dnf install binutils",
        "objcopy": "sudo apt install binutils  # 或 sudo dnf install binutils",
        "objdump": "sudo apt install binutils  # 或 sudo dnf install binutils",
        "make": "sudo apt install make  # 或 sudo dnf install make",
        "qemu-img": "sudo apt install qemu-utils  # 或 sudo dnf install qemu-img",
    },
}

# 运行时优先用 host_platform.detect() 已解析的 facts.tools, 以下候选表仅兜底。
AR_NAMES = ["ar", "x86_64-linux-gnu-ar", "ar.exe"]
NM_NAMES = ["nm", "x86_64-linux-gnu-nm", "nm.exe"]
OBJDUMP_NAMES = ["objdump", "x86_64-linux-gnu-objdump", "objdump.exe"]
MAKE_NAMES = ["mingw32-make", "make", "make.exe", "gmake"]
QEMU_IMG_NAMES = ["qemu-img", "qemu-img.exe"]

# Python 包依赖: (导入名, 显示名, 用途) —— 均不阻塞 build/verify/pack --iso,
# 缺失时只影响 UEFI/vmdk 打包 (pyfatfs/fs) 与辅助工具 (Pillow/PySide6)。
_PACKAGES = [
    ("pyfatfs", "pyfatfs", "UEFI 磁盘生成 (make_uefi_disk.py)"),
    ("fs", "fs", "pyfatfs 的依赖"),
    ("PIL", "Pillow", "截图/字体/壁纸等辅助工具"),
    ("PySide6", "PySide6", "可选: pt 应用的宿主 GUI"),
]

_PACKAGE_HINTS = {
    "pyfatfs": "python -m pip install -r requirements.txt",
    "fs": "python -m pip install -r requirements.txt",
    "pillow": "python -m pip install -r requirements.txt",
    "pyside6": "python -m pip install PySide6  (可选)",
}


def install_hint(family, name):
    return _INSTALL_HINTS.get(family, _INSTALL_HINTS["linux"]).get(name, name)


def generate_report(json_output=False):
    """生成工具链自检报告。返回 (text, all_ok)。"""
    facts = detect()
    inj = new(facts)
    # (名称, 候选名, 最低版本, 是否阻塞) —— 阻塞项缺失即 checkenv 失败 (退出码 4);
    # 非阻塞项缺失只提示 (UEFI/vmdk 打包或辅助工具需要), 不改变退出码。
    tools = [
        ("nasm", BuildConfig.NASM_NAMES, BuildConfig.NASM_MIN, True),
        ("cc", BuildConfig.CC_NAMES, BuildConfig.GCC_MIN, True),
        ("cxx", BuildConfig.CXX_NAMES, BuildConfig.GCC_MIN, True),
        ("python", ["python", "python3"], BuildConfig.PYTHON_MIN, True),
        ("qemu", BuildConfig.QEMU_NAMES, BuildConfig.QEMU_MIN, True),
        # 当前内核构建仅需 nm/objcopy; ar/make 属于已移除的 MicroPython 子构建。
        ("ar", AR_NAMES, None, False),
        ("nm", NM_NAMES, None, True),
        ("objcopy", BuildConfig.OBJCOPY_NAMES, None, True),
        ("make", MAKE_NAMES, None, False),
        # 与 fsos.py 一致: 非空 FSOS_SKIP_USERLAND 跳过默认用户态构建。
        ("objdump", OBJDUMP_NAMES, None, not os.environ.get("FSOS_SKIP_USERLAND")),
        # qemu-img 仅 UEFI/vmdk 打包 (pack_uefi.py) 使用
        ("qemu-img", QEMU_IMG_NAMES, None, False),
    ]
    results = []
    for name, names, min_ver, required in tools:
        r = check_tool(name, names, min_ver, facts)
        r["required"] = required
        results.append(r)

    packages = []
    for module, label, why in _PACKAGES:
        packages.append({"name": label, "module": module, "why": why,
                         "ok": check_python_package(module), "required": False})

    cc_usable = check_compiler_usability(facts, inj)

    missing = [r["name"] for r in results if not r["ok"]]
    blocking = [r["name"] for r in results if not r["ok"] and r["required"]]
    missing_pkgs = [p["name"] for p in packages if not p["ok"]]
    optional_missing = ([r["name"] for r in results if not r["ok"] and not r["required"]] +
                        missing_pkgs)
    all_ok = not blocking and cc_usable

    if json_output:
        import json
        data = {
            "host": "%s/%d" % (facts.family, facts.arch_bits),
            "tools": results,
            "packages": packages,
            "cc_usable": cc_usable,
            "blocking_missing": blocking,
            "optional_missing": optional_missing,
        }
        return json.dumps(data, indent=2), all_ok

    lines = ["[checkenv] host: %s/%d (shell=%s)" %
             (facts.family, facts.arch_bits, inj.shell)]
    for r in results:
        if r["ok"]:
            tag = "[OK]"
            extra = ""
            if r["version"]:
                extra = " v%s" % r["version"]
                if r["needs_upgrade"]:
                    extra += " (建议升级, 最低 %s)" % next(
                        v for n, _, v, _req in tools if n == r["name"])
            lines.append("  %s %-8s %s%s" % (tag, r["name"], r["path"], extra))
        else:
            tag = "[MISSING]"
            suffix = "" if r["required"] else "  (非阻塞: 当前构建不需要)"
            lines.append("  %s %-8s%s" % (tag, r["name"], suffix))

    if not cc_usable and any(r["name"] == "cc" and r["ok"] for r in results):
        lines.append("  [WARN] cc       freestanding 编译探测失败")

    lines.append("  -- Python 包 --")
    for p in packages:
        if p["ok"]:
            lines.append("  [OK]      %-8s (%s)" % (p["name"], p["why"]))
        else:
            lines.append("  [MISSING] %-8s (%s)" % (p["name"], p["why"]))

    if missing or missing_pkgs:
        lines.append("  补齐命令:")
        for m in missing:
            lines.append("    %s: %s" % (m, install_hint(facts.family, m)))
        for p in packages:
            if not p["ok"]:
                lines.append("    %s: %s" % (p["name"],
                                             _PACKAGE_HINTS.get(p["name"].lower(),
                                                                "python -m pip install -r requirements.txt")))

    lines.append("[checkenv] %s" % ("all toolchain present" if all_ok else "toolchain incomplete"))
    if all_ok and optional_missing:
        lines.append("[checkenv] 非阻塞项缺失: %s (不影响 build/verify/pack --iso)"
                     % ", ".join(optional_missing))
    return "\n".join(lines), all_ok


def main():
    import argparse
    ap = argparse.ArgumentParser(description="FSOS 工具链自检 (核心工具链 + 构建/打包依赖)")
    ap.add_argument("--json", action="store_true")
    args = ap.parse_args()
    text, ok = generate_report(json_output=args.json)
    print(text)
    return 0 if ok else 4


if __name__ == "__main__":
    raise SystemExit(main())
