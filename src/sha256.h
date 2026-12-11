#ifndef SHA256_H
#define SHA256_H

#include <stddef.h>

#define SHA256_LEN 32

typedef struct {
    unsigned char buf[64];
    unsigned int buflen;
    unsigned long long bitlen;
    unsigned int state[8];
} sha256_ctx;

void sha256_init(sha256_ctx *ctx);
void sha256_update(sha256_ctx *ctx, const void *data, size_t len);
void sha256_final(sha256_ctx *ctx, unsigned char out[SHA256_LEN]);

/* Hash the first `len` bytes finalized from a copy of `ctx`, leaving it
 * usable for further updates (used to probe prefix hashes at many lengths
 * in a single pass). */
void sha256_snapshot(const sha256_ctx *ctx, unsigned char out[SHA256_LEN]);

void sha256_buffer(const void *data, size_t len, unsigned char out[SHA256_LEN]);

/* Run known-answer tests; returns 0 on success. */
int sha256_selftest(void);

#endif /* SHA256_H */
