#ifndef CONSOLE_H
#define CONSOLE_H

#include <errno.h>
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int text(int fd, const char *s)
{
    size_t size = strlen(s);
    while (size) {
        ssize_t n = write(fd, s, size);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return -1;
        s += n;
        size -= (size_t)n;
    }
    return 0;
}

static void number(double value)
{
    if (!isfinite(value)) {
        text(1, "Calculation failed\n");
        return;
    }
    if (value < 0) {
        text(1, "-");
        value = -value;
    }
    int exponent = 0;
    if (value >= 1000000000.0) {
        exponent = (int)floor(log10(value));
        value /= pow(10, exponent);
    }
    unsigned long long scaled = (unsigned long long)(value * 1000000.0 + 0.5);
    char digits[64], *p = digits + sizeof(digits) - 1;
    *p = '\0';
    for (int i = 0; i < 6; ++i) {
        *--p = (char)('0' + scaled % 10);
        scaled /= 10;
    }
    *--p = '.';
    do {
        *--p = (char)('0' + scaled % 10);
        scaled /= 10;
    } while (scaled);
    text(1, p);
    if (exponent) {
        text(1, "e+");
        char exp[16], *q = exp + sizeof(exp) - 1;
        *q = '\0';
        do {
            *--q = (char)('0' + exponent % 10);
            exponent /= 10;
        } while (exponent);
        text(1, q);
    }
    text(1, "\n");
}

/* 1 line, 0 EOF, -1 I/O error, -2 oversized line (fully consumed). */
static int line_read(char *s, size_t capacity)
{
    size_t used = 0;
    int overflow = 0;
    for (;;) {
        char c;
        ssize_t n = read(0, &c, 1);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            return -1;
        if (!n && !used && !overflow)
            return 0;
        if (!n || c == '\n')
            break;
        if (used + 1 < capacity)
            s[used++] = c;
        else
            overflow = 1;
    }
    s[used] = '\0';
    return overflow ? -2 : 1;
}

static int split(char *line, char **args, int capacity)
{
    int n = 0;
    char *save;
    char *word = strtok_r(line, " \t\r", &save);
    while (word && n < capacity) {
        args[n++] = word;
        word = strtok_r(NULL, " \t\r", &save);
    }
    return word ? -1 : n;
}

static int real_arg(const char *s, float *out)
{
    char *end;
    errno = 0;
    double v = strtod(s, &end);
    if (s == end || *end || errno || !isfinite(v) || fabs(v) > FLT_MAX)
        return 0;
    *out = (float)v;
    return 1;
}

static int int_arg(const char *s, int *out)
{
    char *end;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (s == end || *end || errno || v < 1 || v > INT_MAX)
        return 0;
    *out = (int)v;
    return 1;
}

typedef float (*Integral)(float, float, float);
typedef float (*Euler)(int);

static void execute(int n, char **args, Integral integral, Euler euler)
{
    float a, b, step;
    int x;
    errno = 0;
    double value;
    if (n == 4 && !strcmp(args[0], "1")
        && real_arg(args[1], &a) && real_arg(args[2], &b)
        && real_arg(args[3], &step) && step > 0) {
        value = integral(a, b, step);
    } else if (n == 2 && !strcmp(args[0], "2") && int_arg(args[1], &x)) {
        value = euler(x);
    } else {
        text(2, "Invalid command or arguments\n");
        return;
    }
    if (!isfinite(value)) {
        text(2, errno == E2BIG ? "Too many integration steps (limit 10000000)\n"
                              : "Invalid calculation arguments\n");
        return;
    }
    number(value);
}
#endif
