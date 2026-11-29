/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix Userland libc - Internal Linux i386 syscall numbers and helpers
 */

#ifndef _OKSINIX_LIBC_SYSCALL_INT_H
#define _OKSINIX_LIBC_SYSCALL_INT_H

#include <errno.h>
#include <stddef.h>

extern int __oksinix_int80(unsigned int nr,
                           unsigned int a1, unsigned int a2,
                           unsigned int a3, unsigned int a4,
                           unsigned int a5);

/* Linux i386 syscall numbers */
#define __NR_exit          1U
#define __NR_fork          2U
#define __NR_read          3U
#define __NR_write         4U
#define __NR_open          5U
#define __NR_close         6U
#define __NR_waitpid       7U
#define __NR_creat         8U
#define __NR_link          9U
#define __NR_unlink        10U
#define __NR_execve        11U
#define __NR_chdir         12U
#define __NR_time          13U
#define __NR_chmod         15U
#define __NR_lseek         19U
#define __NR_getpid        20U
#define __NR_setuid        23U
#define __NR_getuid        24U
#define __NR_pause         29U
#define __NR_access        33U
#define __NR_kill          37U
#define __NR_rename        38U
#define __NR_mkdir         39U
#define __NR_rmdir         40U
#define __NR_dup           41U
#define __NR_pipe          42U
#define __NR_brk           45U
#define __NR_setgid        46U
#define __NR_getgid        47U
#define __NR_geteuid       49U
#define __NR_getegid       50U
#define __NR_ioctl         54U
#define __NR_fcntl         55U
#define __NR_dup2          63U
#define __NR_getppid       64U
#define __NR_symlink       83U
#define __NR_readlink      85U
#define __NR_truncate      92U
#define __NR_ftruncate     93U
#define __NR_fchmod        94U
#define __NR_socketcall    102U
#define __NR_fsync         118U
#define __NR_fchdir        133U
#define __NR_fdatasync     148U
#define __NR_nanosleep     162U
#define __NR_rt_sigaction  174U
#define __NR_getcwd        183U
#define __NR_mmap2         192U
#define __NR_stat64        195U
#define __NR_lstat64       196U
#define __NR_fstat64       197U
#define __NR_getuid32      199U
#define __NR_getgid32      200U
#define __NR_geteuid32     201U
#define __NR_getegid32     202U
#define __NR_setuid32      213U
#define __NR_setgid32      214U
#define __NR_exit_group    252U
#define __NR_clock_settime 264U
#define __NR_clock_gettime 265U
#define __NR_clock_getres  266U
#define __NR_openat        295U
#define __NR_unlinkat      301U
#define __NR_linkat        303U
#define __NR_symlinkat     304U
#define __NR_readlinkat    305U
#define __NR_faccessat     307U
#define __NR_dup3          330U
#define __NR_pipe2         331U

extern char **environ;

int  __libc_syscall_ret(int ret);
void __libc_stdio_flush_all(void);

#endif /* _OKSINIX_LIBC_SYSCALL_INT_H */
