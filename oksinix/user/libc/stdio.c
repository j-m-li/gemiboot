/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix Userland libc - <stdio.h> buffered FILE I/O and printf family
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stdarg.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include "syscall_int.h"

#define STDIO_MAX_FILES 32
#define STDIO_BUF_SIZE  4096

#define FILE_FLAG_INUSE  0x01
#define FILE_FLAG_READ   0x02
#define FILE_FLAG_WRITE  0x04
#define FILE_FLAG_APPEND 0x08
#define FILE_FLAG_EOF    0x10
#define FILE_FLAG_ERR    0x20
#define FILE_FLAG_UNGET  0x40
#define FILE_FLAG_STATIC 0x80

#define BUF_DIR_NONE  0
#define BUF_DIR_READ  1
#define BUF_DIR_WRITE 2

struct FILE {
    int fd;
    int flags;
    int bufmode;
    int unget_ch;
    int buf_dir;
    size_t buf_pos;
    size_t buf_len;
    unsigned char buf[STDIO_BUF_SIZE];
};

static FILE g_files[STDIO_MAX_FILES];
static int g_stdio_initialized = 0;

FILE *stdin  = &g_files[0];
FILE *stdout = &g_files[1];
FILE *stderr = &g_files[2];

static void stdio_init_once(void)
{
    if (g_stdio_initialized) {
        return;
    }
    g_stdio_initialized = 1;

    g_files[0].fd = 0;
    g_files[0].flags = FILE_FLAG_INUSE | FILE_FLAG_READ | FILE_FLAG_STATIC;
    g_files[0].bufmode = _IONBF;

    g_files[1].fd = 1;
    g_files[1].flags = FILE_FLAG_INUSE | FILE_FLAG_WRITE | FILE_FLAG_STATIC;
    g_files[1].bufmode = _IOLBF;

    g_files[2].fd = 2;
    g_files[2].flags = FILE_FLAG_INUSE | FILE_FLAG_WRITE | FILE_FLAG_STATIC;
    g_files[2].bufmode = _IONBF;
}

static int file_flush_write(FILE *fp)
{
    size_t sent = 0U;
    if (fp == NULL || fp->buf_dir != BUF_DIR_WRITE) {
        return 0;
    }
    while (sent < fp->buf_pos) {
        ssize_t n = write(fp->fd, fp->buf + sent, fp->buf_pos - sent);
        if (n <= 0) {
            fp->flags |= FILE_FLAG_ERR;
            return EOF;
        }
        sent += (size_t)n;
    }
    fp->buf_pos = 0U;
    fp->buf_len = 0U;
    fp->buf_dir = BUF_DIR_NONE;
    return 0;
}

void __libc_stdio_flush_all(void)
{
    int i;
    stdio_init_once();
    for (i = 0; i < STDIO_MAX_FILES; i++) {
        if ((g_files[i].flags & FILE_FLAG_INUSE) != 0 &&
            g_files[i].buf_dir == BUF_DIR_WRITE) {
            (void)file_flush_write(&g_files[i]);
        }
    }
}

int fflush(FILE *stream)
{
    stdio_init_once();
    if (stream == NULL) {
        __libc_stdio_flush_all();
        return 0;
    }
    if (stream->buf_dir == BUF_DIR_WRITE) {
        return file_flush_write(stream);
    }
    if (stream->buf_dir == BUF_DIR_READ) {
        if (stream->buf_pos < stream->buf_len) {
            long back = (long)(stream->buf_len - stream->buf_pos);
            (void)lseek(stream->fd, -back, SEEK_CUR);
        }
        stream->buf_pos = 0U;
        stream->buf_len = 0U;
        stream->buf_dir = BUF_DIR_NONE;
        stream->flags &= ~FILE_FLAG_UNGET;
    }
    return 0;
}

FILE *fopen(const char *path, const char *mode)
{
    int oflags = 0;
    int fflags = 0;
    int fd;
    int i;
    FILE *fp = NULL;

    stdio_init_once();
    if (path == NULL || mode == NULL || mode[0] == '\0') {
        errno = EINVAL;
        return NULL;
    }

    switch (mode[0]) {
    case 'r':
        oflags = O_RDONLY;
        fflags = FILE_FLAG_READ;
        break;
    case 'w':
        oflags = O_WRONLY | O_CREAT | O_TRUNC;
        fflags = FILE_FLAG_WRITE;
        break;
    case 'a':
        oflags = O_WRONLY | O_CREAT | O_APPEND;
        fflags = FILE_FLAG_WRITE | FILE_FLAG_APPEND;
        break;
    default:
        errno = EINVAL;
        return NULL;
    }

    for (i = 1; mode[i] != '\0'; i++) {
        if (mode[i] == '+') {
            oflags = (oflags & ~O_ACCMODE) | O_RDWR;
            fflags |= FILE_FLAG_READ | FILE_FLAG_WRITE;
        }
    }

    for (i = 3; i < STDIO_MAX_FILES; i++) {
        if ((g_files[i].flags & FILE_FLAG_INUSE) == 0) {
            fp = &g_files[i];
            break;
        }
    }
    if (fp == NULL) {
        errno = EMFILE;
        return NULL;
    }

    fd = open(path, oflags, 0644);
    if (fd < 0) {
        return NULL;
    }

    memset(fp, 0, sizeof(*fp));
    fp->fd = fd;
    fp->flags = fflags | FILE_FLAG_INUSE;
    fp->bufmode = _IOFBF;
    fp->buf_dir = BUF_DIR_NONE;
    return fp;
}

int fclose(FILE *fp)
{
    int rc = 0;
    stdio_init_once();
    if (fp == NULL || (fp->flags & FILE_FLAG_INUSE) == 0) {
        return EOF;
    }
    if (file_flush_write(fp) != 0) {
        rc = EOF;
    }
    if (close(fp->fd) < 0) {
        rc = EOF;
    }
    if ((fp->flags & FILE_FLAG_STATIC) == 0) {
        fp->flags = 0;
        fp->fd = -1;
    }
    return rc;
}

size_t fread(void *ptr, size_t size, size_t nmemb, FILE *stream)
{
    unsigned char *out = (unsigned char *)ptr;
    size_t total;
    size_t done = 0U;

    stdio_init_once();
    if (stream == NULL || size == 0U || nmemb == 0U) {
        return 0U;
    }
    if (stream->buf_dir == BUF_DIR_WRITE) {
        (void)file_flush_write(stream);
    }

    total = size * nmemb;

    if ((stream->flags & FILE_FLAG_UNGET) != 0 && done < total) {
        out[done++] = (unsigned char)stream->unget_ch;
        stream->flags &= ~FILE_FLAG_UNGET;
    }

    while (done < total) {
        if (stream->buf_dir == BUF_DIR_READ && stream->buf_pos < stream->buf_len) {
            size_t avail = stream->buf_len - stream->buf_pos;
            size_t take = total - done;
            if (take > avail) {
                take = avail;
            }
            memcpy(out + done, stream->buf + stream->buf_pos, take);
            stream->buf_pos += take;
            done += take;
            continue;
        }
        if (stream->bufmode == _IONBF || (total - done) >= STDIO_BUF_SIZE) {
            ssize_t n = read(stream->fd, out + done, total - done);
            if (n < 0) {
                stream->flags |= FILE_FLAG_ERR;
                break;
            }
            if (n == 0) {
                stream->flags |= FILE_FLAG_EOF;
                break;
            }
            done += (size_t)n;
        } else {
            ssize_t n = read(stream->fd, stream->buf, STDIO_BUF_SIZE);
            if (n < 0) {
                stream->flags |= FILE_FLAG_ERR;
                break;
            }
            if (n == 0) {
                stream->flags |= FILE_FLAG_EOF;
                break;
            }
            stream->buf_dir = BUF_DIR_READ;
            stream->buf_pos = 0U;
            stream->buf_len = (size_t)n;
        }
    }

    return done / size;
}

size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *stream)
{
    const unsigned char *in = (const unsigned char *)ptr;
    size_t total;
    size_t done = 0U;

    stdio_init_once();
    if (stream == NULL || size == 0U || nmemb == 0U) {
        return 0U;
    }
    if (stream->buf_dir == BUF_DIR_READ) {
        (void)fflush(stream);
    }

    total = size * nmemb;

    if (stream->bufmode == _IONBF) {
        while (done < total) {
            ssize_t n = write(stream->fd, in + done, total - done);
            if (n <= 0) {
                stream->flags |= FILE_FLAG_ERR;
                break;
            }
            done += (size_t)n;
        }
        return done / size;
    }

    while (done < total) {
        size_t space = STDIO_BUF_SIZE - stream->buf_pos;
        size_t chunk = total - done;
        int has_nl = 0;

        if (chunk > space) {
            chunk = space;
        }
        stream->buf_dir = BUF_DIR_WRITE;
        memcpy(stream->buf + stream->buf_pos, in + done, chunk);
        if (stream->bufmode == _IOLBF && memchr(in + done, '\n', chunk) != NULL) {
            has_nl = 1;
        }
        stream->buf_pos += chunk;
        done += chunk;

        if (stream->buf_pos == STDIO_BUF_SIZE || has_nl) {
            if (file_flush_write(stream) != 0) {
                break;
            }
        }
    }

    return done / size;
}

int fseek(FILE *stream, long offset, int whence)
{
    off_t res;
    stdio_init_once();
    if (stream == NULL) {
        return -1;
    }
    if (stream->buf_dir == BUF_DIR_WRITE) {
        if (file_flush_write(stream) != 0) {
            return -1;
        }
    } else if (stream->buf_dir == BUF_DIR_READ) {
        if (whence == SEEK_CUR) {
            long unread = (long)(stream->buf_len - stream->buf_pos);
            offset -= unread;
            if ((stream->flags & FILE_FLAG_UNGET) != 0) {
                offset -= 1L;
            }
        }
        stream->buf_pos = 0U;
        stream->buf_len = 0U;
        stream->buf_dir = BUF_DIR_NONE;
    }
    stream->flags &= ~(FILE_FLAG_EOF | FILE_FLAG_UNGET);
    res = lseek(stream->fd, (off_t)offset, whence);
    return (res < 0) ? -1 : 0;
}

long ftell(FILE *stream)
{
    off_t pos;
    stdio_init_once();
    if (stream == NULL) {
        return -1L;
    }
    pos = lseek(stream->fd, 0L, SEEK_CUR);
    if (pos < 0) {
        return -1L;
    }
    if (stream->buf_dir == BUF_DIR_WRITE) {
        pos += (off_t)stream->buf_pos;
    } else if (stream->buf_dir == BUF_DIR_READ) {
        pos -= (off_t)(stream->buf_len - stream->buf_pos);
        if ((stream->flags & FILE_FLAG_UNGET) != 0) {
            pos -= 1L;
        }
    }
    return (long)pos;
}

int feof(FILE *stream)
{
    return (stream != NULL && (stream->flags & FILE_FLAG_EOF) != 0) ? 1 : 0;
}

int ferror(FILE *stream)
{
    return (stream != NULL && (stream->flags & FILE_FLAG_ERR) != 0) ? 1 : 0;
}

int fgetc(FILE *stream)
{
    unsigned char ch;
    stdio_init_once();
    if (stream == NULL) {
        return EOF;
    }
    if ((stream->flags & FILE_FLAG_UNGET) != 0) {
        stream->flags &= ~FILE_FLAG_UNGET;
        return stream->unget_ch;
    }
    if (stream->buf_dir == BUF_DIR_READ && stream->buf_pos < stream->buf_len) {
        return (int)stream->buf[stream->buf_pos++];
    }
    if (fread(&ch, 1U, 1U, stream) != 1U) {
        return EOF;
    }
    return (int)ch;
}

int ungetc(int c, FILE *stream)
{
    stdio_init_once();
    if (stream == NULL || c == EOF) {
        return EOF;
    }
    stream->unget_ch = (int)(unsigned char)c;
    stream->flags |= FILE_FLAG_UNGET;
    stream->flags &= ~FILE_FLAG_EOF;
    return stream->unget_ch;
}

char *fgets(char *s, int size, FILE *stream)
{
    int i = 0;
    stdio_init_once();
    if (s == NULL || size <= 0 || stream == NULL) {
        return NULL;
    }
    while (i + 1 < size) {
        int ch = fgetc(stream);
        if (ch == EOF) {
            if (i == 0) {
                return NULL;
            }
            break;
        }
        s[i++] = (char)ch;
        if (ch == '\n') {
            break;
        }
    }
    s[i] = '\0';
    return s;
}

int fputc(int c, FILE *stream)
{
    unsigned char ch = (unsigned char)c;
    stdio_init_once();
    if (stream == NULL) {
        return EOF;
    }
    if (stream->bufmode != _IONBF && stream->buf_dir != BUF_DIR_READ &&
        stream->buf_pos < STDIO_BUF_SIZE) {
        stream->buf_dir = BUF_DIR_WRITE;
        stream->buf[stream->buf_pos++] = ch;
        if (stream->buf_pos == STDIO_BUF_SIZE ||
            (stream->bufmode == _IOLBF && ch == '\n')) {
            if (file_flush_write(stream) != 0) {
                return EOF;
            }
        }
        return (int)ch;
    }
    if (fwrite(&ch, 1U, 1U, stream) != 1U) {
        return EOF;
    }
    return (int)ch;
}

int fputs(const char *s, FILE *stream)
{
    size_t len;
    stdio_init_once();
    if (s == NULL || stream == NULL) {
        return EOF;
    }
    len = strlen(s);
    if (len == 0U) {
        return 0;
    }
    return (fwrite(s, 1U, len, stream) == len) ? 0 : EOF;
}

int getc(FILE *stream)
{
    return fgetc(stream);
}

int getchar(void)
{
    return fgetc(stdin);
}

int putc(int c, FILE *stream)
{
    return fputc(c, stream);
}

int putchar(int c)
{
    return fputc(c, stdout);
}

int puts(const char *s)
{
    stdio_init_once();
    if (s == NULL) {
        s = "(null)";
    }
    if (fputs(s, stdout) == EOF) {
        return EOF;
    }
    if (fputc('\n', stdout) == EOF) {
        return EOF;
    }
    return 0;
}

int remove(const char *pathname)
{
    if (unlink(pathname) == 0) {
        return 0;
    }
    return rmdir(pathname);
}

int rename(const char *oldpath, const char *newpath)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_rename,
                                              (unsigned int)(uintptr_t)oldpath,
                                              (unsigned int)(uintptr_t)newpath,
                                              0U, 0U, 0U));
}

/* ========================================================================= */
/* Formatted output (vsnprintf / vfprintf / printf family)                   */
/* ========================================================================= */

typedef struct FmtSink {
    FILE *fp;
    char *buf;
    size_t cap;
    size_t count;
} FmtSink;

static void fmt_emit(FmtSink *sink, char ch)
{
    if (sink->fp != NULL) {
        (void)fputc((unsigned char)ch, sink->fp);
    } else if (sink->buf != NULL && sink->cap > 0U && sink->count + 1U < sink->cap) {
        sink->buf[sink->count] = ch;
    }
    sink->count++;
}

static void fmt_emit_n(FmtSink *sink, const char *s, size_t n)
{
    if (sink->fp != NULL) {
        if (n > 0U) {
            (void)fwrite(s, 1U, n, sink->fp);
        }
        sink->count += n;
    } else {
        size_t i;
        for (i = 0U; i < n; i++) {
            fmt_emit(sink, s[i]);
        }
    }
}

static void fmt_pad(FmtSink *sink, char ch, int n)
{
    while (n-- > 0) {
        fmt_emit(sink, ch);
    }
}

static int fmt_uint(char *out, unsigned long val, unsigned int base, int upper)
{
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    char tmp[32];
    int len = 0;
    int i;

    if (val == 0UL) {
        out[0] = '0';
        return 1;
    }
    while (val != 0UL) {
        tmp[len++] = digits[val % base];
        val /= base;
    }
    for (i = 0; i < len; i++) {
        out[i] = tmp[len - 1 - i];
    }
    return len;
}

static int fmt_double(char *out, double val, int prec, int spec)
{
    int pos = 0;
    int exp10 = 0;
    unsigned long ipart;
    double frac;
    char ibuf[32];
    int ilen;
    int i;

    if (prec < 0) {
        prec = 6;
    }
    if (val != val) {
        strcpy(out, "nan");
        return 3;
    }
    if (val < 0.0) {
        out[pos++] = '-';
        val = -val;
    }
    if (val > 1.0e308) {
        strcpy(out + pos, "inf");
        return pos + 3;
    }

    if (spec == 'e' || spec == 'E' ||
        ((spec == 'g' || spec == 'G') && val != 0.0 && (val < 1.0e-4 || val >= 1.0e6))) {
        if (val != 0.0) {
            while (val >= 10.0) {
                val *= 0.1;
                exp10++;
            }
            while (val < 1.0) {
                val *= 10.0;
                exp10--;
            }
        }
        spec = (spec == 'E' || spec == 'G') ? 'E' : 'e';
    } else if (spec == 'g' || spec == 'G') {
        spec = 'f';
    }

    /* Rounding at requested precision */
    {
        double rnd = 0.5;
        for (i = 0; i < prec; i++) {
            rnd *= 0.1;
        }
        val += rnd;
        if ((spec == 'e' || spec == 'E') && val >= 10.0) {
            val *= 0.1;
            exp10++;
        }
    }

    if (val > 4294967295.0) {
        /* Fallback scientific representation for huge floats */
        while (val >= 10.0) {
            val *= 0.1;
            exp10++;
        }
        spec = 'e';
    }

    ipart = (unsigned long)val;
    frac = val - (double)ipart;
    ilen = fmt_uint(ibuf, ipart, 10U, 0);
    memcpy(out + pos, ibuf, (size_t)ilen);
    pos += ilen;

    if (prec > 0) {
        out[pos++] = '.';
        for (i = 0; i < prec; i++) {
            int digit;
            frac *= 10.0;
            digit = (int)frac;
            if (digit < 0) digit = 0;
            if (digit > 9) digit = 9;
            out[pos++] = (char)('0' + digit);
            frac -= (double)digit;
        }
    }

    if (spec == 'e' || spec == 'E') {
        int ae = (exp10 < 0) ? -exp10 : exp10;
        out[pos++] = (char)spec;
        out[pos++] = (exp10 < 0) ? '-' : '+';
        if (ae < 10) {
            out[pos++] = '0';
        }
        ilen = fmt_uint(ibuf, (unsigned long)ae, 10U, 0);
        memcpy(out + pos, ibuf, (size_t)ilen);
        pos += ilen;
    }

    out[pos] = '\0';
    return pos;
}

static int fmt_core(FmtSink *sink, const char *fmt, va_list ap)
{
    while (*fmt != '\0') {
        int left_align = 0;
        int show_sign = 0;
        int space_sign = 0;
        int alt_form = 0;
        int zero_pad = 0;
        int width = 0;
        int prec = -1;
        int is_long = 0;
        int is_short = 0;
        char spec;

        if (*fmt != '%') {
            const char *start = fmt;
            while (*fmt != '\0' && *fmt != '%') {
                fmt++;
            }
            fmt_emit_n(sink, start, (size_t)(fmt - start));
            continue;
        }
        fmt++;

        /* Flags */
        for (;;) {
            if (*fmt == '-') left_align = 1;
            else if (*fmt == '+') show_sign = 1;
            else if (*fmt == ' ') space_sign = 1;
            else if (*fmt == '#') alt_form = 1;
            else if (*fmt == '0') zero_pad = 1;
            else break;
            fmt++;
        }
        if (left_align) {
            zero_pad = 0;
        }

        /* Width */
        if (*fmt == '*') {
            width = va_arg(ap, int);
            if (width < 0) {
                left_align = 1;
                zero_pad = 0;
                width = -width;
            }
            fmt++;
        } else {
            while (*fmt >= '0' && *fmt <= '9') {
                width = width * 10 + (*fmt - '0');
                fmt++;
            }
        }

        /* Precision */
        if (*fmt == '.') {
            fmt++;
            prec = 0;
            if (*fmt == '*') {
                prec = va_arg(ap, int);
                if (prec < 0) {
                    prec = -1;
                }
                fmt++;
            } else {
                while (*fmt >= '0' && *fmt <= '9') {
                    prec = prec * 10 + (*fmt - '0');
                    fmt++;
                }
            }
        }

        /* Length modifier */
        if (*fmt == 'l') {
            is_long = 1;
            fmt++;
            if (*fmt == 'l') {
                fmt++;
            }
        } else if (*fmt == 'h') {
            is_short = 1;
            fmt++;
            if (*fmt == 'h') {
                fmt++;
            }
        } else if (*fmt == 'z' || *fmt == 't') {
            fmt++;
        }

        spec = *fmt;
        if (spec == '\0') {
            break;
        }
        fmt++;

        if (spec == '%') {
            fmt_emit(sink, '%');
        } else if (spec == 'c') {
            char ch = (char)va_arg(ap, int);
            if (!left_align && width > 1) fmt_pad(sink, ' ', width - 1);
            fmt_emit(sink, ch);
            if (left_align && width > 1) fmt_pad(sink, ' ', width - 1);
        } else if (spec == 's') {
            const char *s = va_arg(ap, const char *);
            size_t len;
            int pad;
            if (s == NULL) {
                s = "(null)";
            }
            len = strlen(s);
            if (prec >= 0 && (size_t)prec < len) {
                len = (size_t)prec;
            }
            pad = (width > (int)len) ? (width - (int)len) : 0;
            if (!left_align) fmt_pad(sink, ' ', pad);
            fmt_emit_n(sink, s, len);
            if (left_align) fmt_pad(sink, ' ', pad);
        } else if (spec == 'd' || spec == 'i' || spec == 'u' ||
                   spec == 'o' || spec == 'x' || spec == 'X' || spec == 'p') {
            char num[32];
            char prefix[3];
            int plen = 0;
            int nlen;
            int zero_prec = 0;
            int total;
            int pad;
            unsigned long uval;
            unsigned int base = 10U;
            int upper = (spec == 'X') ? 1 : 0;

            if (spec == 'p') {
                void *pv = va_arg(ap, void *);
                uval = (unsigned long)(uintptr_t)pv;
                base = 16U;
                prefix[plen++] = '0';
                prefix[plen++] = 'x';
            } else if (spec == 'd' || spec == 'i') {
                long sval = is_long ? va_arg(ap, long) : (long)va_arg(ap, int);
                if (is_short) sval = (short)sval;
                if (sval < 0L) {
                    prefix[plen++] = '-';
                    uval = (unsigned long)(-(sval + 1L)) + 1UL;
                } else {
                    if (show_sign) prefix[plen++] = '+';
                    else if (space_sign) prefix[plen++] = ' ';
                    uval = (unsigned long)sval;
                }
            } else {
                uval = is_long ? va_arg(ap, unsigned long)
                               : (unsigned long)va_arg(ap, unsigned int);
                if (is_short) uval = (unsigned short)uval;
                if (spec == 'o') {
                    base = 8U;
                    if (alt_form && uval != 0UL) prefix[plen++] = '0';
                } else if (spec == 'x' || spec == 'X') {
                    base = 16U;
                    if (alt_form && uval != 0UL) {
                        prefix[plen++] = '0';
                        prefix[plen++] = (char)spec;
                    }
                }
            }

            if (prec == 0 && uval == 0UL) {
                nlen = 0;
            } else {
                nlen = fmt_uint(num, uval, base, upper);
            }
            if (prec >= 0) {
                zero_pad = 0;
                if (prec > nlen) {
                    zero_prec = prec - nlen;
                }
            }
            total = plen + zero_prec + nlen;
            pad = (width > total) ? (width - total) : 0;

            if (!left_align && !zero_pad) fmt_pad(sink, ' ', pad);
            if (plen > 0) fmt_emit_n(sink, prefix, (size_t)plen);
            if (!left_align && zero_pad) fmt_pad(sink, '0', pad);
            if (zero_prec > 0) fmt_pad(sink, '0', zero_prec);
            if (nlen > 0) fmt_emit_n(sink, num, (size_t)nlen);
            if (left_align) fmt_pad(sink, ' ', pad);
        } else if (spec == 'f' || spec == 'e' || spec == 'E' ||
                   spec == 'g' || spec == 'G') {
            double dval = va_arg(ap, double);
            char fbuf[128];
            int flen = fmt_double(fbuf, dval, prec, spec);
            int pad = (width > flen) ? (width - flen) : 0;
            if (!left_align) fmt_pad(sink, zero_pad ? '0' : ' ', pad);
            fmt_emit_n(sink, fbuf, (size_t)flen);
            if (left_align) fmt_pad(sink, ' ', pad);
        } else {
            fmt_emit(sink, '%');
            fmt_emit(sink, spec);
        }
    }

    if (sink->fp == NULL && sink->buf != NULL && sink->cap > 0U) {
        size_t term = (sink->count < sink->cap) ? sink->count : (sink->cap - 1U);
        sink->buf[term] = '\0';
    }
    return (int)sink->count;
}

int vsnprintf(char *str, size_t size, const char *format, va_list ap)
{
    FmtSink sink;
    sink.fp = NULL;
    sink.buf = str;
    sink.cap = size;
    sink.count = 0U;
    return fmt_core(&sink, format, ap);
}

int vsprintf(char *str, const char *format, va_list ap)
{
    return vsnprintf(str, (size_t)0x7FFFFFFFU, format, ap);
}

int vfprintf(FILE *stream, const char *format, va_list ap)
{
    FmtSink sink;
    stdio_init_once();
    sink.fp = stream;
    sink.buf = NULL;
    sink.cap = 0U;
    sink.count = 0U;
    return fmt_core(&sink, format, ap);
}

int vprintf(const char *format, va_list ap)
{
    stdio_init_once();
    return vfprintf(stdout, format, ap);
}

int snprintf(char *str, size_t size, const char *format, ...)
{
    va_list ap;
    int n;
    va_start(ap, format);
    n = vsnprintf(str, size, format, ap);
    va_end(ap);
    return n;
}

int sprintf(char *str, const char *format, ...)
{
    va_list ap;
    int n;
    va_start(ap, format);
    n = vsprintf(str, format, ap);
    va_end(ap);
    return n;
}

int fprintf(FILE *stream, const char *format, ...)
{
    va_list ap;
    int n;
    va_start(ap, format);
    n = vfprintf(stream, format, ap);
    va_end(ap);
    return n;
}

int printf(const char *format, ...)
{
    va_list ap;
    int n;
    va_start(ap, format);
    n = vprintf(format, ap);
    va_end(ap);
    return n;
}
