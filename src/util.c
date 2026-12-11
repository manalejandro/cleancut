#include "util.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void oom(void)
{
    fprintf(stderr, "cleancut: out of memory\n");
    exit(1);
}

void *xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p)
        oom();
    return p;
}

void *xcalloc(size_t n, size_t m)
{
    void *p = calloc(n ? n : 1, m ? m : 1);
    if (!p)
        oom();
    return p;
}

void *xrealloc(void *p, size_t n)
{
    void *q = realloc(p, n ? n : 1);
    if (!q)
        oom();
    return q;
}

char *xstrdup(const char *s)
{
    char *p = strdup(s);
    if (!p)
        oom();
    return p;
}

char *xstrndup(const char *s, size_t n)
{
    char *p = strndup(s, n);
    if (!p)
        oom();
    return p;
}

char *xasprintf(const char *fmt, ...)
{
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) {
        va_end(ap2);
        oom();
    }
    char *buf = xmalloc((size_t)n + 1);
    vsnprintf(buf, (size_t)n + 1, fmt, ap2);
    va_end(ap2);
    return buf;
}

const char *human_size(long long bytes, char *buf, size_t len)
{
    static const char *const units[] = { "B", "KB", "MB", "GB", "TB", "PB" };
    double v = (double)bytes;
    int i = 0;

    while (v >= 1024.0 && i < 5) {
        v /= 1024.0;
        i++;
    }
    if (i == 0)
        snprintf(buf, len, "%lld B", bytes);
    else
        snprintf(buf, len, "%.1f %s", v, units[i]);
    return buf;
}

const char *human_age(double secs, char *buf, size_t len)
{
    if (secs < 0)
        secs = 0;
    if (secs < 60)
        snprintf(buf, len, "%.0fs", secs);
    else if (secs < 3600)
        snprintf(buf, len, "%.0fm", secs / 60);
    else if (secs < 86400)
        snprintf(buf, len, "%.0fh", secs / 3600);
    else
        snprintf(buf, len, "%.0fd", secs / 86400);
    return buf;
}

bool parse_size(const char *s, long long *out)
{
    char *end;

    errno = 0;
    double v = strtod(s, &end);
    if (end == s || v < 0 || errno != 0)
        return false;

    long long mult = 1;
    while (*end == ' ')
        end++;
    if (*end) {
        switch (tolower((unsigned char)*end)) {
        case 'b': mult = 1; break;
        case 'k': mult = 1LL << 10; break;
        case 'm': mult = 1LL << 20; break;
        case 'g': mult = 1LL << 30; break;
        case 't': mult = 1LL << 40; break;
        default: return false;
        }
        end++;
        if (tolower((unsigned char)*end) == 'b')
            end++;
        if (*end)
            return false;
    }
    *out = (long long)(v * (double)mult);
    return true;
}

bool parse_age(const char *s, long *out)
{
    char *end;

    errno = 0;
    double v = strtod(s, &end);
    if (end == s || v < 0 || errno != 0)
        return false;

    long mult = 1;
    if (*end) {
        switch (tolower((unsigned char)*end)) {
        case 's': break;
        case 'm': mult = 60; break;
        case 'h': mult = 3600; break;
        case 'd': mult = 86400; break;
        default: return false;
        }
        end++;
        if (*end)
            return false;
    }
    *out = (long)(v * (double)mult);
    return true;
}

bool ci_ends_with(const char *s, const char *suffix)
{
    size_t ls = strlen(s), lf = strlen(suffix);

    if (lf > ls)
        return false;
    for (size_t i = 0; i < lf; i++) {
        if (tolower((unsigned char)s[ls - lf + i]) !=
            tolower((unsigned char)suffix[i]))
            return false;
    }
    return true;
}
