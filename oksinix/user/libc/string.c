/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix Userland libc - <string.h> memory and string functions
 */

#include <string.h>
#include <libgen.h>
#include <stdint.h>
#include <stdlib.h>

void *memcpy(void *dest, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dest;
    const unsigned char *s = (const unsigned char *)src;
    while (n-- > 0U) {
        *d++ = *s++;
    }
    return dest;
}

void *memmove(void *dest, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dest;
    const unsigned char *s = (const unsigned char *)src;
    if (d == s || n == 0U) {
        return dest;
    }
    if (d < s) {
        while (n-- > 0U) {
            *d++ = *s++;
        }
    } else {
        d += n;
        s += n;
        while (n-- > 0U) {
            *--d = *--s;
        }
    }
    return dest;
}

void *memset(void *s, int c, size_t n)
{
    unsigned char *p = (unsigned char *)s;
    unsigned char v = (unsigned char)c;
    while (n-- > 0U) {
        *p++ = v;
    }
    return s;
}

int memcmp(const void *s1, const void *s2, size_t n)
{
    const unsigned char *a = (const unsigned char *)s1;
    const unsigned char *b = (const unsigned char *)s2;
    while (n-- > 0U) {
        if (*a != *b) {
            return (int)*a - (int)*b;
        }
        a++;
        b++;
    }
    return 0;
}

void *memchr(const void *s, int c, size_t n)
{
    const unsigned char *p = (const unsigned char *)s;
    unsigned char target = (unsigned char)c;
    while (n-- > 0U) {
        if (*p == target) {
            return (void *)(uintptr_t)p;
        }
        p++;
    }
    return NULL;
}

size_t strlen(const char *s)
{
    size_t n = 0U;
    if (s == NULL) {
        return 0U;
    }
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

char *strcpy(char *dest, const char *src)
{
    char *out = dest;
    while ((*dest++ = *src++) != '\0') {
    }
    return out;
}

char *strncpy(char *dest, const char *src, size_t n)
{
    size_t i = 0U;
    while (i < n && src[i] != '\0') {
        dest[i] = src[i];
        i++;
    }
    while (i < n) {
        dest[i++] = '\0';
    }
    return dest;
}

char *strcat(char *dest, const char *src)
{
    char *p = dest + strlen(dest);
    while ((*p++ = *src++) != '\0') {
    }
    return dest;
}

char *strncat(char *dest, const char *src, size_t n)
{
    char *p = dest + strlen(dest);
    while (n-- > 0U && *src != '\0') {
        *p++ = *src++;
    }
    *p = '\0';
    return dest;
}

int strcmp(const char *s1, const char *s2)
{
    while (*s1 != '\0' && *s1 == *s2) {
        s1++;
        s2++;
    }
    return (int)(unsigned char)*s1 - (int)(unsigned char)*s2;
}

int strncmp(const char *s1, const char *s2, size_t n)
{
    while (n > 0U && *s1 != '\0' && *s1 == *s2) {
        s1++;
        s2++;
        n--;
    }
    if (n == 0U) {
        return 0;
    }
    return (int)(unsigned char)*s1 - (int)(unsigned char)*s2;
}

char *strchr(const char *s, int c)
{
    char target = (char)c;
    for (;;) {
        if (*s == target) {
            return (char *)(uintptr_t)s;
        }
        if (*s == '\0') {
            return NULL;
        }
        s++;
    }
}

char *strrchr(const char *s, int c)
{
    const char *last = NULL;
    char target = (char)c;
    for (;;) {
        if (*s == target) {
            last = s;
        }
        if (*s == '\0') {
            return (char *)(uintptr_t)last;
        }
        s++;
    }
}

char *strstr(const char *haystack, const char *needle)
{
    size_t nlen;
    if (*needle == '\0') {
        return (char *)(uintptr_t)haystack;
    }
    nlen = strlen(needle);
    while (*haystack != '\0') {
        if (*haystack == *needle && strncmp(haystack, needle, nlen) == 0) {
            return (char *)(uintptr_t)haystack;
        }
        haystack++;
    }
    return NULL;
}

char *strdup(const char *s)
{
    size_t len;
    char *copy;
    if (s == NULL) {
        return NULL;
    }
    len = strlen(s);
    copy = (char *)malloc(len + 1U);
    if (copy == NULL) {
        return NULL;
    }
    memcpy(copy, s, len + 1U);
    return copy;
}

char *basename(char *path)
{
    static char dot[] = ".";
    static char slash[] = "/";
    size_t len;
    char *p;

    if (path == NULL || path[0] == '\0') {
        return dot;
    }
    len = strlen(path);
    while (len > 1U && path[len - 1U] == '/') {
        path[--len] = '\0';
    }
    if (len == 1U && path[0] == '/') {
        return slash;
    }
    p = strrchr(path, '/');
    return (p != NULL) ? (p + 1) : path;
}

char *dirname(char *path)
{
    static char dot[] = ".";
    static char slash[] = "/";
    size_t len;

    if (path == NULL || path[0] == '\0') {
        return dot;
    }
    len = strlen(path);
    while (len > 1U && path[len - 1U] == '/') {
        path[--len] = '\0';
    }
    if (len == 1U && path[0] == '/') {
        return slash;
    }
    while (len > 0U && path[len - 1U] != '/') {
        len--;
    }
    if (len == 0U) {
        return dot;
    }
    while (len > 1U && path[len - 1U] == '/') {
        len--;
    }
    path[len] = '\0';
    return path;
}
