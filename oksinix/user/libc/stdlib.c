/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix Userland libc - <stdlib.h> memory allocator, conversions, sort, system
 */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <unistd.h>
#include <sys/wait.h>
#include "syscall_int.h"

/* ========================================================================= */
/* Segregated explicit free-list heap allocator over Linux i386 SYS_brk      */
/* O(1) malloc/free for small blocks, fast first-fit for large blocks.       */
/* ========================================================================= */

#define HEAP_MAGIC    0x4F4B534DU /* "OKSM" */
#define HEAP_NUM_BINS 8

typedef struct HeapBlock {
    unsigned int size;           /* Payload size in bytes (16-byte aligned) */
    unsigned int is_free;
    struct HeapBlock *next_free; /* Next block in free-list bin */
    unsigned int magic;
} HeapBlock;

static HeapBlock *g_free_bins[HEAP_NUM_BINS];
static unsigned int g_brk_cur = 0U;

static unsigned int align16(size_t n)
{
    unsigned int v = (unsigned int)n;
    if (v == 0U) {
        return 16U;
    }
    return (v + 15U) & ~15U;
}

static int heap_bin_for_size(unsigned int sz)
{
    if (sz <= 16U)   return 0;
    if (sz <= 32U)   return 1;
    if (sz <= 64U)   return 2;
    if (sz <= 128U)  return 3;
    if (sz <= 256U)  return 4;
    if (sz <= 512U)  return 5;
    if (sz <= 1024U) return 6;
    return 7;
}

static unsigned int heap_bin_alloc_size(unsigned int need)
{
    if (need <= 16U)   return 16U;
    if (need <= 32U)   return 32U;
    if (need <= 64U)   return 64U;
    if (need <= 128U)  return 128U;
    if (need <= 256U)  return 256U;
    if (need <= 512U)  return 512U;
    if (need <= 1024U) return 1024U;
    return need;
}

static void *heap_grow(unsigned int total_bytes)
{
    unsigned int cur;
    unsigned int req;
    unsigned int got;

    if (g_brk_cur == 0U) {
        g_brk_cur = (unsigned int)__oksinix_int80(__NR_brk, 0U, 0U, 0U, 0U, 0U);
    }
    cur = g_brk_cur;
    if ((cur & 15U) != 0U) {
        unsigned int aligned = (cur + 15U) & ~15U;
        got = (unsigned int)__oksinix_int80(__NR_brk, aligned, 0U, 0U, 0U, 0U);
        if (got >= aligned) {
            cur = aligned;
            g_brk_cur = aligned;
        }
    }
    req = cur + total_bytes;
    if (req >= cur) {
        got = (unsigned int)__oksinix_int80(__NR_brk, req, 0U, 0U, 0U, 0U);
        if (got >= req) {
            g_brk_cur = got;
            return (void *)(uintptr_t)cur;
        }
    }

    /* Fallback to anonymous mmap2 when brk reaches LINUX_BRK_MAX */
    {
        unsigned int map_len = (total_bytes + 4095U) & ~4095U;
        int mret = __oksinix_int80(__NR_mmap2, 0U, map_len,
                                   3U /* PROT_READ|PROT_WRITE */,
                                   0x22U /* MAP_PRIVATE|MAP_ANONYMOUS */,
                                   (unsigned int)(-1));
        if (mret >= 0 || mret < -4095) {
            return (void *)(uintptr_t)(unsigned int)mret;
        }
    }

    errno = ENOMEM;
    return NULL;
}

void *malloc(size_t size)
{
    unsigned int need = heap_bin_alloc_size(align16(size));
    int bin = heap_bin_for_size(need);
    HeapBlock *blk;

    if (bin < HEAP_NUM_BINS - 1) {
        /* Fixed-size small bin: O(1) pop */
        blk = g_free_bins[bin];
        if (blk != NULL) {
            g_free_bins[bin] = blk->next_free;
            blk->next_free = NULL;
            blk->is_free = 0U;
            return (void *)(blk + 1);
        }
    } else {
        /* Large bin: first-fit scan of free large blocks only */
        HeapBlock **pp = &g_free_bins[bin];
        while (*pp != NULL) {
            blk = *pp;
            if (blk->size >= need) {
                *pp = blk->next_free;
                blk->next_free = NULL;
                if (blk->size >= need + (unsigned int)sizeof(HeapBlock) + 32U) {
                    HeapBlock *split = (HeapBlock *)((unsigned char *)(blk + 1) + need);
                    unsigned int rem = blk->size - need - (unsigned int)sizeof(HeapBlock);
                    int sbin = heap_bin_for_size(rem);
                    split->size = rem;
                    split->is_free = 1U;
                    split->magic = HEAP_MAGIC;
                    split->next_free = g_free_bins[sbin];
                    g_free_bins[sbin] = split;
                    blk->size = need;
                }
                blk->is_free = 0U;
                return (void *)(blk + 1);
            }
            pp = &blk->next_free;
        }
    }

    blk = (HeapBlock *)heap_grow((unsigned int)sizeof(HeapBlock) + need);
    if (blk == NULL) {
        return NULL;
    }
    blk->size = need;
    blk->is_free = 0U;
    blk->next_free = NULL;
    blk->magic = HEAP_MAGIC;
    return (void *)(blk + 1);
}

void free(void *ptr)
{
    HeapBlock *blk;
    int bin;
    if (ptr == NULL) {
        return;
    }
    blk = ((HeapBlock *)ptr) - 1;
    if (blk->magic != HEAP_MAGIC || blk->is_free) {
        return;
    }
    blk->is_free = 1U;
    bin = heap_bin_for_size(blk->size);
    blk->next_free = g_free_bins[bin];
    g_free_bins[bin] = blk;
}

void *calloc(size_t nmemb, size_t size)
{
    size_t total;
    void *p;
    if (nmemb != 0U && size > ((size_t)-1) / nmemb) {
        errno = ENOMEM;
        return NULL;
    }
    total = nmemb * size;
    p = malloc(total);
    if (p != NULL) {
        memset(p, 0, total);
    }
    return p;
}

void *realloc(void *ptr, size_t size)
{
    HeapBlock *blk;
    unsigned int need;
    void *np;
    size_t copy_len;

    if (ptr == NULL) {
        return malloc(size);
    }
    if (size == 0U) {
        free(ptr);
        return NULL;
    }

    blk = ((HeapBlock *)ptr) - 1;
    if (blk->magic != HEAP_MAGIC) {
        return NULL;
    }

    need = align16(size);
    if (blk->size >= need) {
        return ptr;
    }

    np = malloc(size);
    if (np == NULL) {
        return NULL;
    }
    copy_len = (blk->size < size) ? (size_t)blk->size : size;
    memcpy(np, ptr, copy_len);
    free(ptr);
    return np;
}

/* ========================================================================= */
/* Process exit & abort                                                      */
/* ========================================================================= */

void exit(int status)
{
    __libc_stdio_flush_all();
    (void)__oksinix_int80(__NR_exit_group, (unsigned int)status, 0U, 0U, 0U, 0U);
    for (;;) {
    }
}

void abort(void)
{
    __libc_stdio_flush_all();
    (void)__oksinix_int80(__NR_exit_group, 134U, 0U, 0U, 0U, 0U);
    for (;;) {
    }
}

/* ========================================================================= */
/* Numeric conversions                                                       */
/* ========================================================================= */

static int digit_val(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'z') return c - 'a' + 10;
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    return -1;
}

unsigned long strtoul(const char *nptr, char **endptr, int base)
{
    const char *s = nptr;
    const char *start;
    int neg = 0;
    int any = 0;
    int overflow = 0;
    unsigned long acc = 0UL;
    unsigned long cutoff;
    unsigned long cutlim;

    while (isspace((unsigned char)*s)) {
        s++;
    }
    if (*s == '-') {
        neg = 1;
        s++;
    } else if (*s == '+') {
        s++;
    }

    if ((base == 0 || base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
        base = 16;
    } else if (base == 0) {
        base = (*s == '0') ? 8 : 10;
    }

    if (base < 2 || base > 36) {
        if (endptr != NULL) {
            *endptr = (char *)(uintptr_t)nptr;
        }
        errno = EINVAL;
        return 0UL;
    }

    start = s;
    cutoff = ULONG_MAX / (unsigned long)base;
    cutlim = ULONG_MAX % (unsigned long)base;

    for (;;) {
        int d = digit_val((unsigned char)*s);
        if (d < 0 || d >= base) {
            break;
        }
        if (acc > cutoff || (acc == cutoff && (unsigned long)d > cutlim)) {
            overflow = 1;
        } else {
            acc = acc * (unsigned long)base + (unsigned long)d;
        }
        any = 1;
        s++;
    }

    if (endptr != NULL) {
        *endptr = (char *)(uintptr_t)(any ? s : (start == nptr ? nptr : nptr));
    }
    if (overflow) {
        errno = ERANGE;
        return ULONG_MAX;
    }
    return neg ? (unsigned long)(-(long)acc) : acc;
}

long strtol(const char *nptr, char **endptr, int base)
{
    const char *s = nptr;
    int neg = 0;
    int any = 0;
    int overflow = 0;
    unsigned long acc = 0UL;
    unsigned long limit;
    unsigned long cutoff;
    unsigned long cutlim;

    while (isspace((unsigned char)*s)) {
        s++;
    }
    if (*s == '-') {
        neg = 1;
        s++;
    } else if (*s == '+') {
        s++;
    }

    if ((base == 0 || base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
        base = 16;
    } else if (base == 0) {
        base = (*s == '0') ? 8 : 10;
    }

    if (base < 2 || base > 36) {
        if (endptr != NULL) {
            *endptr = (char *)(uintptr_t)nptr;
        }
        errno = EINVAL;
        return 0L;
    }

    limit = neg ? ((unsigned long)LONG_MAX + 1UL) : (unsigned long)LONG_MAX;
    cutoff = limit / (unsigned long)base;
    cutlim = limit % (unsigned long)base;

    for (;;) {
        int d = digit_val((unsigned char)*s);
        if (d < 0 || d >= base) {
            break;
        }
        if (acc > cutoff || (acc == cutoff && (unsigned long)d > cutlim)) {
            overflow = 1;
        } else {
            acc = acc * (unsigned long)base + (unsigned long)d;
        }
        any = 1;
        s++;
    }

    if (endptr != NULL) {
        *endptr = (char *)(uintptr_t)(any ? s : nptr);
    }
    if (overflow) {
        errno = ERANGE;
        return neg ? LONG_MIN : LONG_MAX;
    }
    if (neg) {
        if (acc == (unsigned long)LONG_MAX + 1UL) {
            return LONG_MIN;
        }
        return -(long)acc;
    }
    return (long)acc;
}

long atol(const char *nptr)
{
    return strtol(nptr, NULL, 10);
}

int atoi(const char *nptr)
{
    return (int)strtol(nptr, NULL, 10);
}

double atof(const char *nptr)
{
    const char *s = nptr;
    int neg = 0;
    double val = 0.0;
    double frac = 0.1;
    int exp_neg = 0;
    int exp_val = 0;

    while (isspace((unsigned char)*s)) {
        s++;
    }
    if (*s == '-') {
        neg = 1;
        s++;
    } else if (*s == '+') {
        s++;
    }
    while (isdigit((unsigned char)*s)) {
        val = val * 10.0 + (double)(*s - '0');
        s++;
    }
    if (*s == '.') {
        s++;
        while (isdigit((unsigned char)*s)) {
            val += (double)(*s - '0') * frac;
            frac *= 0.1;
            s++;
        }
    }
    if (*s == 'e' || *s == 'E') {
        s++;
        if (*s == '-') {
            exp_neg = 1;
            s++;
        } else if (*s == '+') {
            s++;
        }
        while (isdigit((unsigned char)*s)) {
            if (exp_val < 1000) {
                exp_val = exp_val * 10 + (*s - '0');
            }
            s++;
        }
        while (exp_val > 0) {
            if (exp_neg) {
                val *= 0.1;
            } else {
                val *= 10.0;
            }
            exp_val--;
        }
    }
    return neg ? -val : val;
}

int abs(int j)
{
    return (j < 0) ? -j : j;
}

long labs(long j)
{
    return (j < 0L) ? -j : j;
}

/* ========================================================================= */
/* PRNG, qsort (in-place heapsort), bsearch                                  */
/* ========================================================================= */

static unsigned long g_rand_seed = 1UL;

void srand(unsigned int seed)
{
    g_rand_seed = (unsigned long)seed;
}

int rand(void)
{
    g_rand_seed = g_rand_seed * 1103515245UL + 12345UL;
    return (int)((g_rand_seed >> 16) & 0x7FFFUL);
}

static void swap_bytes(unsigned char *a, unsigned char *b, size_t size)
{
    while (size-- > 0U) {
        unsigned char tmp = *a;
        *a++ = *b;
        *b++ = tmp;
    }
}

static void sift_down(unsigned char *base, size_t start, size_t end, size_t size,
                      int (*compar)(const void *, const void *))
{
    size_t root = start;
    while (root * 2U + 1U <= end) {
        size_t child = root * 2U + 1U;
        size_t swap_idx = root;
        if (compar(base + swap_idx * size, base + child * size) < 0) {
            swap_idx = child;
        }
        if (child + 1U <= end &&
            compar(base + swap_idx * size, base + (child + 1U) * size) < 0) {
            swap_idx = child + 1U;
        }
        if (swap_idx == root) {
            return;
        }
        swap_bytes(base + root * size, base + swap_idx * size, size);
        root = swap_idx;
    }
}

void qsort(void *base, size_t nmemb, size_t size,
           int (*compar)(const void *, const void *))
{
    unsigned char *arr = (unsigned char *)base;
    size_t start;
    size_t end;

    if (nmemb < 2U || size == 0U || base == NULL || compar == NULL) {
        return;
    }
    start = nmemb / 2U;
    while (start > 0U) {
        start--;
        sift_down(arr, start, nmemb - 1U, size, compar);
    }
    end = nmemb - 1U;
    while (end > 0U) {
        swap_bytes(arr, arr + end * size, size);
        end--;
        sift_down(arr, 0U, end, size, compar);
    }
}

void *bsearch(const void *key, const void *base, size_t nmemb, size_t size,
              int (*compar)(const void *, const void *))
{
    const unsigned char *arr = (const unsigned char *)base;
    size_t lo = 0U;
    size_t hi = nmemb;

    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2U;
        const void *elem = arr + mid * size;
        int cmp = compar(key, elem);
        if (cmp == 0) {
            return (void *)(uintptr_t)elem;
        }
        if (cmp < 0) {
            hi = mid;
        } else {
            lo = mid + 1U;
        }
    }
    return NULL;
}

/* ========================================================================= */
/* Environment and system()                                                  */
/* ========================================================================= */

char *getenv(const char *name)
{
    size_t len;
    int i;
    if (name == NULL || environ == NULL) {
        return NULL;
    }
    len = strlen(name);
    for (i = 0; environ[i] != NULL; i++) {
        if (strncmp(environ[i], name, len) == 0 && environ[i][len] == '=') {
            return environ[i] + len + 1U;
        }
    }
    return NULL;
}

static int split_cmd_argv(char *buf, char **argv, int max_args)
{
    int argc = 0;
    char *p = buf;
    while (*p != '\0' && argc + 1 < max_args) {
        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        if (*p == '"' || *p == '\'') {
            char q = *p++;
            argv[argc++] = p;
            while (*p != '\0' && *p != q) {
                p++;
            }
            if (*p == q) {
                *p++ = '\0';
            }
        } else {
            argv[argc++] = p;
            while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') {
                p++;
            }
            if (*p != '\0') {
                *p++ = '\0';
            }
        }
    }
    argv[argc] = NULL;
    return argc;
}

int system(const char *command)
{
    char cmd_buf[1024];
    char *argv[64];
    int argc;
    pid_t pid;
    int status = 0;

    if (command == NULL) {
        return 1;
    }

    __libc_stdio_flush_all();

    if (strlen(command) >= sizeof(cmd_buf)) {
        return -1;
    }
    strcpy(cmd_buf, command);
    argc = split_cmd_argv(cmd_buf, argv, 64);
    if (argc == 0) {
        return 0;
    }

    pid = fork();
    if (pid < 0) {
        return -1;
    }
    if (pid == 0) {
        execvp(argv[0], argv);
        _exit(127);
    }
    if (waitpid(pid, &status, 0) < 0) {
        return -1;
    }
    return status;
}
