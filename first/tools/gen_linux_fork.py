#!/usr/bin/env python3
# gen_linux_fork.py - 生成 Linux x86-64 PIE 测试程序, 验证 Linuxulator 的
#                     fork / wait4 / exit 进程模型 (阶段3)。
#
# 程序逻辑 (裸 syscall, 无 libc):
#   write(1, "fork-test\n", 10)
#   pid = fork()
#   if (pid == 0) { write(1, "child\n", 6); exit(3); }        // 子进程
#   else { wait4(pid, &status, 0, 0);                          // 父进程
#          write(1, "exit=", 5);
#          write(1, status_digit_and_nl, 2);
#          exit(0); }
#
# 用法: python first/tools/gen_linux_fork.py [FORK.ELF] [fork_elf.inc]
import sys, struct, os

OUT  = sys.argv[1] if len(sys.argv) > 1 else "FORK.ELF"
INC  = sys.argv[2] if len(sys.argv) > 2 else os.path.join(
    os.path.dirname(os.path.abspath(__file__)), "..", "kernel", "core", "fork_elf.inc")

M0 = b"fork-test\n"   # 10
MC = b"child\n"       # 6
MP = b"exit="         # 5

code = bytearray()
fixups = []   # (disp_pos, target_label)


def emit(b):
    code.extend(b)


def lea_rsi(label_off_slot):
    """48 8D 35 <disp32>   lea rsi,[rip+disp]; 记录 disp 位置待回填"""
    emit([0x48, 0x8D, 0x35])
    fixups.append((len(code), label_off_slot))
    emit([0, 0, 0, 0])


def mov_edx(v):
    emit([0xBA] + list(struct.pack("<I", v)))


def mov_edi(v):
    emit([0xBF] + list(struct.pack("<I", v)))


def mov_eax(v):
    emit([0xB8] + list(struct.pack("<I", v)))


SYSCALL = [0x0F, 0x05]

# ---- 文本段布局: code 在前, 字符串在后; 先占位, 最后算真实偏移 ----
STR_OFF = 0  # 稍后确定

# write(1, M0, 10)
mov_edx(len(M0)); lea_rsi("M0"); mov_edi(1); mov_eax(1); emit(SYSCALL)

# sub rsp, 32   (status 槽)
emit([0x48, 0x83, 0xEC, 0x20])

# fork
mov_eax(57); emit(SYSCALL)

# test eax,eax ; jz Lchild
emit([0x85, 0xC0, 0x0F, 0x84])
jz_pos = len(code)
emit([0, 0, 0, 0])          # rel32 待回填
label_child_at = len(code)

# ---- 父进程 ----
mov_edi_code = None
emit([0x89, 0xC7])          # mov edi, eax   (pid)
emit([0x48, 0x89, 0xE6])    # mov rsi, rsp   (&status)
emit([0x31, 0xD2])          # xor edx, edx
emit([0x4D, 0x31, 0xD2])    # xor r10, r10
mov_eax(61); emit(SYSCALL)  # wait4(pid, &status, 0, 0)

emit([0x8B, 0x04, 0x24])    # mov eax, [rsp]
emit([0xC1, 0xE8, 0x08])    # shr eax, 8
emit([0x04, 0x30])          # add al, '0'
emit([0x88, 0x44, 0x24, 0x08])          # mov [rsp+8], al
emit([0xC6, 0x44, 0x24, 0x09, 0x0A])    # mov byte [rsp+9], '\n'

mov_edx(len(MP)); lea_rsi("MP"); mov_edi(1); mov_eax(1); emit(SYSCALL)

mov_edx(2)
emit([0x48, 0x8D, 0x74, 0x24, 0x08])    # lea rsi, [rsp+8]
mov_edi(1); mov_eax(1); emit(SYSCALL)

emit([0x31, 0xFF])          # xor edi, edi
mov_eax(60); emit(SYSCALL)  # exit(0)

# ---- 子进程 ----
label_child = len(code)
# 回填 jz rel32 = label_child - (jz_pos+4)
rel = label_child - (jz_pos + 4)
code[jz_pos:jz_pos+4] = struct.pack("<i", rel)

mov_edx(len(MC)); lea_rsi("MC"); mov_edi(1); mov_eax(1); emit(SYSCALL)
mov_edi(3); mov_eax(60); emit(SYSCALL)   # exit(3)

# ---- 字符串 ----
str_off = {}
for name, data in (("M0", M0), ("MP", MP), ("MC", MC)):
    str_off[name] = len(code)
    emit(data)

# 回填 rip 相对位移: disp = target - (disp_pos + 4)
for disp_pos, label in fixups:
    disp = str_off[label] - (disp_pos + 4)
    code[disp_pos:disp_pos+4] = struct.pack("<i", disp)

# ---- 组装 ELF (PIE, 单 PT_LOAD RX) ----
EHDR_SIZE, PHDR_SIZE = 64, 56
CODE_OFF = EHDR_SIZE + PHDR_SIZE
filesz = len(code)

e_ident = b"\x7fELF" + bytes([2, 1, 1, 0, 0]) + b"\x00" * 7
ehdr = e_ident + struct.pack("<HHIQQQIHHHHHH",
    3, 0x3E, 1, 0, EHDR_SIZE, 0, 0, EHDR_SIZE, PHDR_SIZE, 1, 0, 0, 0)
phdr = struct.pack("<IIQQQQQQ",
    1, 5, CODE_OFF, 0, 0, filesz, filesz, 0x1000)

blob = bytearray(ehdr + phdr + bytes(code))
while len(blob) % 512:
    blob.append(0)

with open(OUT, "wb") as f:
    f.write(blob)

# ---- 生成嵌入头 (供内核把 FORK.ELF 写入 FS) ----
lines = ["// Auto-generated embedded test ELF (see tools/gen_linux_fork.py)",
         "static const unsigned char g_fork_elf[] = {"]
for i in range(0, len(blob), 16):
    chunk = blob[i:i+16]
    lines.append("  " + ",".join("0x%02X" % b for b in chunk) + ",")
lines.append("};")
lines.append("static const unsigned g_fork_elf_len = %d;" % len(blob))
with open(INC, "w", encoding="utf-8") as f:
    f.write("\n".join(lines) + "\n")

print("wrote %s: %d bytes (code %dB, entry=base+0)" % (OUT, len(blob), filesz))
print("wrote %s" % os.path.normpath(INC))
