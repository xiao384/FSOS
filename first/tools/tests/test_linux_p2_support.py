"""P2 Linux 程序支持增量测试: /lib64 搜索、R_X86_64_COPY、阻塞 wait4。"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]


class LinuxLoaderP2Tests(unittest.TestCase):
    def test_lib64_in_default_search_paths(self):
        source = (ROOT / "kernel/core/linux_ld.c").read_text(encoding="utf-8")
        self.assertIn('"/lib64/"', source)
        self.assertIn('"/usr/lib64/"', source)

    def test_copy_relocation_constant_and_implementation(self):
        header = (ROOT / "kernel/core/linux_ld.h").read_text(encoding="utf-8")
        self.assertIn("#define R_X86_64_COPY         5", header)
        source = (ROOT / "kernel/core/linux_ld.c").read_text(encoding="utf-8")
        self.assertIn("case R_X86_64_COPY:", source)
        self.assertIn("sym_size = ld_rd_u64(sym + 16)", source)  # st_size

    def test_copy_relocation_copies_bytes(self):
        """简化 API 的 COPY 分支: sym_val 作为源地址, addend 作为长度。"""
        import shutil
        if not shutil.which("gcc"):
            self.skipTest("native GCC required")
        from test_gui_framework import run_c
        from test_linux_ld import LD_STUBS
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "linux_ld.h"
''' + LD_STUBS + r'''
int main(void){
    uint64_t src = 0x1122334455667788ULL;
    uint64_t dst = 0;
    linux_ld_rela_t r = {0};
    r.r_offset = 0; r.r_type = R_X86_64_COPY; r.r_sym = 1; r.r_addend = 8;
    uint64_t symtab[2] = {0, (uint64_t)(uintptr_t)&src};
    assert(linux_ld_relocate(0, &dst, &r, 1, symtab, 2) == 0);
    assert(dst == src);
    return 0;
}
''', ["kernel/core/linux_ld.c"])

    def test_wait4_is_blocking_without_timeout(self):
        source = (ROOT / "kernel/core/linux.c").read_text(encoding="utf-8")
        self.assertNotIn("LINUX_WAIT_MAX_MS", source)
        # 阻塞分支保留 sti;hlt, 且不再有 -EAGAIN 超时返回
        self.assertIn('__asm__ volatile("sti; hlt");', source)
        idx = source.index("case 61: { // wait4")
        block = source[idx:idx + 1800]
        self.assertNotIn("-11", block)  # 无 -EAGAIN 超时

    def test_ssh_hint_reflects_loader_ready_assets_missing(self):
        source = (ROOT / "kernel/core/linux_console.c").read_text(encoding="utf-8")
        # ssh -V 已接入真实 execve; 失败时给出明确提示而非伪装成功
        self.assertIn("linux_execve_argv(\"/usr/bin/ssh\"", source)
        self.assertIn("loader does not support this ELF", source)
        self.assertIn("Interactive ssh requires PTY/auth support", source)


if __name__ == "__main__":
    unittest.main()
