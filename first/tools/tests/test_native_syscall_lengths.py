"""Run native READ/LIST with real uaccess and ramfs at 64-bit ABI boundaries."""
import pathlib
import re
import shutil
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]


def harness():
    source = (ROOT / "kernel/core/syscall.c").read_text(encoding="utf-8")
    limits = "\n".join(re.findall(r"^#define\s+SYS_.*$", source, re.M))
    branches = []
    for start, end in (("SYS_READ", "SYS_CLOSE"), ("SYS_LIST", "SYS_SPAWN")):
        branches.append(source[source.index("        case " + start + ":"):
                               source.index("        case " + end + ":")])
    return r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "paging.h"
#include "syscall.h"
static unsigned char user_memory[3 * 4096] __attribute__((aligned(4096)));
static uint64_t page_flags[3];
static unsigned char payload[4096];
#undef USER_SPACE_START
#undef USER_SPACE_END
#define USER_SPACE_START ((uint64_t)(uintptr_t)user_memory)
#define USER_SPACE_END (USER_SPACE_START + sizeof user_memory)
int64_t paging_query(uint64_t va, uint64_t* flags) {
    if (va < USER_SPACE_START || va >= USER_SPACE_END) return -1;
    *flags = page_flags[(va - USER_SPACE_START) / 4096];
    return va;
}
int sched_current_pid(void) { return 42; }
int sched_is_dead(int pid) { (void)pid; return 0; }
#include "uaccess.c"
#include "ramfs.c"
static int prepare(void) {
    memset(user_memory, 0x55, sizeof user_memory);
    for (int i = 0; i < 3; i++) page_flags[i] = PG_PRESENT | PG_USER | PG_RW;
    for (unsigned int i = 0; i < sizeof payload; i++) payload[i] = (unsigned char)i;
    ramfs_init();
    assert(ramfs_load("length-test.bin", payload, sizeof payload) == 0);
    int fd = ramfs_open("length-test.bin");
    assert(fd >= RAMFS_FD_BASE);
    return fd;
}
static void assert_untouched(void) {
    for (unsigned int i = 0; i < sizeof user_memory; i++) assert(user_memory[i] == 0x55);
}
''' + limits + r'''
static uint64_t dispatch(uint64_t num, uint64_t a1, uint64_t a2, uint64_t a3) {
    switch (num) {
''' + "\n".join(branches) + r'''
        default: return (uint64_t)-1;
    }
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class NativeSyscallLengthTests(unittest.TestCase):
    def test_negative_64_bit_lengths_leave_output_and_file_position_unchanged(self):
        run_c(harness() + r'''
int main(void) {
    int fd = prepare();
    const uint64_t lengths[] = {
        UINT64_MAX, 0xffffffff00000001ULL, 0xffffffff00001000ULL,
        0x8000000000000000ULL
    };
    for (unsigned int i = 0; i < sizeof lengths / sizeof lengths[0]; i++) {
        assert((int64_t)dispatch(SYS_READ, fd, USER_SPACE_START, lengths[i]) == -1);
        assert(ramfs_lseek(fd, 0, 1) == 0);
        assert_untouched();
        assert((int64_t)dispatch(SYS_LIST, USER_SPACE_START, lengths[i], 0) == -1);
        assert_untouched();
    }
    assert(dispatch(SYS_READ, fd, 0, 0) == 0);
    assert((int64_t)dispatch(SYS_LIST, 0, 0, 0) == -1);
    assert(ramfs_lseek(fd, 0, 1) == 0);
    assert_untouched();
    return 0;
}
''', [], stub_gfx=False)

    def test_large_positive_lengths_clamp_before_narrowing_or_page_validation(self):
        run_c(harness() + r'''
int main(void) {
    int fd = prepare();
    const uint64_t lengths[] = {
        4096, 4097, 0x7fffffffULL, 0x100000000ULL, 0x100000001ULL,
        0x1ffffffffULL, INT64_MAX
    };
    char expected_list[4096];
    int list_length = ramfs_list(expected_list, sizeof expected_list);
    assert(list_length > 0);
    page_flags[1] = 0; // Only the clamped first page may be validated or written.
    for (unsigned int i = 0; i < sizeof lengths / sizeof lengths[0]; i++) {
        memset(user_memory, 0x55, sizeof user_memory);
        assert(ramfs_lseek(fd, 0, 0) == 0);
        assert(dispatch(SYS_READ, fd, USER_SPACE_START, lengths[i]) == 4096);
        assert(ramfs_lseek(fd, 0, 1) == 4096);
        assert(!memcmp(user_memory, payload, sizeof payload));
        assert(user_memory[4096] == 0x55);

        memset(user_memory, 0x55, sizeof user_memory);
        assert(dispatch(SYS_LIST, USER_SPACE_START, lengths[i], 0) == (uint64_t)list_length);
        assert(!memcmp(user_memory, expected_list, list_length + 1));
        for (unsigned int j = list_length + 1; j < sizeof user_memory; j++)
            assert(user_memory[j] == 0x55);
    }
    assert(ramfs_lseek(fd, 0, 0) == 0);
    assert(dispatch(SYS_READ, fd, USER_SPACE_START, 1) == 1);
    assert(ramfs_lseek(fd, 0, 1) == 1 && user_memory[0] == payload[0]);
    return 0;
}
''', [], stub_gfx=False)

    def test_entire_clamped_span_is_checked_before_any_write_or_file_advance(self):
        run_c(harness() + r'''
int main(void) {
    int fd = prepare();
    uint64_t length = 0x100000004ULL;
    uint64_t output = USER_SPACE_START + 4096 - 8;
    page_flags[1] &= ~PG_RW;
    assert((int64_t)dispatch(SYS_READ, fd, output, length) == -1);
    assert(ramfs_lseek(fd, 0, 1) == 0);
    assert_untouched();
    assert((int64_t)dispatch(SYS_LIST, output, length, 0) == -1);
    assert_untouched();
    output = USER_SPACE_END - 8;
    assert((int64_t)dispatch(SYS_READ, fd, output, length) == -1);
    assert(ramfs_lseek(fd, 0, 1) == 0);
    assert((int64_t)dispatch(SYS_LIST, output, length, 0) == -1);
    assert_untouched();
    return 0;
}
''', [], stub_gfx=False)


if __name__ == "__main__":
    unittest.main()
