/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix Userland libc - <time.h> date, time, and clock functions
 */

#include <time.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include "syscall_int.h"

static int is_leap_year(int year)
{
    return ((year % 4 == 0) && (year % 100 != 0)) || (year % 400 == 0);
}

static const int g_days_in_month[12] = {
    31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31
};

static const char *const g_wday_abbr[7] = {
    "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"
};

static const char *const g_mon_abbr[12] = {
    "Jan", "Feb", "Mar", "Apr", "May", "Jun",
    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
};

int clock_gettime(int clk_id, struct timespec *tp)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_clock_gettime,
                                              (unsigned int)clk_id,
                                              (unsigned int)(uintptr_t)tp,
                                              0U, 0U, 0U));
}

int clock_settime(int clk_id, const struct timespec *tp)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_clock_settime,
                                              (unsigned int)clk_id,
                                              (unsigned int)(uintptr_t)tp,
                                              0U, 0U, 0U));
}

int clock_getres(int clk_id, struct timespec *res)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_clock_getres,
                                              (unsigned int)clk_id,
                                              (unsigned int)(uintptr_t)res,
                                              0U, 0U, 0U));
}

int nanosleep(const struct timespec *req, struct timespec *rem)
{
    return __libc_syscall_ret(__oksinix_int80(__NR_nanosleep,
                                              (unsigned int)(uintptr_t)req,
                                              (unsigned int)(uintptr_t)rem,
                                              0U, 0U, 0U));
}

clock_t clock(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0) {
        return (clock_t)-1;
    }
    return (clock_t)(ts.tv_sec * CLOCKS_PER_SEC + ts.tv_nsec / 1000L);
}

time_t time(time_t *tloc)
{
    struct timespec ts;
    time_t sec = 0;
    if (clock_gettime(CLOCK_REALTIME, &ts) == 0) {
        sec = ts.tv_sec;
    }
    if (tloc != NULL) {
        *tloc = sec;
    }
    return sec;
}

double difftime(time_t time1, time_t time0)
{
    return (double)(time1 - time0);
}

struct tm *gmtime_r(const time_t *timer, struct tm *result)
{
    long secs;
    long days;
    long rem;
    int year = 1970;
    int mon = 0;

    if (timer == NULL || result == NULL) {
        return NULL;
    }
    secs = (long)*timer;
    days = secs / 86400L;
    rem = secs % 86400L;
    if (rem < 0L) {
        rem += 86400L;
        days--;
    }

    result->tm_hour = (int)(rem / 3600L);
    rem %= 3600L;
    result->tm_min = (int)(rem / 60L);
    result->tm_sec = (int)(rem % 60L);

    result->tm_wday = (int)((days + 4L) % 7L);
    if (result->tm_wday < 0) {
        result->tm_wday += 7;
    }

    while (days < 0L) {
        year--;
        days += is_leap_year(year) ? 366L : 365L;
    }
    for (;;) {
        long yd = is_leap_year(year) ? 366L : 365L;
        if (days < yd) {
            break;
        }
        days -= yd;
        year++;
    }

    result->tm_year = year - 1900;
    result->tm_yday = (int)days;

    while (mon < 11) {
        int md = g_days_in_month[mon] + ((mon == 1 && is_leap_year(year)) ? 1 : 0);
        if (days < (long)md) {
            break;
        }
        days -= (long)md;
        mon++;
    }

    result->tm_mon = mon;
    result->tm_mday = (int)days + 1;
    result->tm_isdst = 0;
    return result;
}

struct tm *localtime_r(const time_t *timer, struct tm *result)
{
    return gmtime_r(timer, result);
}

struct tm *gmtime(const time_t *timer)
{
    static struct tm g_tm_buf;
    return gmtime_r(timer, &g_tm_buf);
}

struct tm *localtime(const time_t *timer)
{
    return gmtime(timer);
}

time_t mktime(struct tm *timeptr)
{
    int year;
    int y;
    int m;
    long days = 0L;

    if (timeptr == NULL) {
        return (time_t)-1;
    }
    year = timeptr->tm_year + 1900;
    for (y = 1970; y < year; y++) {
        days += is_leap_year(y) ? 366L : 365L;
    }
    for (m = 0; m < timeptr->tm_mon && m < 12; m++) {
        days += (long)(g_days_in_month[m] + ((m == 1 && is_leap_year(year)) ? 1 : 0));
    }
    days += (long)(timeptr->tm_mday - 1);
    return (time_t)(days * 86400L +
                    (long)timeptr->tm_hour * 3600L +
                    (long)timeptr->tm_min * 60L +
                    (long)timeptr->tm_sec);
}

char *asctime_r(const struct tm *timeptr, char *buf)
{
    int wday;
    int mon;
    if (timeptr == NULL || buf == NULL) {
        return NULL;
    }
    wday = (timeptr->tm_wday >= 0 && timeptr->tm_wday < 7) ? timeptr->tm_wday : 0;
    mon = (timeptr->tm_mon >= 0 && timeptr->tm_mon < 12) ? timeptr->tm_mon : 0;
    sprintf(buf, "%s %s %2d %02d:%02d:%02d %d\n",
            g_wday_abbr[wday], g_mon_abbr[mon],
            timeptr->tm_mday, timeptr->tm_hour,
            timeptr->tm_min, timeptr->tm_sec,
            timeptr->tm_year + 1900);
    return buf;
}

char *asctime(const struct tm *timeptr)
{
    static char g_asc_buf[32];
    return asctime_r(timeptr, g_asc_buf);
}

char *ctime_r(const time_t *timer, char *buf)
{
    struct tm tm_val;
    if (localtime_r(timer, &tm_val) == NULL) {
        return NULL;
    }
    return asctime_r(&tm_val, buf);
}

char *ctime(const time_t *timer)
{
    static char g_ct_buf[32];
    return ctime_r(timer, g_ct_buf);
}

size_t strftime(char *s, size_t maxsize, const char *format, const struct tm *timeptr)
{
    size_t pos = 0U;
    if (s == NULL || maxsize == 0U || format == NULL || timeptr == NULL) {
        return 0U;
    }
    while (*format != '\0' && pos + 1U < maxsize) {
        char tmp[32];
        const char *ins = NULL;
        size_t len;

        if (*format != '%') {
            s[pos++] = *format++;
            continue;
        }
        format++;
        switch (*format) {
        case 'Y':
            sprintf(tmp, "%04d", timeptr->tm_year + 1900);
            ins = tmp;
            break;
        case 'm':
            sprintf(tmp, "%02d", timeptr->tm_mon + 1);
            ins = tmp;
            break;
        case 'd':
            sprintf(tmp, "%02d", timeptr->tm_mday);
            ins = tmp;
            break;
        case 'H':
            sprintf(tmp, "%02d", timeptr->tm_hour);
            ins = tmp;
            break;
        case 'M':
            sprintf(tmp, "%02d", timeptr->tm_min);
            ins = tmp;
            break;
        case 'S':
            sprintf(tmp, "%02d", timeptr->tm_sec);
            ins = tmp;
            break;
        case 'a':
            ins = g_wday_abbr[(timeptr->tm_wday >= 0 && timeptr->tm_wday < 7) ? timeptr->tm_wday : 0];
            break;
        case 'b':
            ins = g_mon_abbr[(timeptr->tm_mon >= 0 && timeptr->tm_mon < 12) ? timeptr->tm_mon : 0];
            break;
        case '%':
            tmp[0] = '%';
            tmp[1] = '\0';
            ins = tmp;
            break;
        default:
            tmp[0] = '%';
            tmp[1] = *format;
            tmp[2] = '\0';
            ins = tmp;
            break;
        }
        if (*format != '\0') {
            format++;
        }
        len = strlen(ins);
        if (pos + len >= maxsize) {
            return 0U;
        }
        memcpy(s + pos, ins, len);
        pos += len;
    }
    s[pos] = '\0';
    return pos;
}
