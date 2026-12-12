/* pgz_check.c -- research tool (d29): read one OverCue stems role file (.s16le.pgz),
 * check its header, page table and every page (FLAC STREAMINFO, length, SHA-256),
 * optionally write the expanded s16le PCM, and time the FLAC decode.
 *
 * Format: OverCue-gg/overcue-stems-format FORMAT.md (MIT), "Page containers".
 * Builds for the host and for ARM (same code path the RR reader would use):
 *   gcc -O2 -o pgz_check tools/stems/pgz_check.c -lm
 *   pgz_check FILE.pgz [OUT.s16le] [--rate 96000|44100]
 * Prints the table SHA-256 and the whole-PCM SHA-256 to compare with index.json.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_OGG
#define DR_FLAC_NO_WCHAR
#include "../../third_party/dr_libs/dr_flac.h"

#include "sha256.h"

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0]<<24 | p[1]<<16 | p[2]<<8 | p[3]; }
static uint64_t be64(const uint8_t *p) { return (uint64_t)be32(p) << 32 | be32(p + 4); }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

int main(int argc, char **argv) {
    const char *in = NULL, *outp = NULL; unsigned want_rate = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--rate") && i + 1 < argc) want_rate = (unsigned)atoi(argv[++i]);
        else if (!in) in = argv[i]; else outp = argv[i];
    }
    if (!in) { fprintf(stderr, "usage: pgz_check FILE.pgz [OUT.s16le] [--rate N]\n"); return 2; }
    FILE *f = fopen(in, "rb"); if (!f) { perror(in); return 2; }
    fseek(f, 0, SEEK_END); long fsz = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *file = malloc((size_t)fsz);
    if (!file || fread(file, 1, (size_t)fsz, f) != (size_t)fsz) { fprintf(stderr, "read failed\n"); return 2; }
    fclose(f);

    if (fsz < 24) { printf("FAIL short file\n"); return 1; }
    int codec = !memcmp(file, "OVPGZ003", 8) ? 3 : !memcmp(file, "OVPGZ004", 8) ? 4 : !memcmp(file, "OVPGZ001", 8) ? 1 : 0;
    uint32_t page_bytes = be32(file + 8), pages = be32(file + 12);
    uint64_t total = be64(file + 16);
    if (!want_rate) want_rate = codec == 4 ? 44100 : 96000;
    printf("magic OVPGZ00%d  page_bytes %u  pages %u  total %llu bytes = %llu frames = %.3f s at %u Hz\n",
           codec, page_bytes, pages, (unsigned long long)total, (unsigned long long)(total / 4),
           total / 4.0 / want_rate, want_rate);
    if (codec != 3 && codec != 4) { printf("FAIL magic (only FLAC pages handled here)\n"); return 1; }
    if (pages == 0 || pages > 4096 || (uint64_t)pages != (total + page_bytes - 1) / page_bytes) { printf("FAIL page count\n"); return 1; }
    size_t tbl = 24 + 48 * (size_t)pages;
    if ((size_t)fsz < tbl) { printf("FAIL table past EOF\n"); return 1; }
    { sha256_t s; uint8_t d[32]; char h[65]; sha_init(&s); sha_add(&s, file, tbl); sha_end(&s, d); hex(d, h);
      printf("page_table_sha256 %s\n", h); }

    FILE *o = outp ? fopen(outp, "wb") : NULL;
    int16_t *pcm = malloc(page_bytes + 8);
    sha256_t whole; sha_init(&whole);
    uint64_t expect_off = tbl, done = 0; double tdec = 0; size_t comp = 0; int bad = 0;
    for (uint32_t i = 0; i < pages; i++) {
        const uint8_t *e = file + 24 + 48 * (size_t)i;
        uint64_t off = be64(e); uint32_t len = be32(e + 8), exp = be32(e + 12);
        uint32_t want = i + 1 < pages ? page_bytes : (uint32_t)(total - (uint64_t)page_bytes * i);
        if (off != expect_off || len == 0 || len > exp + 65536u || off + len > (uint64_t)fsz || exp != want) {
            printf("FAIL page %u table entry (off %llu len %u exp %u)\n", i, (unsigned long long)off, len, exp); bad++; break;
        }
        expect_off = off + len; comp += len;
        const uint8_t *p = file + off;
        /* STREAMINFO must be the first block: "fLaC", header type 0, length 34 */
        if (memcmp(p, "fLaC", 4) || (p[4] & 0x7f) != 0 || (p[5] << 16 | p[6] << 8 | p[7]) != 34) { printf("FAIL page %u STREAMINFO\n", i); bad++; break; }
        const uint8_t *si = p + 8;
        unsigned rate = (unsigned)si[10] << 12 | si[11] << 4 | si[12] >> 4;
        unsigned ch = ((si[12] >> 1) & 7) + 1, bps = (((si[12] & 1) << 4) | (si[13] >> 4)) + 1;
        uint64_t ts = ((uint64_t)(si[13] & 0x0f) << 32) | be32(si + 14);
        if (rate != want_rate || ch != 2 || bps != 16 || ts * 4 != exp) {
            printf("FAIL page %u STREAMINFO rate %u ch %u bits %u samples %llu\n", i, rate, ch, bps, (unsigned long long)ts); bad++; break;
        }
        double t0 = now();
        drflac *fl = drflac_open_memory(p, len, NULL);
        drflac_uint64 got = fl ? drflac_read_pcm_frames_s16(fl, exp / 4, pcm) : 0;
        if (fl) drflac_close(fl);
        tdec += now() - t0;
        if (got * 4 != exp) { printf("FAIL page %u decoded %llu frames\n", i, (unsigned long long)got); bad++; break; }
        sha256_t s; uint8_t d[32]; sha_init(&s); sha_add(&s, pcm, exp); sha_end(&s, d);
        if (memcmp(d, e + 16, 32)) { printf("FAIL page %u SHA-256\n", i); bad++; break; }
        sha_add(&whole, pcm, exp);
        if (o) fwrite(pcm, 1, exp, o);
        done += exp;
    }
    if (!bad && expect_off != (uint64_t)fsz) { printf("FAIL payloads end at %llu, file %ld\n", (unsigned long long)expect_off, fsz); bad++; }
    if (o) fclose(o);
    if (bad) return 1;
    uint8_t d[32]; char h[65]; sha_end(&whole, d); hex(d, h);
    double secs = done / 4.0 / want_rate;
    printf("pcm_sha256 %s\n", h);
    printf("PASS %u pages, %.1f MB compressed (%.1f %% of PCM), decode %.3f s for %.1f s of audio = %.2f %% of real time\n",
           pages, comp / 1e6, 100.0 * comp / done, tdec, secs, 100.0 * tdec / secs);
    return 0;
}
