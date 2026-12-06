"""Exercise real RAMFS descriptor ownership and owner-slot reuse."""
import shutil
import unittest

from test_gui_framework import run_c


HARNESS = r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ramfs.h"
static int current_pid = 1;
static int alive[RAMFS_MAX_OWNERS * 4 + 1];
// Report failures without the Windows C runtime's interactive assertion dialog.
#undef assert
#define assert(condition) do { if (!(condition)) { \
    fprintf(stderr, "pid=%d line=%d: %s\n", current_pid, __LINE__, #condition); \
    exit(1); \
} } while (0)
int sched_current_pid(void) { return current_pid; }
int sched_is_dead(int pid) {
    return pid < 0 || pid >= (int)(sizeof alive / sizeof alive[0]) || !alive[pid];
}
static void prepare(void) {
    for (unsigned int i = 0; i < sizeof alive / sizeof alive[0]; i++) alive[i] = 1;
    ramfs_init();
    assert(ramfs_load("owner-test", "abcdefgh", 8) == 0);
}
static void expect_read(int fd, const char* expected, int count) {
    char output[16] = {0};
    assert(ramfs_read(fd, output, count) == count);
    assert(!memcmp(output, expected, count));
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class RamfsDescriptorLifecycleTests(unittest.TestCase):
    def test_live_processes_release_owner_slots_after_closing_last_descriptor(self):
        run_c(HARNESS + r'''
int main(void) {
    prepare();
    for (current_pid = 1; current_pid <= RAMFS_MAX_OWNERS * 3; current_pid++) {
        int fd = ramfs_open("owner-test");
        assert(fd == RAMFS_FD_BASE);
        expect_read(fd, "abc", 3);
        assert(ramfs_close(fd) == 0);
        assert(ramfs_close(fd) == -1);
        assert(ramfs_size(fd) == -1);
    }
    return 0;
}
''', ["kernel/core/ramfs.c"], stub_gfx=False)

    def test_only_last_close_releases_capacity_and_other_owners_keep_positions(self):
        run_c(HARNESS + r'''
int main(void) {
    prepare();
    int first[RAMFS_MAX_OWNERS + 1], second[RAMFS_MAX_OWNERS + 1];
    for (current_pid = 1; current_pid <= RAMFS_MAX_OWNERS; current_pid++) {
        first[current_pid] = ramfs_open("owner-test");
        second[current_pid] = ramfs_open("owner-test");
        assert(first[current_pid] == RAMFS_FD_BASE);
        assert(second[current_pid] == RAMFS_FD_BASE + 1);
        expect_read(first[current_pid], "a", 1);
        expect_read(second[current_pid], "ab", 2);
    }
    current_pid = RAMFS_MAX_OWNERS + 1;
    assert(ramfs_open("owner-test") == -2);
    current_pid = 1;
    assert(ramfs_close(first[1]) == 0);
    assert(ramfs_close(first[1]) == -1);
    assert(ramfs_close(RAMFS_FD_BASE + RAMFS_MAX_FDS) == -1);
    current_pid = RAMFS_MAX_OWNERS + 1;
    assert(ramfs_open("owner-test") == -2); // One FD still belongs to owner 1.
    current_pid = 1;
    expect_read(second[1], "cd", 2);
    assert(ramfs_close(second[1]) == 0);
    current_pid = RAMFS_MAX_OWNERS + 1;
    int replacement = ramfs_open("owner-test");
    assert(replacement == RAMFS_FD_BASE);
    expect_read(replacement, "a", 1); // Reused owner slots start with fresh offsets.
    current_pid = 1;
    assert(ramfs_close(replacement) == -1); // Cannot close the new owner's FD.
    for (current_pid = 2; current_pid <= RAMFS_MAX_OWNERS; current_pid++) {
        expect_read(first[current_pid], "b", 1);
        expect_read(second[current_pid], "c", 1);
    }
    current_pid = RAMFS_MAX_OWNERS + 1;
    expect_read(replacement, "b", 1);
    return 0;
}
''', ["kernel/core/ramfs.c"], stub_gfx=False)

    def test_descriptor_limit_and_partial_close_reuse_preserve_sibling_offsets(self):
        run_c(HARNESS + r'''
int main(void) {
    prepare();
    int fds[RAMFS_MAX_FDS];
    for (int i = 0; i < RAMFS_MAX_FDS; i++) {
        fds[i] = ramfs_open("owner-test");
        assert(fds[i] == RAMFS_FD_BASE + i);
    }
    assert(ramfs_open("owner-test") == -2);
    expect_read(fds[0], "abc", 3);
    expect_read(fds[1], "a", 1);
    assert(ramfs_close(fds[0]) == 0);
    int reopened = ramfs_open("owner-test");
    assert(reopened == fds[0]);
    expect_read(reopened, "a", 1);
    expect_read(fds[1], "bc", 2);
    assert(ramfs_open("owner-test") == -2);
    return 0;
}
''', ["kernel/core/ramfs.c"], stub_gfx=False)

    def test_dead_owner_reclamation_still_releases_unclosed_descriptors(self):
        run_c(HARNESS + r'''
int main(void) {
    prepare();
    for (current_pid = 1; current_pid <= RAMFS_MAX_OWNERS; current_pid++) {
        int fd = ramfs_open("owner-test");
        assert(fd == RAMFS_FD_BASE);
        expect_read(fd, "ab", 2);
    }
    alive[2] = 0;
    current_pid = RAMFS_MAX_OWNERS + 1;
    int fd = ramfs_open("owner-test");
    assert(fd == RAMFS_FD_BASE);
    expect_read(fd, "a", 1);
    current_pid = 1;
    expect_read(RAMFS_FD_BASE, "c", 1);
    return 0;
}
''', ["kernel/core/ramfs.c"], stub_gfx=False)


if __name__ == "__main__":
    unittest.main()
