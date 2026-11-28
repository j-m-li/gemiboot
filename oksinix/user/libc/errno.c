/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix Userland libc - errno, assert, and runtime startup glue
 */

#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include "syscall_int.h"

static int g_errno_val = 0;
char **environ = NULL;

int *__errno_location(void)
{
    return &g_errno_val;
}

int __libc_syscall_ret(int ret)
{
    if (ret < 0 && ret >= -4095) {
        g_errno_val = -ret;
        return -1;
    }
    return ret;
}

void __assert_fail(const char *expr, const char *file, int line, const char *func)
{
    if (func != NULL && func[0] != '\0') {
        fprintf(stderr, "%s:%d: %s: Assertion `%s' failed.\n",
                file ? file : "?", line, func, expr ? expr : "?");
    } else {
        fprintf(stderr, "%s:%d: Assertion `%s' failed.\n",
                file ? file : "?", line, expr ? expr : "?");
    }
    abort();
}

void __cxa_finalize(void *d);
void __gmon_start__(void);

void __cxa_finalize(void *d)
{
    (void)d;
}

void __gmon_start__(void)
{
}

typedef int (*libc_main_fn)(int, char **, char **);
typedef void (*libc_init_fn)(void);

int __libc_start_main(libc_main_fn main_fn, int argc, char **ubp_av,
                      libc_init_fn init_fn, libc_init_fn fini_fn,
                      libc_init_fn rtld_fini_fn, void *stack_end);

int __libc_start_main(libc_main_fn main_fn, int argc, char **ubp_av,
                      libc_init_fn init_fn, libc_init_fn fini_fn,
                      libc_init_fn rtld_fini_fn, void *stack_end)
{
    char **envp;
    int rc;

    (void)fini_fn;
    (void)rtld_fini_fn;
    (void)stack_end;

    if (init_fn != (libc_init_fn)0) {
        init_fn();
    }
    envp = (ubp_av != (char **)0) ? &ubp_av[argc + 1] : (char **)0;
    environ = envp;
    rc = main_fn(argc, ubp_av, envp);
    exit(rc);
    return rc;
}
