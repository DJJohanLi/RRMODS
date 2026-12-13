/* wav_check.c -- research tool (d29): check one OverCue stems role of the WAV profile
 * (`page_codec: "wav-44k1"`, file `stems-sidecar-<role>.s16le.wav`), the counterpart of
 * pgz_check.c for the CDJ-2000/NXS profile.
 *
 * Format: OverCue-gg/overcue-stems-format FORMAT.md (MIT), "Experimental CDJ-2000 profiles":
 * exactly the canonical 44-byte header (RIFF size 36 + data, WAVE, 16-byte PCM fmt chunk:
 * format 1, 2 channels, 44,100 Hz, 176,400 bytes/s, block align 4, 16 bits; then `data` and
 * its length), the PCM to end of file, no other chunks. `<role>_sha256` = SHA-256 of the PCM,
 * `<role>_page_table_sha256` = SHA-256 of the 44-byte header.
 *
 * Builds for the host and for ARM (same code path the RR reader would use):
 *   gcc -O2 -o wav_check tools/stems/wav_check.c
 *   wav_check FILE.s16le.wav [OUT.s16le] [--frames N]
 * Prints the header SHA-256 (page_table_sha256) and the PCM SHA-256 to compare with
 * index.json / the manifest, and the time to read and hash the file.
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

#include "sha256.h"

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

int main(int argc, char **argv) {
    const char *in = NULL, *outp = NULL; long long want_frames = -1;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--frames") && i + 1 < argc) want_frames = atoll(argv[++i]);
        else if (!in) in = argv[i]; else outp = argv[i];
    }
    if (!in) { fprintf(stderr, "usage: wav_check FILE.s16le.wav [OUT.s16le] [--frames N]\n"); return 2; }
    FILE *f = fopen(in, "rb"); if (!f) { perror(in); return 2; }
    fseek(f, 0, SEEK_END); long fsz = ftell(f); fseek(f, 0, SEEK_SET);

    uint8_t h[44];
    if (fsz < 44 || fread(h, 1, 44, f) != 44) { printf("FAIL short file\n"); return 1; }
    uint32_t data = le32(h + 40);
    const char *why = NULL;
    if (memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) why = "RIFF/WAVE";
    else if (memcmp(h + 12, "fmt ", 4) || le32(h + 16) != 16) why = "fmt chunk (must be the 16-byte PCM chunk)";
    else if (le16(h + 20) != 1) why = "format (must be 1 = PCM)";
    else if (le16(h + 22) != 2) why = "channels (must be 2)";
    else if (le32(h + 24) != 44100) why = "sample rate (must be 44100)";
    else if (le32(h + 28) != 176400) why = "byte rate (must be 176400)";
    else if (le16(h + 32) != 4 || le16(h + 34) != 16) why = "block align / bits (must be 4 / 16)";
    else if (memcmp(h + 36, "data", 4)) why = "data chunk (must follow fmt directly)";
    else if (le32(h + 4) != 36 + data) why = "RIFF size (must be 36 + data)";
    else if ((uint64_t)data + 44 != (uint64_t)fsz) why = "data length (must run to end of file, no other chunks)";
    else if (data % 4) why = "data length (not whole frames)";
    else if (want_frames >= 0 && (long long)(data / 4) != want_frames) why = "frame count (differs from --frames)";
    printf("header RIFF/WAVE PCM 2 ch 44100 Hz 16 bit, data %u bytes = %u frames = %.3f s\n",
           data, data / 4, data / 4 / 44100.0);
    if (why) { printf("FAIL %s\n", why); return 1; }
    { sha256_t s; uint8_t d[32]; char x[65]; sha_init(&s); sha_add(&s, h, 44); sha_end(&s, d); hex(d, x);
      printf("page_table_sha256 %s\n", x); }

    FILE *o = outp ? fopen(outp, "wb") : NULL;
    enum { CHUNK = 131072 };   /* one OverCue page */
    uint8_t *buf = malloc(CHUNK);
    sha256_t whole; sha_init(&whole);
    uint32_t left = data; double t0 = now();
    while (left) {
        size_t n = left < CHUNK ? left : CHUNK;
        if (fread(buf, 1, n, f) != n) { printf("FAIL read\n"); return 1; }
        sha_add(&whole, buf, n);
        if (o) fwrite(buf, 1, n, o);
        left -= (uint32_t)n;
    }
    double t = now() - t0;
    fclose(f); if (o) fclose(o);
    uint8_t d[32]; char x[65]; sha_end(&whole, d); hex(d, x);
    printf("pcm_sha256 %s\n", x);
    printf("PASS %.1f MB PCM, read + hash %.3f s for %.1f s of audio = %.2f %% of real time\n",
           data / 1e6, t, data / 4 / 44100.0, 100.0 * t / (data / 4 / 44100.0));
    return 0;
}
