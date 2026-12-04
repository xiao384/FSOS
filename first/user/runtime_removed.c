// Compatibility for historical callers; no embedded language runtime remains.
// Keep old sources in the repository without linking them into delivered kernels.
#include "lang.h"
#include "module.h"
#include "mp_port/mp_entry.h"
#include <stddef.h>

void lang_init(void) {}
lang_runtime_t* lang_find(const char* name) { (void)name; return NULL; }
int lang_count(void) { return 0; }
lang_runtime_t* lang_get(int index) { (void)index; return NULL; }
int lang_is_active(const char* name) { (void)name; return 0; }
int lang_launch(const char* name, const char* source, const char* process) {
    (void)name; (void)source; (void)process;
    return -1;
}
void lang_shutdown_all(void) {}

int mp_available(void) { return 0; }
const char* mp_unavailable_reason(void) {
    return "Embedded language runtimes have been removed from FSOS.";
}
int mp_fsos_run(int mode) { (void)mode; return 0; }
int mp_fsos_run_str(const char* source) { (void)source; return -1; }
int mp_fsos_run_buffered(void) { return 0; }
void mp_fsos_prefetch(void) {}

int mod_load_run(const char* name, const char* source, const char* process) {
    (void)name; (void)source; (void)process;
    return -1;
}
void console_emit(char c) { (void)c; }
void console_clear(void) {}
int console_drain(char* buffer, int size) {
    if (buffer && size > 0) buffer[0] = 0;
    return 0;
}
void module_exec_begin(uint32_t timeout_ms) { (void)timeout_ms; }
void module_exec_end(void) {}
int module_exec_expired(void) { return -1; }
