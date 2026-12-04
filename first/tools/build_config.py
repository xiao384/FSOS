#!/usr/bin/env python3
"""build_config.py - FSOS 跨平台构建全局常量表 (cross_platform 任务 1.2)

集中定义最低工具版本要求、产物守卫、跨平台一致编译标志集、QEMU 候选目录等,
供 checkenv / build / pack / verify 全部组件读取, 避免数字/标志散落硬编码。
"""
# ---------------------------------------------------------------------------
# 最低版本要求 (checkenv 自检阈值)
# ---------------------------------------------------------------------------
NASM_MIN = "2.14"
GCC_MIN = "8"
CLANG_MIN = "12"
PYTHON_MIN = "3.8"
QEMU_MIN = "6.0"

# ---------------------------------------------------------------------------
# 产物守卫 (与 lang_runtime 回归基线一致)
# ---------------------------------------------------------------------------
MOD_MAX_BYTES = 2 * 1024 * 1024      # 解释器模块上限 2MB (防 GB 级空洞回归)
BOOT_SECTOR_BYTES = 512              # 引导扇区固定 512B
KERNEL_MAX_WARN = 6991               # 内核扇区上限 (layout.h KERNEL_MAX_SECTORS=7000-9, 仅提示)

# ---------------------------------------------------------------------------
# 跨平台一致编译标志集: 三平台完全相同 (仅工具名/路径随平台变化)
# 取值对齐 build-mingw.ps1 的 -m64 链路 (84-100 行), 供 kernel_build.py 拼接
# ---------------------------------------------------------------------------
flags_as = "-g"                                   # NASM 调试; 具体 -F 由注入层给
flags_common = (
    "-ffreestanding -nostdlib -nostartfiles "
    "-fno-pie -fno-stack-protector -mgeneral-regs-only -mno-red-zone "
    "-fno-asynchronous-unwind-tables -ffunction-sections "
    # 刻意不用 -fdata-sections: MinGW/GCC 会把"无初值 static 数组"编成
    # .data$<name> (而不是 .bss$<name>), 于是被链接脚本的 .data 捕获,
    # 让这些零字节连镜像一起装载 (pmm 的 1MB 引用表就是这么把内核撑过
    # KERNEL_MAX_SECTORS 的)。去掉后它们自动落 .bss (NOBITS, 不进镜像),
    # 由 start.asm 的 _start 清零 —— 与 user/editor.c 等处的显式
    # __attribute__((section(".bss"))) 约定同效, 且无需逐处标注。
    "-finput-charset=UTF-8 -fexec-charset=UTF-8 -Wall -Wextra"
)
flags_arch = {64: "-m64 -Os", 32: "-m32 -Os"}
flags_cxx_extra = "-fno-rtti -fno-exceptions"
flags_link_common = ("-nostdlib -Wl,--gc-sections")


def timer_define(lapic):
    """定时源编译开关: FSOS_TIMER_LAPIC=1 时启用 LAPIC 周期定时器。

    默认关闭 (PIT 驱动调度)。LAPIC 不可用时内核自动回退 PIT, 不会双源 tick。
    """
    return "-DFSOS_TIMER_LAPIC=%d" % (1 if lapic else 0)


def sandbox_define(enabled):
    """沙盒安全机制编译开关 (规格 sandbox_security 任务 1.2)。

    历史问题: 该宏过去只在 first/CMakeLists.txt 中定义, 而 CMake 按项目自述
    仅供 IDE 索引/调试; 交付构建 (kernel_build.py) 从不传任何 -D, 于是宏恒由
    user/sandbox.h 的 #ifndef 兜底为 1 —— 规格里 "FSOS_SANDBOX_ENABLED=OFF 时
    构建产物与现状完全一致" 的验收条件根本无法成立, 也无法从正式构建关闭沙盒。
    现由构建驱动显式注入, 使该开关真正生效。
    """
    return "-DFSOS_SANDBOX_ENABLED=%d" % (1 if enabled else 0)

# 允许 MicroPython 独立构建时的遥距变量 (实际路径由 LayoutMap / 目录扫描决定)
ifndef_guards = {
    "DISK_SECTORS": "layout.h",
}

# ---------------------------------------------------------------------------
# 宿主工具候选 (resolve_tool 建议候选)
# ---------------------------------------------------------------------------
QEMU_NAMES = ["qemu-system-x86_64.exe", "qemu-system-x86_64"]
NASM_NAMES = ["nasm", "nasm.exe"]
CC_NAMES = ["gcc", "cc", "x86_64-linux-gnu-gcc", "clang", "gcc.exe"]
CXX_NAMES = ["g++", "c++", "clang++", "g++.exe"]
OBJCOPY_NAMES = ["objcopy", "x86_64-linux-gnu-objcopy", "objcopy.exe"]
# checkenv (env_report.py) 逐项检查的其余构建工具候选。
# 说明: kernel_build.py 的 required 列表含 ar/nm/objcopy (见 build_kernel()),
# MicroPython 子构建需要 make/mingw32-make; objdump 供 build_userland.py 使用;
# qemu-img 仅 UEFI/vmdk 打包使用 (pack_uefi.py), 属非阻塞项。
AR_NAMES = ["ar", "x86_64-linux-gnu-ar", "ar.exe"]
NM_NAMES = ["nm", "x86_64-linux-gnu-nm", "nm.exe"]
MAKE_NAMES = ["mingw32-make", "make", "gmake", "make.exe"]
OBJDUMP_NAMES = ["objdump", "x86_64-linux-gnu-objdump", "objdump.exe"]
QEMU_IMG_NAMES = ["qemu-img", "qemu-img.exe"]

# 镜像内文件名大小写规范 (ISO/UEFI 侧 FAT 语义统一)
ISO_NAME_IMAGE = "image.img"
ISO_NAME_KERNEL = "kernel.bin"
ISO_NAME_BOOT = "boot.bin"
ISO_NAME_LOADER = "loader.bin"


class BuildConfig:
    """常量门面: 组件可 from build_config import BuildConfig 后统一取值。"""

    NASM_MIN = NASM_MIN
    GCC_MIN = GCC_MIN
    CLANG_MIN = CLANG_MIN
    PYTHON_MIN = PYTHON_MIN
    QEMU_MIN = QEMU_MIN

    MOD_MAX_BYTES = MOD_MAX_BYTES
    BOOT_SECTOR_BYTES = BOOT_SECTOR_BYTES
    KERNEL_MAX_WARN = KERNEL_MAX_WARN

    flags_common = flags_common
    flags_arch = flags_arch
    flags_cxx_extra = flags_cxx_extra

    @staticmethod
    def sandbox_define(enabled):
        return sandbox_define(enabled)

    @staticmethod
    def timer_define(lapic):
        return timer_define(lapic)

    QEMU_NAMES = QEMU_NAMES
    NASM_NAMES = NASM_NAMES
    CC_NAMES = CC_NAMES
    CXX_NAMES = CXX_NAMES
    OBJCOPY_NAMES = OBJCOPY_NAMES
    AR_NAMES = AR_NAMES
    NM_NAMES = NM_NAMES
    MAKE_NAMES = MAKE_NAMES
    OBJDUMP_NAMES = OBJDUMP_NAMES
    QEMU_IMG_NAMES = QEMU_IMG_NAMES

    @staticmethod
    def compiler_flags(arch_bits):
        return ("%s %s" % (flags_arch.get(arch_bits, flags_arch[64]), flags_common)).split()


if __name__ == "__main__":
    # 自检: 打印标志集合供人工比对三平台一致性
    import json
    print(json.dumps({
        "min": {"nasm": NASM_MIN, "gcc": GCC_MIN, "clang": CLANG_MIN,
                "python": PYTHON_MIN, "qemu": QEMU_MIN},
        "mod_max_bytes": MOD_MAX_BYTES,
        "flags_arch64": BuildConfig.compiler_flags(64),
        "flags_arch32": BuildConfig.compiler_flags(32),
    }, indent=2))