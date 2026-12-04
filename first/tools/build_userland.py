#!/usr/bin/env python3
"""build_userland.py - 构建 FSOS 用户态程序 (Phase 1/2: 独立用户态)

流程 (对每个程序):
  1) 用宿主工具链把 userland/*.c + crt0.asm 编译/汇编为可执行文件 (目标格式随宿主平台);
  2) objcopy -O binary 得到扁平镜像;
  3) 手工封装为最小 ELF64 EXEC (1 个 PT_LOAD), 满足内核 elf_validate/elf_load;
  4) 生成内嵌头 kernel/core/<prog>_elf.h, 供内核启动时加载为 ring3 进程。

平台差异全部取自 host_platform.py 的注入点 (与 kernel_build.py 同一套):
NASM 输出格式 asm_fmt / 宏 asm_defs (Windows=win64+MINGW, POSIX=elf64),
链接模拟格式 ld_emu (i386pep / elf_x86_64)。

用法:
  python tools/build_userland.py                         # 构建默认程序集
  python tools/build_userland.py --programs hello_c gui_demo
"""
import argparse
import os
import shutil
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from host_platform import detect, new  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
USERLAND = os.path.join(ROOT, "userland")
BUILD = os.path.join(USERLAND, "build")
HEADER_DIR = os.path.join(ROOT, "kernel", "core")

# MinGW 常见安装目录: 仅在 Windows 上作为 PATH 之后的最后兜底 (POSIX 下不存在)
MINGW_FALLBACK_DIRS = ("C:/mingw64/bin", "C:/msys64/mingw64/bin")

# 与内核 kernel/core/paging.h 的 USER_CODE_BASE 保持一致
USER_CODE_BASE = 0x20020000
USER_SPACE_START = 0x20000000
USER_SPACE_END = 0xC0000000

# ELF64 文件头 (64 字节) + 最多 2 个程序头 (56 字节各) = 176 字节; 扁平镜像紧随其后。
# p_offset 必须指向镜像起点, 否则内核会把 ELF 文件头也拷进用户空间 (见 make_elf 说明)。
ELF_HDR_TOTAL = 64 + 2 * 56

DEFAULT_PROGRAMS = ["hello_c", "gui_demo", "terminal"]

CFLAGS = [
    "-m64", "-Os", "-ffreestanding", "-fno-builtin", "-nostdlib", "-nostartfiles",
    "-fno-pie", "-fno-stack-protector", "-mgeneral-regs-only", "-mno-red-zone",
    "-fno-asynchronous-unwind-tables", "-ffunction-sections", "-fdata-sections",
    "-fno-ident", "-Wall", "-Wextra",
]


def find_tool(name: str, facts=None, key: str = "") -> str:
    """定位工具: host_platform 已解析的 facts.tools[key] (含 FSOS_CC 等环境覆盖与
    交叉前缀) 优先, 其次 PATH, 最后 Windows 上的 MinGW 默认安装目录。"""
    key = key or name
    if facts is not None and facts.tools.get(key):
        return facts.tools[key]
    exe = shutil.which(name)
    if exe:
        return exe
    if facts is None or facts.family == "windows":
        for base in MINGW_FALLBACK_DIRS:
            cand = os.path.join(base, name + ".exe")
            if os.path.isfile(cand):
                return cand
    raise SystemExit(f"[userland] 未找到工具 '{name}', 请确保 MinGW (gcc/nasm/binutils) 在 PATH 中")


def run(cmd, **kw):
    print("  $ " + " ".join(os.path.basename(c) if i == 0 else c for i, c in enumerate(cmd)))
    r = subprocess.run(cmd, **kw)
    if r.returncode != 0:
        raise SystemExit(f"[userland] 命令失败 (exit={r.returncode}): {cmd[0]}")
    return r


def parse_nm(nm_tool: str, pe: str) -> dict:
    """返回 {符号名: 地址}"""
    out = subprocess.run([nm_tool, pe], capture_output=True, text=True, check=True).stdout
    syms = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 3:
            try:
                syms[parts[2]] = int(parts[0], 16)
            except ValueError:
                pass
    return syms


def parse_sections(objdump_tool: str, pe: str):
    """Return runtime/load [(VMA, size, writable)] sections.

    objcopy -O binary places bytes by LMA; execution uses VMA. This loader does
    not relocate sections, so those addresses must agree. Debug/comment sections
    at address zero must not influence the actual runtime image base.

    `writable` is True for ALLOC sections without READONLY (e.g. PE .data/.bss,
    ELF .data/.bss). It drives the RX/RW PT_LOAD split so W^X can be enabled.
    """
    out = subprocess.run([objdump_tool, "-h", pe], capture_output=True, text=True, check=True).stdout
    secs = []
    lines = out.splitlines()
    for i, line in enumerate(lines):
        p = line.split()
        if len(p) >= 5 and p[0].isdigit():
            try:
                size, vma, lma = int(p[2], 16), int(p[3], 16), int(p[4], 16)
            except ValueError:
                continue
            flags = lines[i + 1].replace(",", " ").split() if i + 1 < len(lines) else []
            # PE .reloc is LOAD without ALLOC, but objcopy still emits it.
            if not size or not ("ALLOC" in flags or "LOAD" in flags):
                continue
            if vma != lma:
                raise SystemExit(f"[userland] {p[1]} VMA/LMA mismatch; relocation is unsupported")
            writable = "READONLY" not in flags
            secs.append((vma, size, writable))
    return secs


def user_link_options(inject, script_path: str):
    """Link absolute references for the exact address used by elf_load.

    Rewrapping a flat image in an ELF header cannot relocate pointers. PE keeps
    its first section at RVA 0x1000; ELF uses an explicit fixed-address script.
    """
    if inject.ld_emu == "i386pep":
        return [f"-Wl,--image-base,0x{USER_CODE_BASE - 0x1000:x}",
                "-Wl,--section-alignment,0x1000"]
    if inject.ld_emu == "elf_x86_64":
        script = f"""OUTPUT_FORMAT(elf64-x86-64)
ENTRY(_start)
SECTIONS {{
  . = 0x{USER_CODE_BASE:x};
  .text : {{ *(.text .text.*) }}
  .rodata : ALIGN(16) {{ *(.rodata .rodata.*) }}
  .data : ALIGN(16) {{ *(.data .data.*) }}
  .bss : ALIGN(16) {{ *(COMMON) *(.bss .bss.*) }}
  /DISCARD/ : {{ *(.comment) *(.note*) *(.eh_frame*) *(.interp) }}
}}
"""
        with open(script_path, "w", encoding="utf-8") as target:
            target.write(script)
        return ["-Wl,--build-id=none", "-Wl,-T," + script_path]
    raise SystemExit("[userland] Unsupported 64-bit linker format: " + inject.ld_emu)


def linked_layout(syms: dict, secs, image_size: int):
    """Refuse an image whose linked addresses differ from the runtime mapping.

    Also derive the RX/RW split: the first writable ALLOC section's VMA. The
    linker aligns sections to 4KB, so the split is page-safe; if not, fall back
    to a single RW segment (W^X cannot be enabled for that binary).
    """
    if not secs or not image_size or "_start" not in syms:
        raise SystemExit("[userland] Missing allocated image or _start entry")
    base = min(v for v, size, w in secs if size)
    if base != USER_CODE_BASE:
        raise SystemExit(f"[userland] Linked base 0x{base:x} differs from runtime 0x{USER_CODE_BASE:x}")
    span = max(v + size for v, size, w in secs) - base
    if span < image_size or span > 4 * 1024 * 1024:
        raise SystemExit(f"[userland] Invalid section span ({span} bytes), flat image {image_size} bytes")
    entry_off = syms["_start"] - base
    if not 0 <= entry_off < image_size:
        raise SystemExit("[userland] _start is outside loaded file contents")
    writable_bases = [v for v, size, w in secs if size and w]
    split = min(writable_bases) - base if writable_bases else 0
    if split and (split % 0x1000 or split >= span):
        split = 0   # not page-aligned: keep legacy single RW segment
    return base, span, entry_off, split


def make_elf(bin_bytes: bytes, entry_off: int, span: int, split: int = 0) -> bytes:
    """封装为 ELF64 EXEC: 1 或 2 个 PT_LOAD, 扁平镜像映射到 USER_CODE_BASE。

    split>0 且页对齐时生成两段:
      - PT_LOAD #1: [0, split)      p_flags=R|X (5)  代码/只读数据
      - PT_LOAD #2: [split, span)   p_flags=R|W (6)  可写数据/BSS
    这样内核 elf_load 可按 p_flags 设置 NX, 让 W^X 生效。
    split=0 时退回历史单段 R|X|W (7), 兼容无法页对齐分段的工具链。

    !! 关键: p_offset 必须指向"扁平镜像"在 ELF 文件中的位置 (ELF_HDR_TOTAL),
       而不是 0。内核 elf_load 会把 [p_offset, p_offset+p_filesz) 拷贝到 p_vaddr;
       若 p_offset=0, 被拷贝到用户空间的是整个 ELF 文件 (含文件头), 入口将落在
       ELF 头部的填充零上, 执行 00 00 (= add %al,(%rax)) 触发 cr2=0 的空指针 #PF。
    """
    filesz = len(bin_bytes)
    memsz = max(filesz, span)
    entry_va = USER_CODE_BASE + entry_off
    if not (USER_SPACE_START <= USER_CODE_BASE < USER_SPACE_END):
        raise SystemExit("[userland] 基址不在用户空间")
    if entry_off < 0 or entry_off >= memsz:
        raise SystemExit(f"[userland] 入口偏移 0x{entry_off:x} 不在段内 (span=0x{memsz:x})")
    two_seg = split > 0 and split % 0x1000 == 0 and split < memsz
    if not two_seg:
        split = 0

    e_ident = b"\x7fELF" + bytes([2, 1, 1, 0]) + b"\x00" * 8
    ehdr = e_ident + struct.pack(
        "<HHIQQQIHHHHHH",
        2,            # e_type   = ET_EXEC
        0x3E,         # e_machine= EM_X86_64
        1,            # e_version
        entry_va,     # e_entry
        64,           # e_phoff
        0,            # e_shoff
        0,            # e_flags
        64,           # e_ehsize
        56,           # e_phentsize
        2 if two_seg else 1,  # e_phnum
        64,           # e_shentsize
        0,            # e_shnum
        0,            # e_shstrndx
    )

    def phdr(flags, off, vaddr, fsz, msz):
        return struct.pack("<IIQQQQQQ", 1, flags, off, vaddr, vaddr, fsz, msz, 1)

    if not two_seg:
        return ehdr + phdr(7, ELF_HDR_TOTAL, USER_CODE_BASE, filesz, memsz) + bin_bytes

    # 两段: RX 段文件部分 [0, min(split,filesz)), 内存部分 [0, split)
    rx_filesz = min(split, filesz)
    rw_filesz = max(0, filesz - split)
    ph1 = phdr(5, ELF_HDR_TOTAL, USER_CODE_BASE, rx_filesz, split)
    ph2 = phdr(6, ELF_HDR_TOTAL + split, USER_CODE_BASE + split,
               rw_filesz, memsz - split)
    return ehdr + ph1 + ph2 + bin_bytes


def emit_header(elf: bytes, path: str, program: str, symbol: str) -> None:
    lines = [
        "// %s_elf.h - 自动生成, 请勿手改 (由 tools/build_userland.py 生成)" % program,
        f"// 用户态程序: userland/{program}.c (ring3 ELF64, 基址 0x{USER_CODE_BASE:x})",
        f"#ifndef {program.upper()}_ELF_H",
        f"#define {program.upper()}_ELF_H",
        "",
        f"static const unsigned char {symbol}[] = {{",
    ]
    for i in range(0, len(elf), 12):
        lines.append("    " + ",".join(f"0x{b:02X}" for b in elf[i:i + 12]) + ",")
    lines += [
        "};",
        "",
        f"static const unsigned int {symbol}_size = {len(elf)};",
        "",
        f"#endif // {program.upper()}_ELF_H",
        "",
    ]
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))


def build_program(gcc, objcopy, nm, objdump, program, common_objs, inject) -> None:
    print(f"[userland] 构建 {program} (基址 0x{USER_CODE_BASE:x})")

    # 1) 编译主程序
    obj = os.path.join(BUILD, f"{program}.o")
    run([gcc] + CFLAGS + ["-c", os.path.join(USERLAND, f"{program}.c"), "-o", obj])

    # 2) 必须先在真实运行地址链接非 PIC 程序。ELF 外壳只描述布局，不做重定位。
    pe = os.path.join(BUILD, f"{program}.exe")
    layout_flags = user_link_options(inject, os.path.join(BUILD, "userland.ld"))
    run([gcc, "-nostdlib", "-nostartfiles", "-m64"] + inject.link_freestanding +
        ["-Wl,-m" + inject.ld_emu, "-Wl,--entry,_start"] + layout_flags +
        ["-o", pe] + common_objs + [obj])

    # 3) 扁平化
    flat = os.path.join(BUILD, f"{program}.bin")
    run([objcopy, "-O", "binary", pe, flat])
    with open(flat, "rb") as f:
        image = f.read()

    # 4) 验证链接/扁平文件/ELF 封装三个地址空间完全一致。
    syms = parse_nm(nm, pe)
    secs = parse_sections(objdump, pe)
    base_va, span, entry_off, split = linked_layout(syms, secs, len(image))
    print(f"[userland] flat={len(image)}B base=0x{base_va:x} span={span}B entry_off=0x{entry_off:x} split=0x{split:x}")

    # 5) 封装 ELF + 生成内嵌头
    elf = make_elf(image, entry_off, span, split)
    elf_path = os.path.join(BUILD, f"{program}.elf")
    with open(elf_path, "wb") as f:
        f.write(elf)
    symbol = f"{program}_elf"
    header = os.path.join(HEADER_DIR, f"{program}_elf.h")
    emit_header(elf, header, program, symbol)
    print(f"  [OK] {os.path.relpath(elf_path, ROOT)}  ({len(elf)} bytes)")
    print(f"  [OK] {os.path.relpath(header, ROOT)}  (嵌入内核, 符号 {symbol})")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--programs", nargs="+", default=DEFAULT_PROGRAMS,
                    help="要构建的 userland/<name>.c 程序列表")
    args = ap.parse_args()

    # 平台差异 (NASM 格式/宏、ld 模拟格式) 全部来自注入层, 不在此写死 win64/PE
    facts = detect()
    inject = new(facts)

    gcc = find_tool("gcc", facts, "cc")
    nasm = find_tool("nasm", facts)
    objcopy = find_tool("objcopy", facts)
    nm = find_tool("nm", facts)
    objdump = find_tool("objdump", facts)

    os.makedirs(BUILD, exist_ok=True)

    # 公共启动代码 + libc + GUI 库 (所有程序共用)
    crt_o = os.path.join(BUILD, "crt0.o")
    run([nasm, "-f", inject.asm_fmt] + inject.asm_defs +
        [os.path.join(USERLAND, "crt0.asm"), "-o", crt_o])
    common = [crt_o]
    for src in ("libc.c", "gui.c"):
        o = os.path.join(BUILD, os.path.splitext(src)[0] + ".o")
        run([gcc] + CFLAGS + ["-c", os.path.join(USERLAND, src), "-o", o])
        common.append(o)

    for program in args.programs:
        build_program(gcc, objcopy, nm, objdump, program, common, inject)

    print("[userland] 完成")
    return 0


if __name__ == "__main__":
    sys.exit(main())
