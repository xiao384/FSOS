"""Run the production execve copier against byte-accurate user memory ranges."""
import shutil
import unittest

from test_gui_framework import run_c


ADAPTER = r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "linux_exec_args.h"
static struct { uintptr_t start; size_t length; } ranges[64];
static unsigned range_count;
static void user_range(const void* ptr, size_t length) {
    assert(range_count < 64);
    ranges[range_count].start = (uintptr_t)ptr;
    ranges[range_count++].length = length;
}
int copy_from_user(void* dst, const void* src, unsigned long size) {
    uintptr_t start = (uintptr_t)src;
    if (start > (uintptr_t)-1 - size) return -1;
    for (unsigned i = 0; i < range_count; i++) {
        uintptr_t base = ranges[i].start;
        if (start >= base && start - base <= ranges[i].length &&
            size <= ranges[i].length - (start - base)) {
            memcpy(dst, src, size); return 0;
        }
    }
    return -1;
}
#include "linux_exec_args.c"
static void cleared(const linux_exec_args_t* args) {
    const unsigned char* p = (const unsigned char*)args;
    for (unsigned i = 0; i < sizeof(*args); i++) assert(p[i] == 0);
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestLinuxExecArgs(unittest.TestCase):
    def test_copies_arguments_and_complete_environment(self):
        run_c(ADAPTER + r'''
int main(void) {
    char cmd[] = "sh", opt[] = "-c", script[] = "printf '%s' \"$TOKEN\"";
    char env0[] = "TOKEN=a b=c", env1[] = "PATH=/bin:/usr/bin", empty[] = "";
    const char* av[] = {cmd, opt, script, 0};
    const char* ev[] = {env0, env1, empty, 0};
    user_range(cmd, sizeof(cmd)); user_range(opt, sizeof(opt));
    user_range(script, sizeof(script)); user_range(env0, sizeof(env0));
    user_range(env1, sizeof(env1)); user_range(empty, sizeof(empty));
    user_range(av, sizeof(av)); user_range(ev, sizeof(ev));
    linux_exec_args_t args;
    assert(linux_exec_args_copy(av, ev, &args) == 0);
    assert(args.argc == 3 && args.envc == 3);
    assert(!strcmp(args.argv[2], script));
    assert(!strcmp(args.envp[0], "TOKEN=a b=c"));
    assert(!strcmp(args.envp[1], env1) && !strcmp(args.envp[2], ""));
    assert(args.argv[3] == 0 && args.envp[3] == 0);
    assert(args.argv[0] == args.arg_data[0] && args.envp[0] == args.env_data[0]);
    cmd[0] = 'X'; env0[0] = 'Y';
    assert(!strcmp(args.argv[0], "sh") && !strcmp(args.envp[0], "TOKEN=a b=c"));
    return 0;
}
''', [])

    def test_null_and_empty_vectors_are_explicitly_empty(self):
        run_c(ADAPTER + r'''
int main(void) {
    linux_exec_args_t args;
    memset(&args, 0xff, sizeof(args));
    assert(linux_exec_args_copy(0, 0, &args) == 0); cleared(&args);
    const char* empty[] = {0}; user_range(empty, sizeof(empty));
    memset(&args, 0xff, sizeof(args));
    assert(linux_exec_args_copy(empty, empty, &args) == 0); cleared(&args);
    assert(linux_exec_args_copy(0, 0, 0) == -22);
    return 0;
}
''', [])

    def test_exact_limits_preserve_all_characters_and_terminators(self):
        run_c(ADAPTER + r'''
int main(void) {
    char a[201], e[221]; memset(a, 'a', 200); a[200] = 0;
    memset(e, 'e', 220); e[220] = 0;
    const char* av[9]; const char* ev[16];
    for (int i = 0; i < 8; i++) av[i] = a; av[8] = 0;
    for (int i = 0; i < 15; i++) ev[i] = e; ev[15] = 0;
    user_range(a, sizeof(a)); user_range(e, sizeof(e));
    user_range(av, sizeof(av)); user_range(ev, sizeof(ev));
    linux_exec_args_t args;
    assert(linux_exec_args_copy(av, ev, &args) == 0);
    assert(args.argc == 8 && args.envc == 15);
    assert(strlen(args.argv[7]) == 200 && args.argv[8] == 0);
    assert(strlen(args.envp[14]) == 220 && args.envp[15] == 0);
    return 0;
}
''', [])

    def test_too_many_arguments_and_environment_entries_return_e2big(self):
        run_c(ADAPTER + r'''
int main(void) {
    char s[] = "x"; user_range(s, sizeof(s));
    const char* av[9]; const char* ev[16];
    for (int i = 0; i < 9; i++) av[i] = s;
    for (int i = 0; i < 16; i++) ev[i] = s;
    user_range(av, sizeof(av)); user_range(ev, sizeof(ev));
    linux_exec_args_t args;
    assert(linux_exec_args_copy(av, 0, &args) == -7); cleared(&args);
    assert(linux_exec_args_copy(0, ev, &args) == -7); cleared(&args);
    return 0;
}
''', [])

    def test_oversized_strings_are_e2big_without_silent_truncation(self):
        run_c(ADAPTER + r'''
int main(void) {
    char a[202], e[222]; memset(a, 'a', 201); a[201] = 0;
    memset(e, 'e', 221); e[221] = 0;
    const char* av[] = {a, 0}; const char* ev[] = {e, 0};
    user_range(a, sizeof(a)); user_range(e, sizeof(e));
    user_range(av, sizeof(av)); user_range(ev, sizeof(ev));
    linux_exec_args_t args;
    assert(linux_exec_args_copy(av, 0, &args) == -7); cleared(&args);
    assert(linux_exec_args_copy(0, ev, &args) == -7); cleared(&args);
    return 0;
}
''', [])

    def test_bad_vectors_and_strings_are_efault_not_end_of_vector(self):
        run_c(ADAPTER + r'''
int main(void) {
    linux_exec_args_t args;
    assert(linux_exec_args_copy((const char*const*)1, 0, &args) == -14); cleared(&args);
    assert(linux_exec_args_copy(0, (const char*const*)1, &args) == -14); cleared(&args);
    const char* av[] = {(const char*)1, 0}; user_range(av, sizeof(av));
    assert(linux_exec_args_copy(av, 0, &args) == -14); cleared(&args);
    char valid[] = "ok"; user_range(valid, sizeof(valid));
    const char* good[] = {valid, 0}; user_range(good, sizeof(good));
    assert(linux_exec_args_copy(good, av, &args) == -14); cleared(&args);
    return 0;
}
''', [])

    def test_final_null_slot_must_be_accessible_even_at_max_count(self):
        run_c(ADAPTER + r'''
int main(void) {
    char s[] = "x"; user_range(s, sizeof(s));
    const char* av[9]; const char* ev[16];
    for (int i = 0; i < 8; i++) av[i] = s; av[8] = 0;
    for (int i = 0; i < 15; i++) ev[i] = s; ev[15] = 0;
    user_range(av, 8 * sizeof(av[0])); user_range(ev, 15 * sizeof(ev[0]));
    linux_exec_args_t args;
    assert(linux_exec_args_copy(av, 0, &args) == -14); cleared(&args);
    assert(linux_exec_args_copy(0, ev, &args) == -14); cleared(&args);
    return 0;
}
''', [])

    def test_fault_mid_string_and_short_strings_at_memory_end(self):
        run_c(ADAPTER + r'''
int main(void) {
    char bad[] = "unterminated"; user_range(bad, 3);
    const char* av[] = {bad, 0}; user_range(av, sizeof(av));
    linux_exec_args_t args;
    assert(linux_exec_args_copy(av, 0, &args) == -14); cleared(&args);
    range_count = 0;
    char s[] = "end"; user_range(s, sizeof(s));
    av[0] = s; user_range(av, sizeof(av));
    assert(linux_exec_args_copy(av, 0, &args) == 0);
    assert(!strcmp(args.argv[0], "end"));
    av[0] = (const char*)(uintptr_t)-1;
    assert(linux_exec_args_copy(av, 0, &args) == -14); cleared(&args);
    return 0;
}
''', [])


if __name__ == "__main__":
    unittest.main()
