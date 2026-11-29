/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix Userland libc - POSIX wrappers (<unistd.h>, <fcntl.h>, <sys/stat.h>,
 *                         <sys/wait.h>, <signal.h>, <pwd.h>)
 */

#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <signal.h>
#include <pwd.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include "syscall_int.h"

/* Kernel i386 stat64 layout (96 bytes) */
struct kstat64 {
    unsigned int st_dev_lo;
    unsigned int st_dev_hi;
    unsigned int pad0;
    unsigned int __st_ino;
    unsigned int st_mode;
    unsigned int st_nlink;
    unsigned int st_uid;
    unsigned int st_gid;
    unsigned int st_rdev_lo;
    unsigned int st_rdev_hi;
    unsigned int pad3;
    unsigned int st_size_lo;
    unsigned int st_size_hi;
    unsigned int st_blksize;
    unsigned int st_blocks_lo;
    unsigned int st_blocks_hi;
    unsigned int st_atime;
    unsigned int st_atime_nsec;
    unsigned int st_mtime;
    unsigned int st_mtime_nsec;
    unsigned int st_ctime;
    unsigned int st_ctime_nsec;
    unsigned int st_ino_lo;
    unsigned int st_ino_hi;
};

static void kstat64_to_stat(const struct kstat64 *k, struct stat *st)
{
    memset(st, 0, sizeof(*st));
    st->st_dev = k->st_dev_lo;
    st->st_ino = k->st_ino_lo ? k->st_ino_lo : k->__st_ino;
    st->st_mode = k->st_mode;
    st->st_nlink = k->st_nlink;
    st->st_uid = k->st_uid;
    st->st_gid = k->st_gid;
    st->st_rdev = k->st_rdev_lo;
    st->st_size = (off_t)k->st_size_lo;
    st->st_blksize = (blksize_t)k->st_blksize;
    st->st_blocks = (blkcnt_t)k->st_blocks_lo;
    st->st_atime = (time_t)k->st_atime;
    st->st_atime_nsec = k->st_atime_nsec;
    st->st_mtime = (time_t)k->st_mtime;
    st->st_mtime_nsec = k->st_mtime_nsec;
    st->st_ctime = (time_t)k->st_ctime;
    st->st_ctime_nsec = k->st_ctime_nsec;
}

/* ========================================================================= */
/* <fcntl.h>                                                                 */
/* ========================================================================= */

int open(const char *pathname, int flags, ...)
{
    unsigned int mode = 0U;
    if ((flags & O_CREAT) != 0) {
        va_list ap;
        va_start(ap, flags);
        mode = va_arg(ap, unsigned int);
        va_end(ap);
    }
    return __libc_syscall_ret(__oksinix_int80(__NR_openat,
                                              (unsigned int)AT_FDCWD,
                                              (unsigned int)(uintptr_t)pathname,
                                              (unsigned int)flags,
                                              mode, 0U));
}

int openat(int dirfd, const char *pathname, int flags, ...)
{
    unsigned int mode = 0U;
    if ((flags & O_CREAT) != 0) {
        va_list ap;
        va_start(ap, flags);
        mode = va_arg(ap, unsigned int);
        va_end(ap);
    }
    return __libc_syscall_ret(__oksinix_int80(__NR_openat,
                                              (unsigned int)dirfd,
                                              (unsigned int)(uintptr_t)pathname,
                                              (unsigned int)flags,
                                              mode, 0U));
}

int creat(const char *pathname, mode_t mode)
{
    return open(pathname, O_CREAT | O_WRONLY | O_TRUNC, mode);
}

int fcntl(int fd, int cmd, ...)
{
    unsigned int arg = 0U;
    va_list ap;
    va_start(ap, cmd);
    arg = va_arg(ap, unsigned int);
    va_end(ap);
    return __libc_syscall_ret(__oksinix_int80(__NR_fcntl,
                                              (unsigned int)fd,
                                              (unsigned int)cmd,
                                              arg, 0U, 0U));
}

int ioctl(int fd, unsigned long request, ...)
{
    unsigned int arg = 0U;
    va_list ap;
    va_start(ap, request);
    arg = va_arg(ap, unsigned int);
    va_end(ap);
    return __libc_syscall_ret(__oksinix_int80(__NR_ioctl,
                                              (unsigned int)fd,
                                              (unsigned int)request,
                                              arg, 0U, 0U));
}

/* ========================================================================= */
/* <unistd.h> File I/O and descriptor management                             */
/* ========================================================================= */

ssize_t read(int fd, void *buf, size_t count)
{
    return (ssize_t)__libc_syscall_ret(__oksinix_int80(__NR_read,
                                                       (unsigned int)fd,
                                                       (unsigned int)(uintptr_t)buf,
                                                       (unsigned int)count, 0U, 0U));
}

ssize_t write(int fd, const void *buf, size_t count)
{
    return (ssize_t)__libc_syscall_ret(__oksinix_int80(__NR_write,
                                                       (unsigned int)fd,
                                                       (unsigned int)(uintptr_t)buf,
                                                       (unsigned int)count, 0U, 0U));
}

int close(int fd)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_close, (unsigned int)fd, 0U, 0U, 0U, 0U));
}

off_t lseek(int fd, off_t offset, int whence)
{
    return (off_t)__libc_syscall_ret(__oksinix_int80(__NR_lseek,
                                                     (unsigned int)fd,
                                                     (unsigned int)offset,
                                                     (unsigned int)whence, 0U, 0U));
}

int dup(int oldfd)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_dup, (unsigned int)oldfd, 0U, 0U, 0U, 0U));
}

int dup2(int oldfd, int newfd)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_dup2,
                                              (unsigned int)oldfd,
                                              (unsigned int)newfd, 0U, 0U, 0U));
}

int dup3(int oldfd, int newfd, int flags)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_dup3,
                                              (unsigned int)oldfd,
                                              (unsigned int)newfd,
                                              (unsigned int)flags, 0U, 0U));
}

int pipe(int pipefd[2])
{
    return __libc_syscall_ret(__oksinix_int80(__NR_pipe,
                                              (unsigned int)(uintptr_t)pipefd,
                                              0U, 0U, 0U, 0U));
}

int pipe2(int pipefd[2], int flags)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_pipe2,
                                              (unsigned int)(uintptr_t)pipefd,
                                              (unsigned int)flags, 0U, 0U, 0U));
}

int fsync(int fd)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_fsync, (unsigned int)fd, 0U, 0U, 0U, 0U));
}

int fdatasync(int fd)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_fdatasync, (unsigned int)fd, 0U, 0U, 0U, 0U));
}

int ftruncate(int fd, off_t length)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_ftruncate,
                                              (unsigned int)fd,
                                              (unsigned int)length, 0U, 0U, 0U));
}

int truncate(const char *path, off_t length)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_truncate,
                                              (unsigned int)(uintptr_t)path,
                                              (unsigned int)length, 0U, 0U, 0U));
}

int isatty(int fd)
{
    unsigned char termios_buf[64];
    int r = __oksinix_int80(__NR_ioctl, (unsigned int)fd, 0x5401U /* TCGETS */,
                            (unsigned int)(uintptr_t)termios_buf, 0U, 0U);
    if (r < 0) {
        errno = ENOTTY;
        return 0;
    }
    return 1;
}

char *ttyname(int fd)
{
    static char name[] = "/dev/tty";
    if (!isatty(fd)) {
        return NULL;
    }
    return name;
}

/* ========================================================================= */
/* <unistd.h> File system operations                                         */
/* ========================================================================= */

int unlink(const char *pathname)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_unlink,
                                              (unsigned int)(uintptr_t)pathname,
                                              0U, 0U, 0U, 0U));
}

int unlinkat(int dirfd, const char *pathname, int flags)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_unlinkat,
                                              (unsigned int)dirfd,
                                              (unsigned int)(uintptr_t)pathname,
                                              (unsigned int)flags, 0U, 0U));
}

int rmdir(const char *pathname)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_rmdir,
                                              (unsigned int)(uintptr_t)pathname,
                                              0U, 0U, 0U, 0U));
}

int link(const char *oldpath, const char *newpath)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_link,
                                              (unsigned int)(uintptr_t)oldpath,
                                              (unsigned int)(uintptr_t)newpath,
                                              0U, 0U, 0U));
}

int linkat(int olddirfd, const char *oldpath, int newdirfd, const char *newpath, int flags)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_linkat,
                                              (unsigned int)olddirfd,
                                              (unsigned int)(uintptr_t)oldpath,
                                              (unsigned int)newdirfd,
                                              (unsigned int)(uintptr_t)newpath,
                                              (unsigned int)flags));
}

int symlink(const char *target, const char *linkpath)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_symlink,
                                              (unsigned int)(uintptr_t)target,
                                              (unsigned int)(uintptr_t)linkpath,
                                              0U, 0U, 0U));
}

int symlinkat(const char *target, int newdirfd, const char *linkpath)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_symlinkat,
                                              (unsigned int)(uintptr_t)target,
                                              (unsigned int)newdirfd,
                                              (unsigned int)(uintptr_t)linkpath,
                                              0U, 0U));
}

ssize_t readlink(const char *pathname, char *buf, size_t bufsiz)
{
    return (ssize_t)__libc_syscall_ret(__oksinix_int80(__NR_readlink,
                                                       (unsigned int)(uintptr_t)pathname,
                                                       (unsigned int)(uintptr_t)buf,
                                                       (unsigned int)bufsiz, 0U, 0U));
}

ssize_t readlinkat(int dirfd, const char *pathname, char *buf, size_t bufsiz)
{
    return (ssize_t)__libc_syscall_ret(__oksinix_int80(__NR_readlinkat,
                                                       (unsigned int)dirfd,
                                                       (unsigned int)(uintptr_t)pathname,
                                                       (unsigned int)(uintptr_t)buf,
                                                       (unsigned int)bufsiz, 0U));
}

int chdir(const char *path)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_chdir,
                                              (unsigned int)(uintptr_t)path,
                                              0U, 0U, 0U, 0U));
}

int fchdir(int fd)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_fchdir, (unsigned int)fd, 0U, 0U, 0U, 0U));
}

char *getcwd(char *buf, size_t size)
{
    int r;
    if (buf == NULL || size == 0U) {
        errno = EINVAL;
        return NULL;
    }
    r = __libc_syscall_ret(__oksinix_int80(__NR_getcwd,
                                           (unsigned int)(uintptr_t)buf,
                                           (unsigned int)size, 0U, 0U, 0U));
    return (r < 0) ? NULL : buf;
}

int access(const char *pathname, int mode)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_access,
                                              (unsigned int)(uintptr_t)pathname,
                                              (unsigned int)mode, 0U, 0U, 0U));
}

int faccessat(int dirfd, const char *pathname, int mode, int flags)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_faccessat,
                                              (unsigned int)dirfd,
                                              (unsigned int)(uintptr_t)pathname,
                                              (unsigned int)mode,
                                              (unsigned int)flags, 0U));
}

/* ========================================================================= */
/* <unistd.h> Process management, sleep, brk/sbrk                            */
/* ========================================================================= */

pid_t fork(void)
{
    return (pid_t)__libc_syscall_ret(__oksinix_int80(__NR_fork, 0U, 0U, 0U, 0U, 0U));
}

pid_t getpid(void)
{
    return (pid_t)__oksinix_int80(__NR_getpid, 0U, 0U, 0U, 0U, 0U);
}

pid_t getppid(void)
{
    return (pid_t)__oksinix_int80(__NR_getppid, 0U, 0U, 0U, 0U, 0U);
}

uid_t getuid(void)
{
    return (uid_t)__oksinix_int80(__NR_getuid32, 0U, 0U, 0U, 0U, 0U);
}

uid_t geteuid(void)
{
    return (uid_t)__oksinix_int80(__NR_geteuid32, 0U, 0U, 0U, 0U, 0U);
}

gid_t getgid(void)
{
    return (gid_t)__oksinix_int80(__NR_getgid32, 0U, 0U, 0U, 0U, 0U);
}

gid_t getegid(void)
{
    return (gid_t)__oksinix_int80(__NR_getegid32, 0U, 0U, 0U, 0U, 0U);
}

int setuid(uid_t uid)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_setuid32, (unsigned int)uid, 0U, 0U, 0U, 0U));
}

int setgid(gid_t gid)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_setgid32, (unsigned int)gid, 0U, 0U, 0U, 0U));
}

int seteuid(uid_t euid)
{
    return setuid(euid);
}

int setegid(gid_t egid)
{
    return setgid(egid);
}

int execve(const char *pathname, char *const argv[], char *const envp[])
{
    return __libc_syscall_ret(__oksinix_int80(__NR_execve,
                                              (unsigned int)(uintptr_t)pathname,
                                              (unsigned int)(uintptr_t)argv,
                                              (unsigned int)(uintptr_t)envp,
                                              0U, 0U));
}

int execv(const char *path, char *const argv[])
{
    return execve(path, argv, environ);
}

int execvp(const char *file, char *const argv[])
{
    static const char *const default_dirs[] = { "/mnt", "/bin", "/usr/bin", NULL };
    char cand[512];
    int i;

    if (file == NULL || file[0] == '\0') {
        errno = ENOENT;
        return -1;
    }
    if (strchr(file, '/') != NULL) {
        return execve(file, argv, environ);
    }
    for (i = 0; default_dirs[i] != NULL; i++) {
        size_t dlen = strlen(default_dirs[i]);
        size_t flen = strlen(file);
        if (dlen + flen + 2U < sizeof(cand)) {
            memcpy(cand, default_dirs[i], dlen);
            cand[dlen] = '/';
            memcpy(cand + dlen + 1U, file, flen + 1U);
            (void)execve(cand, argv, environ);
        }
    }
    errno = ENOENT;
    return -1;
}

void _exit(int status)
{
    (void)__oksinix_int80(__NR_exit_group, (unsigned int)status, 0U, 0U, 0U, 0U);
    for (;;) {
    }
}

unsigned int sleep(unsigned int seconds)
{
    struct timespec req;
    struct timespec rem;
    req.tv_sec = (time_t)seconds;
    req.tv_nsec = 0L;
    rem.tv_sec = 0;
    rem.tv_nsec = 0L;
    if (nanosleep(&req, &rem) < 0) {
        return (unsigned int)rem.tv_sec;
    }
    return 0U;
}

int usleep(unsigned long usec)
{
    struct timespec req;
    req.tv_sec = (time_t)(usec / 1000000UL);
    req.tv_nsec = (long)((usec % 1000000UL) * 1000UL);
    return nanosleep(&req, NULL);
}

int pause(void)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_pause, 0U, 0U, 0U, 0U, 0U));
}

int brk(void *addr)
{
    unsigned int req = (unsigned int)(uintptr_t)addr;
    unsigned int got = (unsigned int)__oksinix_int80(__NR_brk, req, 0U, 0U, 0U, 0U);
    if (got < req) {
        errno = ENOMEM;
        return -1;
    }
    return 0;
}

void *sbrk(intptr_t increment)
{
    unsigned int cur = (unsigned int)__oksinix_int80(__NR_brk, 0U, 0U, 0U, 0U, 0U);
    unsigned int req;
    unsigned int got;
    if (increment == 0) {
        return (void *)(uintptr_t)cur;
    }
    req = (unsigned int)((intptr_t)cur + increment);
    got = (unsigned int)__oksinix_int80(__NR_brk, req, 0U, 0U, 0U, 0U);
    if (got != req) {
        errno = ENOMEM;
        return (void *)(intptr_t)(-1);
    }
    return (void *)(uintptr_t)cur;
}

long sysconf(int name)
{
    if (name == 30) { /* _SC_PAGESIZE */
        return 4096L;
    }
    if (name == 2) {  /* _SC_CLK_TCK */
        return 100L;
    }
    return -1L;
}

/* ========================================================================= */
/* <sys/stat.h>                                                              */
/* ========================================================================= */

int stat(const char *path, struct stat *buf)
{
    struct kstat64 ks;
    int r;
    if (buf == NULL) {
        errno = EFAULT;
        return -1;
    }
    r = __libc_syscall_ret(__oksinix_int80(__NR_stat64,
                                           (unsigned int)(uintptr_t)path,
                                           (unsigned int)(uintptr_t)&ks,
                                           0U, 0U, 0U));
    if (r == 0) {
        kstat64_to_stat(&ks, buf);
    }
    return r;
}

int lstat(const char *path, struct stat *buf)
{
    struct kstat64 ks;
    int r;
    if (buf == NULL) {
        errno = EFAULT;
        return -1;
    }
    r = __libc_syscall_ret(__oksinix_int80(__NR_lstat64,
                                           (unsigned int)(uintptr_t)path,
                                           (unsigned int)(uintptr_t)&ks,
                                           0U, 0U, 0U));
    if (r == 0) {
        kstat64_to_stat(&ks, buf);
    }
    return r;
}

int fstat(int fd, struct stat *buf)
{
    struct kstat64 ks;
    int r;
    if (buf == NULL) {
        errno = EFAULT;
        return -1;
    }
    r = __libc_syscall_ret(__oksinix_int80(__NR_fstat64,
                                           (unsigned int)fd,
                                           (unsigned int)(uintptr_t)&ks,
                                           0U, 0U, 0U));
    if (r == 0) {
        kstat64_to_stat(&ks, buf);
    }
    return r;
}

int chmod(const char *path, mode_t mode)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_chmod,
                                              (unsigned int)(uintptr_t)path,
                                              (unsigned int)mode, 0U, 0U, 0U));
}

int fchmod(int fd, mode_t mode)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_fchmod,
                                              (unsigned int)fd,
                                              (unsigned int)mode, 0U, 0U, 0U));
}

int mkdir(const char *path, mode_t mode)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_mkdir,
                                              (unsigned int)(uintptr_t)path,
                                              (unsigned int)mode, 0U, 0U, 0U));
}

/* ========================================================================= */
/* <sys/wait.h>                                                              */
/* ========================================================================= */

pid_t waitpid(pid_t pid, int *status, int options)
{
    return (pid_t)__libc_syscall_ret(__oksinix_int80(__NR_waitpid,
                                                     (unsigned int)pid,
                                                     (unsigned int)(uintptr_t)status,
                                                     (unsigned int)options, 0U, 0U));
}

pid_t wait(int *status)
{
    return waitpid(-1, status, 0);
}

/* ========================================================================= */
/* <signal.h>                                                                */
/* ========================================================================= */

static sighandler_t g_sig_handlers[32];

void (*signal(int signum, void (*handler)(int)))(int)
{
    sighandler_t prev;
    if (signum <= 0 || signum >= 32) {
        errno = EINVAL;
        return SIG_ERR;
    }
    prev = g_sig_handlers[signum];
    g_sig_handlers[signum] = handler;
    return prev;
}

int kill(pid_t pid, int sig)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_kill,
                                              (unsigned int)pid,
                                              (unsigned int)sig, 0U, 0U, 0U));
}

int raise(int sig)
{
    if (sig > 0 && sig < 32 && g_sig_handlers[sig] != SIG_DFL && g_sig_handlers[sig] != SIG_IGN) {
        g_sig_handlers[sig](sig);
        return 0;
    }
    return kill(getpid(), sig);
}

/* ========================================================================= */
/* <pwd.h>                                                                   */
/* ========================================================================= */

static char g_pw_name[]   = "root";
static char g_pw_passwd[] = "x";
static char g_pw_gecos[]  = "Oksinix User";
static char g_pw_dir[]    = "/";
static char g_pw_shell[]  = "/bin/sh";

static struct passwd g_root_pw = {
    g_pw_name,
    g_pw_passwd,
    0U,
    0U,
    g_pw_gecos,
    g_pw_dir,
    g_pw_shell
};

struct passwd *getpwuid(uid_t uid)
{
    if (uid == 0U) {
        return &g_root_pw;
    }
    return NULL;
}

struct passwd *getpwnam(const char *name)
{
    if (name != NULL && strcmp(name, "root") == 0) {
        return &g_root_pw;
    }
    return NULL;
}

int getpwuid_r(uid_t uid, struct passwd *pwd, char *buf, size_t buflen, struct passwd **result)
{
    (void)buf;
    (void)buflen;
    if (uid == 0U && pwd != NULL) {
        *pwd = g_root_pw;
        if (result != NULL) *result = pwd;
        return 0;
    }
    if (result != NULL) *result = NULL;
    return ENOENT;
}

int getpwnam_r(const char *name, struct passwd *pwd, char *buf, size_t buflen, struct passwd **result)
{
    (void)buf;
    (void)buflen;
    if (name != NULL && strcmp(name, "root") == 0 && pwd != NULL) {
        *pwd = g_root_pw;
        if (result != NULL) *result = pwd;
        return 0;
    }
    if (result != NULL) *result = NULL;
    return ENOENT;
}
