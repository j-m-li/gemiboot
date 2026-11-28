/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix Userland libc - Static CRT0 entry bridge (__libc_start_oksinix)
 */

#include <stdlib.h>
#include "syscall_int.h"

extern int main(int argc, char **argv, char **envp);

int __libc_start_oksinix(int argc, char **argv, char **envp);

int __libc_start_oksinix(int argc, char **argv, char **envp)
{
    int rc;
    environ = envp;
    rc = main(argc, argv, envp);
    exit(rc);
    return rc;
}
