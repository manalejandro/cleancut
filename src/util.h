#ifndef UTIL_H
#define UTIL_H

#include <stdbool.h>
#include <stddef.h>

void *xmalloc(size_t n);
void *xcalloc(size_t n, size_t m);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
char *xstrndup(const char *s, size_t n);
char *xasprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* Format `bytes` as e.g. "918 B", "1.5 MB"; returns buf. */
const char *human_size(long long bytes, char *buf, size_t len);
/* Format `secs` as e.g. "45s", "12m", "3h", "5d"; returns buf. */
const char *human_age(double secs, char *buf, size_t len);

/* Parse a size like "64", "1.5M", "2G" (1024-based); true on success. */
bool parse_size(const char *s, long long *out);
/* Parse an age like "300", "5m", "2h", "1d" (default seconds); true on success. */
bool parse_age(const char *s, long *out);

/* Case-insensitive suffix test. */
bool ci_ends_with(const char *s, const char *suffix);

#endif /* UTIL_H */
