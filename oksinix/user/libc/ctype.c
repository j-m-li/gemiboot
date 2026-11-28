/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix Userland libc - <ctype.h> character classification and conversion
 */

#include <ctype.h>

int isupper(int c)
{
    return (c >= 'A' && c <= 'Z') ? 1 : 0;
}

int islower(int c)
{
    return (c >= 'a' && c <= 'z') ? 1 : 0;
}

int isalpha(int c)
{
    return (isupper(c) || islower(c)) ? 1 : 0;
}

int isdigit(int c)
{
    return (c >= '0' && c <= '9') ? 1 : 0;
}

int isalnum(int c)
{
    return (isalpha(c) || isdigit(c)) ? 1 : 0;
}

int isxdigit(int c)
{
    return (isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')) ? 1 : 0;
}

int isspace(int c)
{
    return (c == ' ' || c == '\t' || c == '\n' ||
            c == '\r' || c == '\v' || c == '\f') ? 1 : 0;
}

int iscntrl(int c)
{
    return ((c >= 0 && c <= 0x1F) || c == 0x7F) ? 1 : 0;
}

int isprint(int c)
{
    return (c >= 0x20 && c <= 0x7E) ? 1 : 0;
}

int isgraph(int c)
{
    return (c >= 0x21 && c <= 0x7E) ? 1 : 0;
}

int ispunct(int c)
{
    return (isgraph(c) && !isalnum(c)) ? 1 : 0;
}

int tolower(int c)
{
    if (isupper(c)) {
        return c - 'A' + 'a';
    }
    return c;
}

int toupper(int c)
{
    if (islower(c)) {
        return c - 'a' + 'A';
    }
    return c;
}
