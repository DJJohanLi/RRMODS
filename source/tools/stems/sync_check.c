/* sync_check.c -- run the unit's timing check (stemsync.c's ssy_correlate) over a whole track.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Host tool (d30 step 5). Input: the player's output on its own timeline (raw s16le stereo,
 * 44.1 kHz; e.g. a source WAV, or an MP3 decoded gapless with the RR's offset D in front as
 * silence) and a bank's full-mix role (.s16le.wav, or raw .s16le). A capture of SSY_CAP frames is
 * taken every STEP seconds and checked as the unit checks it, with the given predicted shift.
 * Prints one line per capture that is not a clean confirmation of the expected shift, and a
 * summary. A confirmation of a wrong shift is the one result that must never happen.
 *
 *   gcc -O2 -o sync_check tools/stems/sync_check.c src/mods/stems/stemsync.c -lm
 *   sync_check STOCK.s16le FULL.s16le.wav PREDICTED EXPECTED [STEP_S]
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "../../src/mods/stems/stemsync.h"

/* stubs for what stemsync.c's worker part links (not used here) */
void rrm_log(const char *fmt, ...) { (void)fmt; }
long rrm_now_ms(void) { return 0; }
int stc_read(int d, int r, uint32_t f, uint32_t n, int16_t *out) { (void)d; (void)r; (void)f; (void)n; (void)out; return -1; }
void stc_roles(int d, unsigned mask) { (void)d; (void)mask; }
void smx_confirm(int d, int32_t shift) { (void)d; (void)shift; }

static int16_t *load(const char *f, uint32_t *frames)
{
    FILE *i = fopen(f, "rb");
    if (!i) { perror(f); exit(2); }
    fseek(i, 0, SEEK_END); long n = ftell(i); fseek(i, 0, SEEK_SET);
    char h[4] = { 0 };
    if (fread(h, 1, 4, i) != 4) exit(2);
    long off = memcmp(h, "RIFF", 4) ? 0 : 44;            /* the bank's canonical 44-byte header */
    fseek(i, off, SEEK_SET);
    int16_t *p = malloc((size_t)(n - off));
    if (!p || fread(p, 1, (size_t)(n - off), i) != (size_t)(n - off)) exit(2);
    fclose(i);
    *frames = (uint32_t)((n - off) / 4);
    return p;
}

int main(int argc, char **argv)
{
    if (argc < 5) { fprintf(stderr, "usage: %s STOCK.s16le FULL.s16le[.wav] PREDICTED EXPECTED [STEP_S]\n", argv[0]); return 2; }
    uint32_t ns, nf;
    int16_t *s = load(argv[1], &ns), *f = load(argv[2], &nf);
    int32_t pred = atoi(argv[3]), expect = atoi(argv[4]);
    double step = argc > 5 ? atof(argv[5]) : 1.0;
    static float x[SSY_CAP], y[SSY_CAP + 2 * SSY_RANGE];
    unsigned n = 0, ok = 0, wrong = 0, quiet = 0, ambig = 0, miss = 0;
    float cmin = 2, smax = -2;
    for (double t = 0.5; ; t += step) {
        uint32_t start = (uint32_t)(t * 44100);
        if (start + SSY_CAP > ns) break;
        for (uint32_t i = 0; i < SSY_CAP; i++) x[i] = (float)s[2 * (size_t)(start + i)] / 32768.0f;
        int64_t ylo = (int64_t)start - pred - SSY_RANGE, yhi = (int64_t)start - pred + SSY_CAP + SSY_RANGE;
        if (ylo < 0) ylo = 0;
        if (yhi > nf) yhi = nf;
        if (yhi - ylo < SSY_CAP + 2 * SSY_DEC) continue;
        for (int64_t k = ylo; k < yhi; k++) y[k - ylo] = (float)f[2 * k] / 32768.0f;
        struct ssy_res r;
        int rc = ssy_correlate(x, SSY_CAP, y, (uint32_t)(yhi - ylo), &r);
        int32_t sh = (int32_t)((int64_t)start - (ylo + r.o));
        n++;
        const char *what = 0;
        if (rc == SSY_OK && sh == expect) { ok++; if (r.corr < cmin) cmin = r.corr; if (r.second > smax) smax = r.second; }
        else if (rc == SSY_OK) { wrong++; what = "CONFIRMED A WRONG SHIFT"; }
        else if (rc == SSY_QUIET) { quiet++; what = "quiet"; }
        else if (rc == SSY_AMBIG) { ambig++; what = "unclear"; }
        else { miss++; what = "no match"; }
        if (what) printf("  %3u:%04.1f  %-24s corr %.4f next %.3f shift %d\n", (unsigned)(t / 60), t - 60 * (unsigned)(t / 60), what, (double)r.corr, (double)r.second, (int)sh);
    }
    printf("%u captures: %u confirmed %d (min corr %.4f, max next best %.3f), %u quiet, %u unclear, %u no match, %u WRONG\n",
           n, ok, (int)expect, (double)cmin, (double)smax, quiet, ambig, miss, wrong);
    return wrong ? 1 : 0;
}
