/* sha256.h -- small self-contained SHA-256 (FIPS 180-4) for the stems module (d30).
 * Same algorithm as tools/stems/sha256.h, with prefixed names so it can sit in the library.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 */
#ifndef RRM_STEMS_SHA256_H
#define RRM_STEMS_SHA256_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct { uint32_t h[8]; uint64_t n; uint8_t b[64]; size_t k; } stm_sha256;

static const uint32_t STM_SHA_K[64] = {
0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
#define STM_ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void stm_sha_blk(stm_sha256 *s, const uint8_t *p)
{
    uint32_t w[64], a, b, c, d, e, f, g, h; int i;
    for (i = 0; i < 16; i++) w[i] = (uint32_t)p[4*i] << 24 | (uint32_t)p[4*i+1] << 16 | (uint32_t)p[4*i+2] << 8 | p[4*i+3];
    for (; i < 64; i++) w[i] = w[i-16] + (STM_ROR(w[i-15], 7) ^ STM_ROR(w[i-15], 18) ^ (w[i-15] >> 3)) + w[i-7]
                              + (STM_ROR(w[i-2], 17) ^ STM_ROR(w[i-2], 19) ^ (w[i-2] >> 10));
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3]; e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (i = 0; i < 64; i++) {
        uint32_t t1 = h + (STM_ROR(e, 6) ^ STM_ROR(e, 11) ^ STM_ROR(e, 25)) + ((e & f) ^ (~e & g)) + STM_SHA_K[i] + w[i];
        uint32_t t2 = (STM_ROR(a, 2) ^ STM_ROR(a, 13) ^ STM_ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}
static inline void stm_sha_init(stm_sha256 *s)
{
    static const uint32_t H0[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    memcpy(s->h, H0, sizeof H0); s->n = 0; s->k = 0;
}
static inline void stm_sha_add(stm_sha256 *s, const void *v, size_t len)
{
    const uint8_t *p = v; s->n += len;
    while (len) {
        size_t m = 64 - s->k; if (m > len) m = len;
        memcpy(s->b + s->k, p, m); s->k += m; p += m; len -= m;
        if (s->k == 64) { stm_sha_blk(s, s->b); s->k = 0; }
    }
}
static inline void stm_sha_end(stm_sha256 *s, uint8_t out[32])
{
    uint64_t bits = s->n * 8; uint8_t z = 0x80; int i;
    stm_sha_add(s, &z, 1); z = 0;
    while (s->k != 56) stm_sha_add(s, &z, 1);
    for (i = 7; i >= 0; i--) { z = (uint8_t)(bits >> (8 * i)); stm_sha_add(s, &z, 1); }
    for (i = 0; i < 8; i++) { out[4*i] = (uint8_t)(s->h[i] >> 24); out[4*i+1] = (uint8_t)(s->h[i] >> 16); out[4*i+2] = (uint8_t)(s->h[i] >> 8); out[4*i+3] = (uint8_t)s->h[i]; }
}
static inline void stm_sha(const void *p, size_t n, uint8_t out[32]) { stm_sha256 s; stm_sha_init(&s); stm_sha_add(&s, p, n); stm_sha_end(&s, out); }

#endif
