#!/usr/bin/env python3
# gen_linux_exec.py - 生成 Linux x86-64 PIE 测试程序, 验证 Linuxulator 的 execve (阶段3)。
#
# 逻辑 (裸 syscall, 无 libc):
#   write(1, "before exec\n", 12)
#   argv = { "HELLO.ELF", NULL }
#   execve("/HELLO.ELF", argv, NULL)     // 成功后原进程映像被 HELLO.ELF 替换
#   exit(7)                              // 仅当 execve 失败才会执行
#
# 用法: python first/tools/gen_linux_exec.py [EXEC.ELF] [exec_elf.inc]
import sys, struct, os

OUT = sys.argv[1] if len(sys.argv) > 1 else "EXEC.ELF"
INC = sys.argv[2] if len(sys.argv) > 2 else os.path.join(
    os.path.dirname(os.path.abspath(__file__)), "..", "kernel", "core", "exec_elf.inc")

MSG  = b"before exec\n"      # 12
PATH = b"/HELLO.ELF\x00"     # 11
ARG0 = b"HELLO.ELF\x00"      # 10

code = bytearray()
fixups = []   # (disp_pos, label)


def emit(b):
    code.extend(b)


def lea(reg_opcode, label):
    emit(reg_opcode)
    fixups.append((len(code), label))
    emit([0, 0, 0, 0])


def imm32(op, v):
    emit([op] + list(struct.pack("<I", v)))


SYSCALL = [0x0F, 0x05]

# write(1, MSG, 12)
imm32(0xBA, len(MSG))            # mov edx, len
lea([0x48, 0x8D, 0x35], "MSG")   # lea rsi,[rip+MSG]
imm32(0xBF, 1)                   # mov edi, 1
imm32(0xB8, 1)                   # mov eax, 1 (write)
emit(SYSCALL)

# 运行时构造 argv (PIE: 指针需按基址计算, 故放在栈上)
lea([0x48, 0x8D, 0x3D], "PATH")  # lea rdi,[rip+PATH]   (execve 的 filename)
lea([0x48, 0x8D, 0x05], "ARG0")  # lea rax,[rip+ARG0]   (argv[0])
emit([0x48, 0x83, 0xEC, 0x10])   # sub rsp, 16
emit([0x48, 0x89, 0x04, 0x24])   # mov [rsp], rax
emit([0x48, 0xC7, 0x44, 0x24, 0x08, 0x00, 0x00, 0x00, 0x00])  # mov qword [rsp+8], 0
emit([0x48, 0x89, 0xE6])         # mov rsi, rsp         (argv)
emit([0x31, 0xD2])               # xor edx, edx         (envp = NULL)
imm32(0xB8, 59)                  # mov eax, 59 (execve)
emit(SYSCALL)

# execve 失败才会到这里: exit(7)
imm32(0xBF, 7)
imm32(0xB8, 60)
emit(SYSCALL)

# 字符串
str_off = {}
for name, data in (("MSG", MSG), ("PATH", PATH), ("ARG0", ARG0)):
    str_off[name] = len(code)
    emit(data)

for disp_pos, label in fixups:
    code[disp_pos:disp_pos+4] = struct.pack("<i", str_off[label] - (disp_pos + 4))

EHDR_SIZE, PHDR_SIZE = 64, 56
CODE_OFF = EHDR_SIZE + PHDR_SIZE
filesz = len(code)

e_ident = b"\x7fELF" + bytes([2, 1, 1, 0, 0]) + b"\x00" * 7
ehdr = e_ident + struct.pack("<HHIQQQIHHHHHH",
    3, 0x3E, 1, 0, EHDR_SIZE, 0, 0, EHDR_SIZE, PHDR_SIZE, 1, 0, 0, 0)
phdr = struct.pack("<IIQQQQQQ", 1, 5, CODE_OFF, 0, 0, filesz, filesz, 0x1000)

blob = bytearray(ehdr + phdr + bytes(code))
while len(blob) % 512:
    blob.append(0)

with open(OUT, "wb") as f:
    f.write(blob)

lines = ["// Auto-generated embedded test ELF (see tools/gen_linux_exec.py)",
         "static const unsigned char g_exec_elf[] = {"]
for i in range(0, len(blob), 16):
    lines.append("  " + ",".join("0x%02X" % b for b in blob[i:i+16]) + ",")
lines.append("};")
lines.append("static const unsigned g_exec_elf_len = %d;" % len(blob))
with open(INC, "w", encoding="utf-8") as f:
    f.write("\n".join(lines) + "\n")

print("wrote %s: %d bytes (code %dB, entry=base+0)" % (OUT, len(blob), filesz))
print("wrote %s" % os.path.normpath(INC))
