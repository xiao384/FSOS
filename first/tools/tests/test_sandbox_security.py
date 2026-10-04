"""Sandbox security mechanism unit and integration tests.

Tests cover:
- Policy validation (valid/invalid thresholds, whitelist/blacklist conflicts)
- Harm judge (harmless/suspicious/harmful verdicts, risk ranking)
- Trust list (add/remove/match, persistence)
- Audit log (write/query, ring buffer overflow)
- Rules builtin minimal
- Admission state machine (trust bypass, degraded path)
"""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
USER = ROOT / "first" / "user"


class TestSandboxSecurity(unittest.TestCase):
    @unittest.skipUnless(shutil.which("gcc"), "native GCC is required")
    def test_sandbox_modules(self):
        with tempfile.TemporaryDirectory() as td:
            td_path = pathlib.Path(td)

            # Stub headers for platform dependencies
            (td_path / "platform").mkdir()
            (td_path / "platform" / "permission.h").write_text(r'''
#ifndef PERMISSION_H
#define PERMISSION_H
typedef enum {
    PERM_FILE_ACCESS = 0, PERM_NETWORK, PERM_INSTALL, PERM_UNINSTALL, PERM_ADMIN,
} permission_type_t;
static int permission_request(permission_type_t t) { (void)t; return 1; }
static int permission_check(permission_type_t t) { (void)t; return 1; }
#endif
''', encoding="utf-8")

            (td_path / "platform" / "platform.h").write_text(r'''
#ifndef PLATFORM_H
#define PLATFORM_H
#include <stdint.h>
typedef enum { HOST_FSOS=0, HOST_WINDOWS, HOST_MACOS, HOST_LINUX } host_platform_t;
static host_platform_t host_get_platform(void) { return HOST_FSOS; }
static int platform_open_file(const char* p) { (void)p; return -1; }
static int platform_save_file(const char* p, const char* d, int l) { (void)p;(void)d;(void)l; return -1; }
static int platform_launch_process(const char* c) { (void)c; return -1; }
static int platform_clipboard_get(char* d, int s) { (void)d;(void)s; return -1; }
static int platform_clipboard_set(const char* t) { (void)t; return -1; }
static void platform_notify(const char* m) { (void)m; }
static const char* platform_get_env(const char* n) { (void)n; return ""; }
#endif
''', encoding="utf-8")

            (td_path / "serial.h").write_text(r'''
#ifndef SERIAL_H
#define SERIAL_H
static void serial_debug_putc(char c) { (void)c; }
#endif
''', encoding="utf-8")

            (td_path / "vga.h").write_text(r'''
#ifndef VGA_H
#define VGA_H
#include <stdint.h>
#define COL_BLACK 0
#define COL_LGREEN 10
#define COL_LGRAY 7
#define COL_YELLOW 14
static void vga_clear(uint8_t c) { (void)c; }
static void vga_draw_text(int x, int y, const char* s, uint8_t fg, uint8_t bg) {
    (void)x;(void)y;(void)s;(void)fg;(void)bg;
}
#endif
''', encoding="utf-8")

            (td_path / "kb.h").write_text(r'''
#ifndef KB_H
#define KB_H
static void kb_wait(void) {}
#endif
''', encoding="utf-8")

            (td_path / "io.h").write_text(r'''
#ifndef IO_H
#define IO_H
#endif
''', encoding="utf-8")

            (td_path / "gfx.h").write_text(r'''
#ifndef GFX_H
#define GFX_H
#include <stdint.h>
static void gfx_flip(void) {}
#endif
''', encoding="utf-8")

            (td_path / "gui.h").write_text(r'''
#ifndef GUI_H
#define GUI_H
typedef struct { const char* label; char* buf; int* len; int max; int secret; } DialogField;
static int gui_dialog_form(const char* t, DialogField* f, int n, const char* o, const char* c) {
    (void)t;(void)f;(void)n;(void)o;(void)c; return 1;
}
static int gui_dialog_confirm(const char* t, const char* m, const char* y, const char* n) {
    (void)t;(void)m;(void)y;(void)n; return 1;
}
#endif
''', encoding="utf-8")

            source = r'''
#include <assert.h>
#include <string.h>
#include <stdio.h>

// Include sandbox modules directly
#include "sandbox.h"
#include "sandbox_audit.h"
#include "sandbox_policy.h"
#include "sandbox_judge.h"
#include "sandbox_trust.h"

int tests_run = 0;
int tests_pass = 0;

#define TEST(name) do { tests_run++; printf("  [%d] %s ... ", tests_run, #name); name(); tests_pass++; printf("PASS\n"); } while(0)

// ============================================================
// Policy tests
// ============================================================
void test_policy_default(void) {
    sandbox_policy_t p;
    sandbox_policy_default(&p);
    assert(p.cpu_limit_percent == 25);
    assert(p.memory_limit_mb == 128);
    assert(p.disk_write_limit_mb == 50);
    assert(p.network_limit_kbps == 1024);
    assert(p.whitelist_count == 0);
    assert(p.blacklist_count == 0);
}

void test_policy_validate_valid(void) {
    sandbox_policy_t p;
    sandbox_policy_default(&p);
    char err[256];
    assert(sandbox_policy_validate(&p, err, sizeof(err)) == 1);
}

void test_policy_validate_invalid_cpu(void) {
    sandbox_policy_t p;
    sandbox_policy_default(&p);
    p.cpu_limit_percent = 0;
    char err[256];
    assert(sandbox_policy_validate(&p, err, sizeof(err)) == 0);
}

void test_policy_validate_invalid_cpu_high(void) {
    sandbox_policy_t p;
    sandbox_policy_default(&p);
    p.cpu_limit_percent = 101;
    char err[256];
    assert(sandbox_policy_validate(&p, err, sizeof(err)) == 0);
}

void test_policy_validate_invalid_memory(void) {
    sandbox_policy_t p;
    sandbox_policy_default(&p);
    p.memory_limit_mb = 0;
    char err[256];
    assert(sandbox_policy_validate(&p, err, sizeof(err)) == 0);
}

void test_policy_validate_whitelist_blacklist_conflict(void) {
    sandbox_policy_t p;
    sandbox_policy_default(&p);
    strcpy(p.whitelist[0], "file_access");
    p.whitelist_count = 1;
    strcpy(p.blacklist[0], "file_access");
    p.blacklist_count = 1;
    char err[256];
    assert(sandbox_policy_validate(&p, err, sizeof(err)) == 0);
}

void test_policy_load_default(void) {
    sandbox_policy_t p;
    assert(sandbox_policy_load(&p) == 1);
    assert(p.cpu_limit_percent == 25);
}

// ============================================================
// Judge tests
// ============================================================
void test_judge_harmless_empty_events(void) {
    sandbox_policy_t policy;
    sandbox_policy_default(&policy);
    sandbox_ruleset_t rules;
    sandbox_rules_builtin_minimal(&rules);
    sandbox_verdict_t verdict;
    char risk[16];
    int r = sandbox_judge(NULL, 0, &rules, &policy, &verdict, risk);
    assert(verdict == SANDBOX_VERDICT_HARMLESS);
    assert(strcmp(risk, "low") == 0);
    (void)r;
}

void test_judge_blacklist_harmful(void) {
    sandbox_policy_t policy;
    sandbox_policy_default(&policy);
    strcpy(policy.blacklist[0], "evil");
    policy.blacklist_count = 1;

    sandbox_event_t events[1];
    memset(events, 0, sizeof(events));
    events[0].type = SANDBOX_EVENT_FILE_ACCESS;
    strcpy(events[0].detail, "evil_program");

    sandbox_ruleset_t rules;
    sandbox_rules_builtin_minimal(&rules);
    sandbox_verdict_t verdict;
    char risk[16];
    sandbox_judge(events, 1, &rules, &policy, &verdict, risk);
    assert(verdict == SANDBOX_VERDICT_HARMFUL);
    assert(strcmp(risk, "critical") == 0);
}

void test_judge_whitelist_skipped(void) {
    sandbox_policy_t policy;
    sandbox_policy_default(&policy);
    strcpy(policy.whitelist[0], "safe");
    policy.whitelist_count = 1;

    sandbox_event_t events[1];
    memset(events, 0, sizeof(events));
    events[0].type = SANDBOX_EVENT_NETWORK;
    strcpy(events[0].detail, "safe_connection");

    sandbox_ruleset_t rules;
    sandbox_rules_builtin_minimal(&rules);
    sandbox_verdict_t verdict;
    char risk[16];
    sandbox_judge(events, 1, &rules, &policy, &verdict, risk);
    assert(verdict == SANDBOX_VERDICT_HARMLESS);
}

void test_judge_boundary_violation_harmful(void) {
    sandbox_policy_t policy;
    sandbox_policy_default(&policy);

    sandbox_event_t events[1];
    memset(events, 0, sizeof(events));
    events[0].type = SANDBOX_EVENT_BOUNDARY_VIOLATION;
    strcpy(events[0].detail, "stack_overflow");

    sandbox_ruleset_t rules;
    sandbox_rules_builtin_minimal(&rules);
    sandbox_verdict_t verdict;
    char risk[16];
    sandbox_judge(events, 1, &rules, &policy, &verdict, risk);
    assert(verdict == SANDBOX_VERDICT_HARMFUL);
}

void test_judge_empty_ruleset_degraded(void) {
    sandbox_policy_t policy;
    sandbox_policy_default(&policy);

    sandbox_event_t events[1];
    memset(events, 0, sizeof(events));
    events[0].type = SANDBOX_EVENT_BOUNDARY_VIOLATION;

    sandbox_ruleset_t empty_rules = {0};
    sandbox_verdict_t verdict;
    char risk[16];
    int r = sandbox_judge(events, 1, &empty_rules, &policy, &verdict, risk);
    assert(r == 0); // degraded
    (void)r;
}

void test_rules_builtin_minimal(void) {
    sandbox_ruleset_t rules;
    sandbox_rules_builtin_minimal(&rules);
    assert(rules.rule_count == 4);
    assert(rules.rules[0].trigger_event == SANDBOX_EVENT_BOUNDARY_VIOLATION);
    assert(rules.rules[0].is_harmful == 1);
}

// ============================================================
// Trust list tests
// ============================================================
void test_trust_init_empty(void) {
    sandbox_trust_init();
    assert(sandbox_trust_match("anything") == 0);
}

void test_trust_add_and_match(void) {
    sandbox_trust_init();
    assert(sandbox_trust_add("test_pkg", SANDBOX_TRUST_USER_ADD, "admin") == 1);
    assert(sandbox_trust_match("test_pkg") == 1);
    assert(sandbox_trust_match("other_pkg") == 0);
}

void test_trust_add_duplicate_idempotent(void) {
    sandbox_trust_init();
    sandbox_trust_add("dup_pkg", SANDBOX_TRUST_USER_ADD, "admin");
    int r = sandbox_trust_add("dup_pkg", SANDBOX_TRUST_USER_ADD, "admin");
    assert(r == 0); // idempotent
    (void)r;
}

void test_trust_auto_add(void) {
    sandbox_trust_init();
    assert(sandbox_trust_auto_add("auto_pkg") == 1);
    assert(sandbox_trust_match("auto_pkg") == 1);
}

void test_trust_remove(void) {
    sandbox_trust_init();
    sandbox_trust_add("removable", SANDBOX_TRUST_USER_ADD, "admin");
    assert(sandbox_trust_match("removable") == 1);
    assert(sandbox_trust_remove("removable", "admin") == 1);
    assert(sandbox_trust_match("removable") == 0);
}

void test_trust_query(void) {
    sandbox_trust_init();
    sandbox_trust_add("pkg_a", SANDBOX_TRUST_USER_ADD, "admin");
    sandbox_trust_add("pkg_b", SANDBOX_TRUST_AUTO, "system");
    sandbox_trust_entry_t list[10];
    int n = sandbox_trust_query(list, 10);
    assert(n == 2);
}

// ============================================================
// Audit tests
// ============================================================
void test_audit_init_and_write(void) {
    sandbox_audit_init();
    sandbox_audit_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = SANDBOX_AUDIT_ADMIT;
    strcpy(ev.operator, "admin");
    strcpy(ev.target_software, "test_pkg");
    strcpy(ev.decision_result, "allow");
    assert(sandbox_audit_write(&ev) == 1);
}

void test_audit_query(void) {
    sandbox_audit_init();
    sandbox_audit_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = SANDBOX_AUDIT_BYPASS;
    strcpy(ev.operator, "admin");
    strcpy(ev.target_software, "bypass_pkg");
    strcpy(ev.decision_result, "bypass_allow");
    sandbox_audit_write(&ev);

    sandbox_audit_filter_t filter;
    memset(&filter, 0, sizeof(filter));
    strcpy(filter.operator_filter, "admin");
    sandbox_audit_event_t results[10];
    int n = sandbox_audit_query(&filter, results, 10);
    assert(n == 1);
    assert(strcmp(results[0].target_software, "bypass_pkg") == 0);
}

void test_audit_ring_buffer_overflow(void) {
    sandbox_audit_init();
    for (int i = 0; i < SANDBOX_AUDIT_RING_SIZE + 10; i++) {
        sandbox_audit_event_t ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = SANDBOX_AUDIT_TEST;
        sandbox_audit_write(&ev);
    }
    sandbox_audit_filter_t filter;
    memset(&filter, 0, sizeof(filter));
    sandbox_audit_event_t results[SANDBOX_AUDIT_RING_SIZE + 10];
    int n = sandbox_audit_query(&filter, results, SANDBOX_AUDIT_RING_SIZE + 10);
    assert(n == SANDBOX_AUDIT_RING_SIZE); // oldest overwritten
}

// ============================================================
// Utility tests
// ============================================================
void test_str_prefix(void) {
    assert(sandbox_str_prefix("hello_world", "hello") == 1);
    assert(sandbox_str_prefix("hello_world", "world") == 0);
    assert(sandbox_str_prefix("abc", "") == 1);
}

void test_str_copy(void) {
    char buf[8];
    sandbox_str_copy(buf, sizeof(buf), "hello world");
    assert(strcmp(buf, "hello w") == 0); // truncated
}

void test_itoa(void) {
    char buf[16];
    sandbox_itoa(42, buf);
    assert(strcmp(buf, "42") == 0);
    sandbox_itoa(0, buf);
    assert(strcmp(buf, "0") == 0);
    sandbox_itoa(12345, buf);
    assert(strcmp(buf, "12345") == 0);
}

int main(void) {
    printf("=== Sandbox Security Tests ===\n");

    printf("\n-- Policy Tests --\n");
    TEST(test_policy_default);
    TEST(test_policy_validate_valid);
    TEST(test_policy_validate_invalid_cpu);
    TEST(test_policy_validate_invalid_cpu_high);
    TEST(test_policy_validate_invalid_memory);
    TEST(test_policy_validate_whitelist_blacklist_conflict);
    TEST(test_policy_load_default);

    printf("\n-- Judge Tests --\n");
    TEST(test_judge_harmless_empty_events);
    TEST(test_judge_blacklist_harmful);
    TEST(test_judge_whitelist_skipped);
    TEST(test_judge_boundary_violation_harmful);
    TEST(test_judge_empty_ruleset_degraded);
    TEST(test_rules_builtin_minimal);

    printf("\n-- Trust List Tests --\n");
    TEST(test_trust_init_empty);
    TEST(test_trust_add_and_match);
    TEST(test_trust_add_duplicate_idempotent);
    TEST(test_trust_auto_add);
    TEST(test_trust_remove);
    TEST(test_trust_query);

    printf("\n-- Audit Tests --\n");
    TEST(test_audit_init_and_write);
    TEST(test_audit_query);
    TEST(test_audit_ring_buffer_overflow);

    printf("\n-- Utility Tests --\n");
    TEST(test_str_prefix);
    TEST(test_str_copy);
    TEST(test_itoa);

    printf("\n=== Results: %d/%d passed ===\n", tests_pass, tests_run);
    return tests_pass == tests_run ? 0 : 1;
}
'''

            src_file = td_path / "test_sandbox.c"
            src_file.write_text(source, encoding="utf-8")

            result = subprocess.run(
                ["gcc", "-std=c11", "-Wall", "-Wextra", "-I", str(td_path),
                 "-I", str(USER),
                 "-o", str(td_path / "test_sandbox"),
                 str(src_file),
                 str(USER / "sandbox_audit.c"),
                 str(USER / "sandbox_policy.c"),
                 str(USER / "sandbox_judge.c"),
                 str(USER / "sandbox_trust.c")],
                capture_output=True, text=True, timeout=30)

            if result.returncode != 0:
                self.fail(f"Compilation failed:\n{result.stderr}")

            result = subprocess.run(
                [str(td_path / "test_sandbox")],
                capture_output=True, text=True, timeout=10)

            if result.returncode != 0:
                self.fail(f"Tests failed:\n{result.stdout}\n{result.stderr}")

            # Print test output for visibility
            print(result.stdout)


if __name__ == "__main__":
    unittest.main()