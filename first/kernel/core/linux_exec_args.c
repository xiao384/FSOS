#include "linux_exec_args.h"
#include "uaccess.h"
#include <stdint.h>

static void args_clear(linux_exec_args_t* out) {
    uint8_t* bytes = (uint8_t*)out;
    for (unsigned i = 0; i < sizeof(*out); i++) bytes[i] = 0;
}

static int copy_string(char* dst, const char* src, unsigned max_length) {
    uintptr_t base = (uintptr_t)src;
    for (unsigned i = 0; i <= max_length; i++) {
        if (base > (uintptr_t)-1 - i) return -14;
        char ch;
        if (copy_from_user(&ch, (const void*)(base + i), 1) != 0) return -14;
        dst[i] = ch;
        if (!ch) return 0;
    }
    return -7;
}

static int copy_vector(const char* const* user, char* storage,
                       unsigned max_count, unsigned max_length,
                       const char** vector, int* count) {
    if (!user) return 0;
    uintptr_t base = (uintptr_t)user;
    for (unsigned i = 0; i <= max_count; i++) {
        uintptr_t offset = (uintptr_t)i * sizeof(const char*);
        if (base > (uintptr_t)-1 - offset) return -14;
        const char* str;
        if (copy_from_user(&str, (const void*)(base + offset), sizeof(str)) != 0) return -14;
        if (!str) return 0;
        if (i == max_count) return -7;
        char* dst = storage + i * (max_length + 1);
        int rc = copy_string(dst, str, max_length);
        if (rc != 0) return rc;
        vector[i] = dst;
        *count = (int)i + 1;
    }
    return -7;
}

int linux_exec_args_copy(const char* const* user_argv,
                         const char* const* user_envp,
                         linux_exec_args_t* out) {
    if (!out) return -22;
    args_clear(out);
    int rc = copy_vector(user_argv, &out->arg_data[0][0],
                         LINUX_EXEC_ARG_MAX, LINUX_EXEC_ARG_LENGTH,
                         out->argv, &out->argc);
    if (rc == 0)
        rc = copy_vector(user_envp, &out->env_data[0][0],
                         LINUX_EXEC_ENV_MAX, LINUX_EXEC_ENV_LENGTH,
                         out->envp, &out->envc);
    if (rc != 0) args_clear(out);
    return rc;
}
