/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix Userland libc - <math.h> elementary floating-point math functions
 */

#include <math.h>

#define PI_VAL      3.14159265358979323846
#define HALF_PI_VAL 1.57079632679489661923
#define TWO_PI_VAL  6.28318530717958647692

double fabs(double x)
{
    return (x < 0.0) ? -x : x;
}

double floor(double x)
{
    long i;
    if (x >= 2147483647.0 || x <= -2147483648.0) {
        return x;
    }
    i = (long)x;
    if ((double)i > x) {
        i--;
    }
    return (double)i;
}

double ceil(double x)
{
    long i;
    if (x >= 2147483647.0 || x <= -2147483648.0) {
        return x;
    }
    i = (long)x;
    if ((double)i < x) {
        i++;
    }
    return (double)i;
}

double fmod(double x, double y)
{
    double q;
    if (y == 0.0) {
        return 0.0;
    }
    q = x / y;
    q = (q < 0.0) ? ceil(q) : floor(q);
    return x - q * y;
}

double ldexp(double x, int exp)
{
    if (x == 0.0) {
        return 0.0;
    }
    while (exp > 0) {
        x *= 2.0;
        exp--;
    }
    while (exp < 0) {
        x *= 0.5;
        exp++;
    }
    return x;
}

double frexp(double value, int *exp)
{
    int e = 0;
    int neg = 0;
    if (value == 0.0) {
        if (exp != 0) *exp = 0;
        return 0.0;
    }
    if (value < 0.0) {
        neg = 1;
        value = -value;
    }
    while (value >= 1.0) {
        value *= 0.5;
        e++;
    }
    while (value < 0.5) {
        value *= 2.0;
        e--;
    }
    if (exp != 0) {
        *exp = e;
    }
    return neg ? -value : value;
}

double sqrt(double x)
{
    double g;
    int i;
    if (x <= 0.0) {
        return 0.0;
    }
    g = (x > 1.0) ? x * 0.5 : 1.0;
    for (i = 0; i < 32; i++) {
        g = 0.5 * (g + x / g);
    }
    return g;
}

double sin(double x)
{
    double term;
    double sum;
    double x2;
    int k;

    x = fmod(x, TWO_PI_VAL);
    if (x > PI_VAL) x -= TWO_PI_VAL;
    if (x < -PI_VAL) x += TWO_PI_VAL;
    if (x > HALF_PI_VAL) x = PI_VAL - x;
    if (x < -HALF_PI_VAL) x = -PI_VAL - x;

    x2 = x * x;
    term = x;
    sum = x;
    for (k = 1; k <= 12; k++) {
        term = -term * x2 / (double)((2 * k) * (2 * k + 1));
        sum += term;
    }
    return sum;
}

double cos(double x)
{
    return sin(x + HALF_PI_VAL);
}

static double asin_approx(double x)
{
    double term;
    double sum;
    double x2;
    int k;

    if (x >= 1.0) return HALF_PI_VAL;
    if (x <= -1.0) return -HALF_PI_VAL;
    if (x > 0.7071067811865475) {
        return HALF_PI_VAL - asin_approx(sqrt(1.0 - x * x));
    }
    if (x < -0.7071067811865475) {
        return -HALF_PI_VAL + asin_approx(sqrt(1.0 - x * x));
    }

    x2 = x * x;
    term = x;
    sum = x;
    for (k = 1; k <= 16; k++) {
        term *= x2 * (double)(2 * k - 1) * (double)(2 * k - 1) /
                (double)((2 * k) * (2 * k + 1));
        sum += term;
    }
    return sum;
}

double acos(double x)
{
    return HALF_PI_VAL - asin_approx(x);
}

static double exp_approx(double x)
{
    double term = 1.0;
    double sum = 1.0;
    int k;
    int neg = 0;
    if (x < 0.0) {
        neg = 1;
        x = -x;
    }
    for (k = 1; k <= 30; k++) {
        term = term * x / (double)k;
        sum += term;
    }
    return neg ? (1.0 / sum) : sum;
}

static double ln_approx(double x)
{
    int e = 0;
    double m;
    double y;
    double y2;
    double term;
    double sum;
    int k;

    if (x <= 0.0) {
        return 0.0;
    }
    m = frexp(x, &e);
    /* ln(m) via artanh series: m = (1+y)/(1-y) => y = (m-1)/(m+1) */
    y = (m - 1.0) / (m + 1.0);
    y2 = y * y;
    term = y;
    sum = y;
    for (k = 1; k <= 20; k++) {
        term *= y2;
        sum += term / (double)(2 * k + 1);
    }
    return 2.0 * sum + (double)e * 0.69314718055994530942;
}

double pow(double x, double y)
{
    long yi;
    if (y == 0.0) {
        return 1.0;
    }
    if (x == 0.0) {
        return 0.0;
    }
    yi = (long)y;
    if ((double)yi == y) {
        double res = 1.0;
        double base = x;
        unsigned long e = (yi < 0L) ? (unsigned long)(-yi) : (unsigned long)yi;
        while (e > 0UL) {
            if ((e & 1UL) != 0UL) {
                res *= base;
            }
            base *= base;
            e >>= 1;
        }
        return (yi < 0L) ? (1.0 / res) : res;
    }
    if (x < 0.0) {
        return 0.0;
    }
    return exp_approx(y * ln_approx(x));
}
