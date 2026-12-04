/* Bounded execve argument/environment copying at the user/kernel boundary. */
#ifndef LINUX_EXEC_ARGS_H
#define LINUX_EXEC_ARGS_H

#define LINUX_EXEC_ARG_MAX 8
#define LINUX_EXEC_ENV_MAX 15
#define LINUX_EXEC_ARG_LENGTH 200
#define LINUX_EXEC_ENV_LENGTH 220

typedef struct {
    int argc;
    int envc;
    char arg_data[LINUX_EXEC_ARG_MAX][LINUX_EXEC_ARG_LENGTH + 1];
    char env_data[LINUX_EXEC_ENV_MAX][LINUX_EXEC_ENV_LENGTH + 1];
    const char* argv[LINUX_EXEC_ARG_MAX + 1];
    const char* envp[LINUX_EXEC_ENV_MAX + 1];
} linux_exec_args_t;

/* The caller owns out and must keep it alive while building the new image.
 * NULL input vectors are empty vectors.  In particular out->envp is always an
 * explicit (possibly empty) environment: passing NULL to the image builder
 * would incorrectly inject the launcher's default environment on execve.
 * Returns 0, -EFAULT (-14), -E2BIG (-7), or -EINVAL (-22, NULL out).
 * On failure out is cleared; no partial vector may be used to launch an image.
 * Limits count characters excluding the terminating NUL.  The pointer slot
 * after the last allowed item is checked and must contain NULL. */
int linux_exec_args_copy(const char* const* user_argv,
                         const char* const* user_envp,
                         linux_exec_args_t* out);

#endif
