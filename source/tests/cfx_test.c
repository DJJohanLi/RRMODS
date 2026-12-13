/* cfx_test.c -- offline tests for the Color FX cores (src/cfx_dsp.h).
 * Built for the device CPU (ARMv7-A, softfp) and run under qemu by build.sh.
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 *
 * Prints one line per check: "PASS ..." or "FAIL ...", then RESULT ALL_PASS
 * or RESULT FAIL. Report lines ("INFO ...") are measurements, not checks.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/mods/colorfx/cfx_dsp.h"
#define CFX_REF_PARAM
#include "cfx_ref.h"

#define FS 44100
static int g_fail, g_pass;
static void check(int ok, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#include <stdarg.h>
static void check(int ok, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    printf("%s ", ok ? "PASS" : "FAIL");
    vprintf(fmt, ap); putchar('\n'); va_end(ap);
    if (ok) g_pass++; else g_fail++;
}

/* ---------------- uniform wrapper over the three effects ---------------- */
enum { CRUSH, SWEEP, SPACE, NOISEP, PITCHP, JET, GCOMP, FECHO, TREM, ZIP, CSWEEP, VOWEL, NFX };
static const char *FXN[NFX] = { "CRUSH", "SWEEP", "SPACE", "NOISE+", "PITCH+", "JET", "GATE/COMP", "FILTER ECHO",
                                "TREMOLO", "ZIP", "CLASSIC SWEEP", "VOWEL" };
static float g_spacemem[40000], g_pitchmem[8192], g_jetmem[2048], g_fechomem[65536], g_zipmem[65536];  /* sizes for 48 kHz */
typedef struct { int kind; cfx_crush c; cfx_sweep s; cfx_space p; cfx_noise n; cfx_pitch q; cfx_jet j; cfx_gcomp g; cfx_fecho e;
                 cfx_trem t; cfx_zip z; cfx_csweep w; cfx_vowel v; } fx_t;

static float g_par;                 /* PARAMETER for the run (d23), 0 = neutral */
static void dirty(float *m, int n) { for (int i = 0; i < n; i++) m[i] = (float)((i * 2654435761u) >> 8) * 1e-7f - 0.8f; }
static int g_dirty;                 /* d24: Space / Filter Echo memory starts dirty (unit: not cleared at init) */
static void fx_init(fx_t *f, int kind, float fs, float v)
{
    if (g_dirty && kind == SPACE) dirty(g_spacemem, (int)(sizeof g_spacemem / sizeof *g_spacemem));
    if (g_dirty && kind == FECHO) dirty(g_fechomem, (int)(sizeof g_fechomem / sizeof *g_fechomem));
    f->kind = kind;
    if (kind == CRUSH) { cfx_crush_init(&f->c, fs, v); cfx_crush_param(&f->c, g_par, 1); }
    if (kind == SWEEP) { cfx_sweep_init(&f->s, fs, v); cfx_sweep_param(&f->s, g_par, 1); }
    if (kind == SPACE) { cfx_space_init(&f->p, fs, v, g_spacemem, (int)(sizeof g_spacemem / sizeof *g_spacemem));
                         cfx_space_param(&f->p, g_par, 1); }
    if (kind == JET) { cfx_jet_init(&f->j, fs, v, g_jetmem, (int)(sizeof g_jetmem / sizeof *g_jetmem)); cfx_jet_param(&f->j, g_par, 1); }
    if (kind == GCOMP) { cfx_gcomp_init(&f->g, fs, v); cfx_gcomp_param(&f->g, g_par, 1); }
    if (kind == FECHO) { cfx_fecho_init(&f->e, fs, v, g_fechomem, (int)(sizeof g_fechomem / sizeof *g_fechomem)); cfx_fecho_param(&f->e, g_par, 1); }
    if (kind == NOISEP) { cfx_noise_init(&f->n, fs, v); cfx_noise_param(&f->n, g_par, 1); }
    if (kind == PITCHP) { cfx_pitch_init(&f->q, fs, v, g_pitchmem, (int)(sizeof g_pitchmem / sizeof *g_pitchmem));
                          cfx_pitch_param(&f->q, g_par, 1); }
    if (g_dirty && kind == ZIP) dirty(g_zipmem, (int)(sizeof g_zipmem / sizeof *g_zipmem));
    if (kind == TREM) { cfx_trem_init(&f->t, fs, v); cfx_trem_param(&f->t, g_par, 1); }
    if (kind == ZIP) { cfx_zip_init(&f->z, fs, v, g_zipmem, (int)(sizeof g_zipmem / sizeof *g_zipmem)); cfx_zip_param(&f->z, g_par, 1); }
    if (kind == CSWEEP) { cfx_csweep_init(&f->w, fs, v); cfx_csweep_param(&f->w, g_par, 1); }
    if (kind == VOWEL) { cfx_vowel_init(&f->v, fs, v); cfx_vowel_param(&f->v, g_par, 1); }
}
static void fx_set(fx_t *f, float v)
{
    if (f->kind == CRUSH) { cfx_crush_set(&f->c, v); cfx_crush_param(&f->c, g_par, 0); }
    if (f->kind == SWEEP) { cfx_sweep_set(&f->s, v); cfx_sweep_param(&f->s, g_par, 0); }
    if (f->kind == SPACE) { cfx_space_set(&f->p, v); cfx_space_param(&f->p, g_par, 0); }
    if (f->kind == JET) { cfx_jet_set(&f->j, v); cfx_jet_param(&f->j, g_par, 0); }
    if (f->kind == GCOMP) { cfx_gcomp_set(&f->g, v); cfx_gcomp_param(&f->g, g_par, 0); }
    if (f->kind == FECHO) { cfx_fecho_set(&f->e, v); cfx_fecho_param(&f->e, g_par, 0); }
    if (f->kind == NOISEP) { cfx_noise_set(&f->n, v); cfx_noise_param(&f->n, g_par, 0); }
    if (f->kind == PITCHP) { cfx_pitch_set(&f->q, v); cfx_pitch_param(&f->q, g_par, 0); }
    if (f->kind == TREM) { cfx_trem_set(&f->t, v); cfx_trem_param(&f->t, g_par, 0); }
    if (f->kind == ZIP) { cfx_zip_set(&f->z, v); cfx_zip_param(&f->z, g_par, 0); }
    if (f->kind == CSWEEP) { cfx_csweep_set(&f->w, v); cfx_csweep_param(&f->w, g_par, 0); }
    if (f->kind == VOWEL) { cfx_vowel_set(&f->v, v); cfx_vowel_param(&f->v, g_par, 0); }
}
static void fx_run(fx_t *f, const float *in, float *out, int n)
{
    if (f->kind == CRUSH) cfx_crush_process(&f->c, in, out, n);
    if (f->kind == SWEEP) cfx_sweep_process(&f->s, in, out, n);
    if (f->kind == SPACE) cfx_space_process(&f->p, in, out, n);
    if (f->kind == NOISEP) cfx_noise_process(&f->n, in, out, n);
    if (f->kind == PITCHP) cfx_pitch_process(&f->q, in, out, n);
    if (f->kind == JET) cfx_jet_process(&f->j, in, out, n);
    if (f->kind == GCOMP) cfx_gcomp_process(&f->g, in, out, n);
    if (f->kind == FECHO) cfx_fecho_process(&f->e, in, out, n);
    if (f->kind == TREM) cfx_trem_process(&f->t, in, out, n);
    if (f->kind == ZIP) cfx_zip_process(&f->z, in, out, n);
    if (f->kind == CSWEEP) cfx_csweep_process(&f->w, in, out, n);
    if (f->kind == VOWEL) cfx_vowel_process(&f->v, in, out, n);
}

/* Knob value the engine would store for a signed amount (-1..1), using the
 * middle raw value of the step so the round trip is exact. */
static float knob_for(float amt)
{
    int step = amt == 0.0f ? 127 : amt < 0 ? 126 - (int)lroundf(-amt * 126.0f)
                                           : 129 + (int)lroundf(amt * 126.0f);
    return ((float)(step * 4) + 1.5f) / 1023.0f;
}

/* ------------------------------ signals --------------------------------- */
static unsigned g_seed = 12345;
static float rnd(void) { g_seed = g_seed * 1664525u + 1013904223u; return (float)(g_seed >> 8) / 8388608.0f - 1.0f; }

#define MAXN (FS * 8)
static float *A, *B, *C;   /* stereo buffers, MAXN frames */

static void gen_music(float *x, int n)  /* log sweep 20 Hz..18 kHz + noise */
{
    double ph = 0, hz = 20; g_seed = 777;
    for (int i = 0; i < n; i++) {
        hz *= 1.000154; if (hz > 18000) hz = 20;   /* 20 Hz -> 18 kHz in ~1 s */
        ph += 2 * M_PI * hz / FS;
        float v = 0.5f * (float)sin(ph) + 0.05f * rnd();
        x[2 * i] = v; x[2 * i + 1] = 0.9f * v + 0.02f * rnd();
    }
}
static void gen_sine(float *x, int n, double hz, float amp)
{
    for (int i = 0; i < n; i++) { float v = amp * (float)sin(2 * M_PI * hz * i / FS); x[2 * i] = v; x[2 * i + 1] = v; }
}
static double rms(const float *x, int a, int b)
{
    double s = 0; for (int i = a; i < b; i++) s += (double)x[2 * i] * x[2 * i] + (double)x[2 * i + 1] * x[2 * i + 1];
    return sqrt(s / (2.0 * (b - a)) + 1e-30);
}
static double db(double r) { return 20 * log10(r + 1e-30); }
static double knob_amount_abs(double a);
static int count_bad(const float *x, int n, float lim)
{
    int b = 0; for (int i = 0; i < 2 * n; i++) if (!(fabsf(x[i]) <= lim)) b++; return b;
}
static float peak(const float *x, int n) { float p = 0; for (int i = 0; i < 2 * n; i++) if (fabsf(x[i]) > p) p = fabsf(x[i]); return p; }

static float knob_for(float amt);
static double knob_amount_abs(double a) { return fabs(cfx_knob_amount(knob_for((float)-a))); }

/* process a whole buffer in blocks, knob fixed */
static void run_fixed(int kind, float v, const float *in, float *out, int n, int blk)
{
    static fx_t f; fx_init(&f, kind, FS, v);
    for (int i = 0; i < n; i += blk) fx_run(&f, in + 2 * i, out + 2 * i, (n - i < blk) ? n - i : blk);
}

/* --------------------------------- T0 ----------------------------------- */
static void t_math(void)
{
    double e2 = 0, es = 0;
    for (float x = -60.0f; x <= 60.0f; x += 0.0137f) {
        double r = exp2((double)x), m = cfx_exp2(x);
        double e = fabs(m - r) / r; if (e > e2) e2 = e;
    }
    for (int i = 0; i <= 20000; i++) {
        float w = (float)(M_PI * i / 20000.0), s, c;
        cfx_sincos(w, &s, &c);
        double e = fmax(fabs(s - sin(w)), fabs(c - cos(w))); if (e > es) es = e;
    }
    check(e2 < 1e-6, "MATH exp2 max rel err %.2e (< 1e-6)", e2);
    check(es < 2e-6, "MATH sincos max abs err %.2e on [0,pi] (< 2e-6)", es);
    int ok = 1;
    for (int k = 0; k <= 1023; k++) {
        float v = k / 1023.0f, a = cfx_knob_amount(v);
        int step = ((int)(v * 1023.0f)) >> 2;
        int neutral = step >= 126 && step <= 129;
        if (neutral != (a == 0.0f)) ok = 0;
    }
    check(ok && cfx_knob_amount(0.0f) == -1.0f && cfx_knob_amount(1.0f) == 1.0f,
          "KNOB neutral exactly at stock steps 126..129, ends -1/+1");
    int lo = -1, hi = -1;
    for (int k = 0; k <= 1023; k++) if (cfx_knob_amount(k / 1023.0f) == 0.0f) { if (lo < 0) lo = k; hi = k; }
    printf("INFO KNOB neutral raw range %d..%d of 1023 (v %.4f..%.4f)\n", lo, hi, lo / 1023.0, hi / 1023.0);
    ok = 1;
    for (int i = 0; i <= 20; i++) { float a = -1.0f + i * 0.1f; if (fabsf(cfx_knob_amount(knob_for(a)) - a) > 0.5f / 126) ok = 0; }
    check(ok, "KNOB test helper round-trips amounts");
}

/* --------------------------- T1 centre = clean -------------------------- */
static void t_centre(void)
{
    int n = FS;
    gen_music(A, n);
    for (int k = 0; k < NFX; k++) {
        int worst = 0; float worstd = 0;
        for (int raw = 504; raw <= 520; raw++) {
            float v = raw == 520 ? 0.5f : raw / 1023.0f;
            run_fixed(k, v, A, B, n, 256);
            float d = 0; for (int i = 0; i < 2 * n; i++) { float e = fabsf(B[i] - A[i]); if (e > d) d = e; }
            if (d > worstd) { worstd = d; worst = raw; }
        }
        check(worstd == 0.0f, "CENTRE %s bit-identical to input for raw 504..519 and v=0.5 (worst diff %.3g at raw %d)",
              FXN[k], worstd, worst);
        /* from full back to centre: exact again once the knob chase settles */
        static fx_t f; fx_init(&f, k, FS, 1.0f);
        fx_run(&f, A, B, FS / 2);
        fx_set(&f, 0.5f);
        fx_run(&f, A + FS, B + FS, n - FS / 2);
        int first = -1;
        for (int i = n - 1; i >= FS / 2; i--) if (B[2 * i] != A[2 * i] || B[2 * i + 1] != A[2 * i + 1]) { first = i; break; }
        double ms = first < 0 ? 0 : (first - FS / 2) * 1000.0 / FS;
        check(ms < 60.0, "CENTRE %s exact again %.1f ms after returning from full (< 60 ms)", FXN[k], ms);
    }
}

/* ---------------- T2 continuity through the neutral zone ---------------- */
static void t_continuity(void)
{
    int n = FS * 2;
    gen_sine(A, n, 1000.0, 0.5f);
    float dxmax = 0; for (int i = 1; i < n; i++) { float d = fabsf(A[2 * i] - A[2 * i - 2]); if (d > dxmax) dxmax = d; }
    for (int k = 0; k < NFX; k++) {
        static fx_t f; fx_init(&f, k, FS, 470 / 1023.0f);
        int blk = 64;
        for (int i = 0; i < n; i += blk) {      /* raw 470 -> 560 over 2 s, one ADC count per ~22 ms */
            int raw = 470 + (int)((560 - 470) * (double)i / n);
            fx_set(&f, raw / 1023.0f);
            fx_run(&f, A + 2 * i, B + 2 * i, blk);
        }
        float dy = 0; int at = 0;
        for (int i = 1; i < n; i++) { float d = fabsf(B[2 * i] - B[2 * i - 2]); if (d > dy) { dy = d; at = i; } }
        check(dy <= 1.5f * dxmax, "CLICK %s knob 470->560 through centre: max step %.4f vs dry %.4f (<= 1.5x) at %.3fs",
              FXN[k], dy, dxmax, (double)at / FS);
    }
}

/* ------------------------- T3 mid positions ----------------------------- */
#define NPK 12
static const float AMTS[] = { -1.0f, -0.75f, -0.5f, -0.25f, -0.1f, 0.1f, 0.25f, 0.5f, 0.75f, 1.0f };
#define NAMT ((int)(sizeof AMTS / sizeof *AMTS))

static int monotonic(const double *m, int n, int dir)   /* dir +1 rising, -1 falling */
{
    for (int i = 1; i < n; i++) if (dir * (m[i] - m[i - 1]) < -0.05) return 0;
    return 1;
}

static void t_positions(void)
{
    int n = FS * 3;
    gen_music(A, n);
    double dry = rms(A, FS / 2, n);
    for (int k = 0; k < NFX; k++) {
        int bad = 0; float pk = 0;
        printf("INFO %s position table (amount: level change dB, peak):", FXN[k]);
        for (int j = 0; j < NAMT; j++) {
            run_fixed(k, knob_for(AMTS[j]), A, B, n, 256);
            bad += count_bad(B, n, 4.0f);
            float p = peak(B, n); if (p > pk) pk = p;
            printf(" %+.2f:%+.1f/%.2f", AMTS[j], db(rms(B, FS / 2, n) / dry), p);
        }
        printf("\n");
        check(bad == 0, "POS %s all 10 positions finite and |y| <= 4 (peak %.2f)", FXN[k], pk);
    }

    /* Crush: distortion grows with |amount| on both sides (SNR falls). */
    double snr[NAMT];
    for (int j = 0; j < NAMT; j++) {
        run_fixed(CRUSH, knob_for(AMTS[j]), A, B, n, 256);
        double e = 0, s = 0;
        for (int i = FS / 2; i < n; i++) for (int c = 0; c < 2; c++) {
            double d = B[2 * i + c] - A[2 * i + c]; e += d * d; s += (double)A[2 * i + c] * A[2 * i + c];
        }
        snr[j] = 10 * log10(s / (e + 1e-30));
    }
    printf("INFO CRUSH SNR vs dry dB:"); for (int j = 0; j < NAMT; j++) printf(" %+.2f:%.1f", AMTS[j], snr[j]); printf("\n");
    double left[5], right[5];
    for (int j = 0; j < 5; j++) { left[j] = snr[4 - j]; right[j] = snr[5 + j]; }
    check(monotonic(left, 5, -1) && monotonic(right, 5, -1), "POS CRUSH more crushed the further from centre, both sides");

    /* Sweep right: band narrows toward 2 kHz. */
    static const double HZ[3] = { 100, 2000, 10000 };
    double g[3][6];
    static const float RA[6] = { 0.0f, 0.1f, 0.25f, 0.5f, 0.75f, 1.0f };
    for (int h = 0; h < 3; h++) {
        gen_sine(C, FS, HZ[h], 0.5f);
        double d0 = rms(C, FS / 2, FS);
        for (int j = 0; j < 6; j++) {
            run_fixed(SWEEP, knob_for(RA[j]), C, B, FS, 256);
            g[h][j] = db(rms(B, FS / 2, FS) / d0);
        }
    }
    printf("INFO SWEEP right gain dB (amount 0,.1,.25,.5,.75,1):");
    for (int h = 0; h < 3; h++) { printf(" %gHz[", HZ[h]); for (int j = 0; j < 6; j++) printf("%s%.1f", j ? " " : "", g[h][j]); printf("]"); }
    printf("\n");
    double r0[6], r2[6];                       /* shape relative to 2 kHz (make-up gain cancels) */
    for (int j = 0; j < 6; j++) { r0[j] = g[0][j] - g[1][j]; r2[j] = g[2][j] - g[1][j]; }
    check(monotonic(r0, 6, -1) && monotonic(r2, 6, -1) && r0[5] < -30 && r2[5] < -12,
          "POS SWEEP right: 100 Hz and 10 kHz fall steadily vs 2 kHz (full: %.0f / %.0f dB)", r0[5], r2[5]);
    check(g[1][5] > -3.0 && g[1][5] < 6.5, "POS SWEEP right: 2 kHz stays audible at full (%.1f dB)", g[1][5]);

    /* Space: tail after the input stops grows with |amount|. */
    double tail[NAMT];
    for (int i = 0; i < n; i++) if (i > FS) A[2 * i] = A[2 * i + 1] = 0;
    for (int j = 0; j < NAMT; j++) {
        run_fixed(SPACE, knob_for(AMTS[j]), A, B, FS * 2, 256);
        tail[j] = db(rms(B, FS + FS / 10, FS + FS / 2));
    }
    printf("INFO SPACE tail dBFS 0.1-0.5 s after stop:"); for (int j = 0; j < NAMT; j++) printf(" %+.2f:%.1f", AMTS[j], tail[j]); printf("\n");
    for (int j = 0; j < 5; j++) { left[j] = tail[4 - j]; right[j] = tail[5 + j]; }
    check(monotonic(left, 5, 1) && monotonic(right, 5, 1), "POS SPACE longer/louder tail the further from centre, both sides");
}

/* -------- T3b no dropout: music at real levels, every position ---------- */
/* alpha2 on hardware: Crush rounded normal-level music to silence at the ends.
 * Music at -6, -20 and -35 dBFS peak; every effect at every position must stay
 * within -12 dB of the dry level (the gate is tested separately). */
static void t_nodropout(void)
{
    int n = FS * 2;
    static const float LV[3] = { 0.5f, 0.1f, 0.018f };
    for (int k = 0; k < NFX; k++) {
        double worst = 99; float wa = 0, wl = 0;
        for (int L = 0; L < 3; L++) {
            gen_music(A, n);
            for (int i = 0; i < 2 * n; i++) A[i] *= LV[L] / 0.55f;
            double dry = rms(A, FS / 2, n);
            for (int j = 0; j < NAMT; j++) {
                if ((k == SWEEP || k == GCOMP) && AMTS[j] < 0) continue;   /* gates: tested separately */
                run_fixed(k, knob_for(AMTS[j]), A, B, n, 256);
                double d = db(rms(B, FS / 2, n) / dry);
                if (d < worst) { worst = d; wa = AMTS[j]; wl = LV[L]; }
            }
        }
        check(worst > -12.0, "LEVEL %s never drops out: worst %.1f dB (amount %+.2f, peak %.3f) > -12 dB",
              FXN[k], worst, wa, wl);
    }
}

/* ------------------- T4 the hit gate (d25: Sweep and Gate/Comp left) ------------------ */
/* Drum patterns (16 steps; K kick, S snare, s ghost, h hat) over a bed: a bass line
 * (f0 + 4 f0 + 6.02 f0) and a pad (220 / 277 / 330 / 880 Hz, swelling 0.2 .. 1.0 at
 * 0.2 Hz). Bed 1 = bass 0.3, pad 0.15 (drums peak about 0.8); bed 2 = bass 0.5,
 * pad 0.25 (louder than a usual mix). */
static void drums(float *x, int n, double bpm, const char *pat, int *hits, int *nh)
{
    double st = 60.0 / bpm / 4; memset(x, 0, sizeof(float) * 2 * n); *nh = 0;
    for (int s = 0;; s++) {
        int t0 = (int)(s * st * FS); if (t0 >= n) break;
        char c = pat[s % 16];
        if (c == 'K' || c == 'S') hits[(*nh)++] = t0;
        for (int i = 0; i < (int)(0.3 * FS) && t0 + i < n; i++) {
            double t = (double)i / FS; float v = 0;
            if (c == 'K') v = (float)(0.8 * exp(-t / 0.06) * sin(2 * M_PI * (50 + 80 * exp(-t / 0.02)) * t));
            if (c == 'S') v = (float)(0.6 * exp(-t / 0.05) * (0.6 * rnd() + 0.4 * sin(2 * M_PI * 190 * t)));
            if (c == 's') v = 0.2f * (float)exp(-t / 0.03) * rnd();
            if (c == 'h') v = 0.15f * (float)exp(-t / 0.012) * rnd();
            x[2 * (t0 + i)] += v; x[2 * (t0 + i) + 1] += v;
        }
    }
}
static void bed(float *x, int n, float bass, float pad, double f0)
{
    for (int i = 0; i < n; i++) {
        double t = (double)i / FS;
        float b = (float)(bass * (0.6 * sin(2 * M_PI * f0 * t) + 0.25 * sin(2 * M_PI * 4 * f0 * t) + 0.15 * sin(2 * M_PI * 6.02 * f0 * t)));
        float p = (float)(pad * (0.6 + 0.4 * sin(2 * M_PI * 0.2 * t)) * (sin(2 * M_PI * 220 * t) + sin(2 * M_PI * 277.2 * t)
                          + sin(2 * M_PI * 329.6 * t) + 0.5 * sin(2 * M_PI * 880 * t)) / 3.5);
        x[2 * i] += b + p; x[2 * i + 1] += b + 0.9f * p;
    }
}
static const char *HOUSE = "K.h.K.h.K.h.K.h.", *BREAK = "K.h.S.hsh.KKS.hs";
static float *g_gain;              /* gate gain per frame (MAXN) */
/* the gate's gain over A (n frames), kind SWEEP or GCOMP, COLOR amt, PARAMETER par, deck BPM */
static void gate_run(int kind, float amt, float par, float bpm, int n)
{
    static cfx_sweep sw; static cfx_gcomp gc;
    if (kind == SWEEP) { cfx_sweep_init(&sw, FS, knob_for(amt)); cfx_sweep_bpm(&sw, bpm); cfx_sweep_param(&sw, par, 1); }
    else               { cfx_gcomp_init(&gc, FS, knob_for(amt)); cfx_gcomp_bpm(&gc, bpm); cfx_gcomp_param(&gc, par, 1); }
    for (int i = 0; i < n; i++) {
        if (kind == SWEEP) { cfx_sweep_process(&sw, A + 2 * i, B + 2 * i, 1); g_gain[i] = sw.gl; }
        else               { cfx_gcomp_process(&gc, A + 2 * i, B + 2 * i, 1); g_gain[i] = gc.gl; }
    }
}
/* main hits (K, S): how many miss (gain not 0.9 within 12 ms), the mean / worst delay to 0.9,
 * and the mean gain in the second half of the 16th after each hit */
static void hit_score(int kind, double bpm, const char *pat, int bd, float par, int *miss, int *nm, double *dav, double *dmx, double *tail)
{
    static const float BED[3][2] = { { 0, 0 }, { 0.3f, 0.15f }, { 0.5f, 0.25f } };
    int n = FS * 5, hits[400], nh;                  /* 2 s warm-up, then 3 s scored (qemu time) */
    g_seed = 777; drums(A, n, bpm, pat, hits, &nh);
    if (bd) bed(A, n, BED[bd][0], BED[bd][1], 45.0);
    gate_run(kind, -1.0f, par, (float)bpm, n);
    int st = (int)(60.0 / bpm / 4 * FS), lim = (int)(0.012 * FS), d = 0;
    *miss = *nm = 0; *dav = *dmx = *tail = 0;
    for (int h = 0; h < nh; h++) {
        int t = hits[h]; if (t < 2 * FS || t + st >= n) continue;
        (*nm)++;
        int k = t; while (k < t + lim && g_gain[k] < 0.9f) k++;
        if (k >= t + lim) (*miss)++;
        else { double ms = (k - t) * 1000.0 / FS; *dav += ms; if (ms > *dmx) *dmx = ms; d++; }
        double s = 0; for (int i = t + st / 2; i < t + st; i++) s += g_gain[i];
        *tail += s / (st - st / 2);
    }
    if (d) *dav /= d;
    if (*nm) *tail /= *nm;
}
/* bed only (no drums): times the gate opens (gain up through 0.5) in 5 s after 1 s */
static int bed_opens(int kind, float amt, float par, int bd, double f0)
{
    static const float BED[3][2] = { { 0, 0 }, { 0.3f, 0.15f }, { 0.5f, 0.25f } };
    int n = FS * 6, o = 0, was = 0;
    memset(A, 0, sizeof(float) * 2 * n); bed(A, n, BED[bd][0], BED[bd][1], f0);
    gate_run(kind, amt, par, 174.0f, n);
    for (int i = FS; i < n; i++) { int op = g_gain[i] > 0.5f; if (op && !was) o++; was = op; }
    return o;
}
static void t_hitgate(void)
{
    static const double BPM[2] = { 128, 174 };
    static const char *const *PAT[2] = { &HOUSE, &BREAK };
    static const float PS[3] = { -1.0f, 0.0f, 1.0f };
    /* the detector is the same core in both effects: the full matrix runs on Gate/Comp, Sweep
     * gets a short check of its own wiring below (qemu time) */
    for (int kk = 1; kk < 2; kk++) {
        int kind = kk ? GCOMP : SWEEP;
        int mp = 0, mc = 0, m1 = 0, mb1 = 0, mb2 = 0, mh = 0, nt = 0, nt0 = 0; double dmaxp = 0, tmax = 0;
        for (int b = 0; b < 2; b++) for (int q = 0; q < 2; q++) {
            int miss, nm; double dav, dmx, tail;
            const char *pat = *PAT[q];
            /* no bed, at every PARAMETER */
            for (int p = 0; p < 3; p++) {
                hit_score(kind, BPM[b], pat, 0, PS[p], &miss, &nm, &dav, &dmx, &tail);
                if (p == 0) { mh += miss; nt0 += nm; } else if (p == 1) mc += miss; else { mp += miss; if (dmx > dmaxp) dmaxp = dmx; }
                if (tail > tmax) tmax = tail;
            }
            hit_score(kind, BPM[b], pat, 1, 0.0f, &miss, &nm, &dav, &dmx, &tail); m1 += miss; nt += nm;
            if (tail > tmax) tmax = tail;
            printf("INFO %s hit gate %s %.0f BPM, bed 1, PARAMETER 0: %d of %d main hits missed, delay %.1f ms (worst %.1f), tail %.2f\n",
                   FXN[kind], q ? "break" : "house", BPM[b], miss, nm, dav, dmx, tail);
            hit_score(kind, BPM[b], pat, 1, 1.0f, &miss, &nm, &dav, &dmx, &tail); mb1 += miss;
            if (tail > tmax) tmax = tail;
            hit_score(kind, BPM[b], pat, 2, 1.0f, &miss, &nm, &dav, &dmx, &tail); mb2 += miss;
            if (tail > tmax) tmax = tail;
        }
        printf("INFO %s hit gate, main hits missed of %d per row: no bed p-1 %d, p0 %d, p+1 %d; bed 1 p0 %d, p+1 %d; bed 2 p+1 %d\n",
               FXN[kind], nt, mh, mc, mp, m1, mb1, mb2);
        check(mp == 0 && dmaxp <= 4.0, "HIT %s drums alone, PARAMETER full right: every kick and snare opens it, within %.1f ms (<= 4)", FXN[kind], dmaxp);
        check(mc * 20 <= nt, "HIT %s drums alone, PARAMETER centre: %d of %d main hits missed (<= 5 %%)", FXN[kind], mc, nt);
        check(mh > mc && mh * 2 <= nt, "HIT %s drums alone, PARAMETER full left (hardest only): fewer hits (%d of %d missed, <= 50 %%)", FXN[kind], mh, nt);
        check(m1 * 10 <= nt && mb1 * 10 <= nt, "HIT %s bass + pad under the drums: %d (centre) / %d (full right) of %d main hits missed (<= 10 %%)", FXN[kind], m1, mb1, nt);
        check(mb2 * 5 <= nt, "HIT %s loud bass + pad (bed 2), PARAMETER full right: %d of %d main hits missed (<= 20 %%)", FXN[kind], mb2, nt);
        if (kind == GCOMP) check(tmax < 0.05, "HIT %s full left: shut in the second half of each 16th after a hit (gain %.3f < 0.05)", FXN[kind], tmax);
        /* nothing steady opens it */
        int worst0 = 0, worst1 = 0;
        for (int bd = 1; bd <= 2; bd++) for (double f0 = 35; f0 <= 60; f0 += 12.5) {
            static const float AM[2] = { -0.1f, -1.0f };            /* COLOR sets only the hold */
            for (int a = 0; a < 2; a++) {
                int o0 = bed_opens(kind, AM[a], -1.0f, bd, f0), o1 = bed_opens(kind, AM[a], 0.0f, bd, f0), o2 = bed_opens(kind, AM[a], 1.0f, bd, f0);
                if (o0 > worst0) worst0 = o0;
                if (o1 > worst0) worst0 = o1;
                if (o2 > worst1) worst1 = o2;
            }
        }
        check(worst0 == 0, "HIT %s bass line + pad alone (35-60 Hz, two levels), PARAMETER left / centre: never opens (worst %d in 5 s)", FXN[kind], worst0);
        check(worst1 <= 5, "HIT %s bass line + pad alone, PARAMETER full right: at most 1 a second (worst %d in 5 s)", FXN[kind], worst1);
    }
    {   int miss, nm; double dav, dmx, tail;
        hit_score(SWEEP, 174, BREAK, 1, 0.0f, &miss, &nm, &dav, &dmx, &tail);
        int o = bed_opens(SWEEP, -1.0f, 0.0f, 2, 47.5);
        printf("INFO SWEEP hit gate break 174 BPM, bed 1, PARAMETER 0: %d of %d main hits missed, delay %.1f ms (worst %.1f); bed 2 alone opens %d\n", miss, nm, dav, dmx, o);
        check(miss * 10 <= nm && o == 0, "HIT SWEEP (same core): break at 174 BPM over a bass line + pad, %d of %d missed (<= 10 %%); bed alone never opens", miss, nm); }
    /* hold length = beats at the deck BPM; closes fast */
    static const float AM[2] = { -0.05f, -1.0f };
    for (int kk = 0; kk < 2; kk++) {
        int kind = kk ? GCOMP : SWEEP, ok = 1; double worstc = 0;
        for (int b = 0; b < 2; b++) for (int a = 0; a < 2; a++) {
            int n = FS; memset(A, 0, sizeof(float) * 2 * n);
            int t0 = FS / 2; for (int i = 0; i < FS / 10; i++) { float v = 0.5f * (float)sin(2 * M_PI * 1000.0 * i / FS); A[2 * (t0 + i)] = A[2 * (t0 + i) + 1] = v; }
            gate_run(kind, AM[a], 0.0f, (float)BPM[b], n);
            int i = t0; while (i < n && g_gain[i] < 0.5f) i++;
            int j = i; while (j < n && g_gain[j] >= 0.5f) j++;
            /* open 0.5 ms and close 2.5 ms time constants: above 0.5 for the hold + 1.73 - 0.35 ms */
            int k = j; while (k < n && g_gain[k] >= 0.1f) k++;
            double am = AM[a] < 0 ? -AM[a] : AM[a];
            double want = cfx_exp2(-(kind == GCOMP ? 3.0f : 2.0f) - 2.0f * (float)knob_amount_abs(am)) * 60.0 / BPM[b] * 1000.0;
            double got = (j - i) * 1000.0 / FS - 1.39, cl = (k - j) * 1000.0 / FS;
            printf("INFO %s hold at %.0f BPM, COLOR %+.2f: %.1f ms (beats give %.1f), gain 0.5 -> 0.1 in %.1f ms\n", FXN[kind], BPM[b], AM[a], got, want, cl);
            if (got < want - 0.5 || got > want + 4.0) ok = 0;   /* the hold restarts while the hit still rises (up to one 4 ms window) */
            if (cl > worstc) worstc = cl;
        }
        check(ok, "HIT %s hold = %s beat near centre .. %s beat at full left at the deck BPM (-0.5 .. +4 ms)", FXN[kind],
              kind == GCOMP ? "1/8" : "1/4", kind == GCOMP ? "1/32" : "1/16");
        check(worstc <= 4.5, "HIT %s closes from 0.5 to 0.1 within %.1f ms (<= 4.5)", FXN[kind], worstc);
    }
}

/* ------------------------- T5 block-size invariance --------------------- */
static void t_blocks(void)
{
    int n = FS * 2;
    gen_music(A, n);
    static const int BS[] = { 1, 7, 64, 441, 960, -1 };
    for (int k = 0; k < NFX; k++) {
        int ok = 1;
        for (int b = -1; b < (int)(sizeof BS / sizeof *BS); b++) {
            static fx_t f; fx_init(&f, k, FS, 0.2f);
            float *dst = b < 0 ? C : B;
            unsigned seed = 99;
            for (int i = 0; i < n;) {
                int ev = ((i / 3000) + 1) * 3000;            /* knob moves every 3000 frames */
                int blk = b < 0 ? 256 : BS[b] > 0 ? BS[b] : (int)((seed = seed * 1103515245u + 12345u) >> 16) % 960 + 1;
                int m = blk; if (i + m > ev) m = ev - i; if (i + m > n) m = n - i;
                fx_run(&f, A + 2 * i, dst + 2 * i, m);
                i += m;
                if (i == ev) fx_set(&f, (float)((i / 3000) % 11) / 10.0f);
            }
            if (b >= 0 && memcmp(B, C, (size_t)n * 2 * sizeof(float)) != 0) ok = 0;
        }
        check(ok, "BLOCKS %s output identical for block sizes 1, 7, 64, 441, 960 and random (knob moving)", FXN[k]);
    }
}

/* ---------------------- T6 bad input, re-init, rates --------------------- */
static void t_robust(void)
{
    int n = FS;
    for (int k = 0; k < NFX; k++) {
        gen_music(A, n);
        A[2 * 1000] = NAN; A[2 * 1001 + 1] = INFINITY; A[2 * 1002] = 1e10f; A[2 * 1003] = 1e-40f;
        run_fixed(k, knob_for(1.0f), A, B, n, 256);
        int bad = count_bad(B + 2 * (1000 + FS / 10), n - 1000 - FS / 10, 4.0f);
        int badall = count_bad(B, n, 1e6f);
        check(bad == 0, "ROBUST %s recovers within 100 ms after NaN/Inf/1e10 input (%d bad samples after)", FXN[k], bad);
        printf("INFO ROBUST %s non-finite or >1e6 output samples overall: %d\n", FXN[k], badall);
    }
    /* 48 kHz works too, and Space with too little memory stays exactly dry */
    gen_music(A, FS);
    for (int k = 0; k < NFX; k++) {
        static fx_t f; fx_init(&f, k, 48000.0f, knob_for(1.0f));
        fx_run(&f, A, B, FS);
        check(count_bad(B, FS, 4.0f) == 0, "RATE %s runs at 48 kHz", FXN[k]);
    }
    printf("INFO SPACE memory: %d floats at 44.1 kHz, %d at 48 kHz (%d bytes per channel pair at 48 kHz)\n",
           cfx_space_floats(44100), cfx_space_floats(48000), cfx_space_floats(48000) * 4);
    static cfx_space sp;
    cfx_space_init(&sp, FS, knob_for(1.0f), g_spacemem, 1000);
    cfx_space_process(&sp, A, B, FS);
    check(memcmp(A, B, FS * 2 * sizeof(float)) == 0, "SPACE too little memory -> exact bypass, no overrun");
    static cfx_pitch pq;
    cfx_pitch_init(&pq, FS, knob_for(1.0f), g_pitchmem, 1000);
    cfx_pitch_process(&pq, A, B, FS);
    check(memcmp(A, B, FS * 2 * sizeof(float)) == 0, "PITCH+ too little memory -> exact bypass, no overrun");
    printf("INFO PITCH+ memory: %d floats at 44.1 kHz, %d at 48 kHz (%d bytes per object at 48 kHz)\n",
           cfx_pitch_floats(44100), cfx_pitch_floats(48000), cfx_pitch_floats(48000) * 4);
    /* re-initialise mid-stream (what the engine does on every switch) */
    for (int k = 0; k < NFX; k++) {
        static fx_t f; fx_init(&f, k, FS, knob_for(1.0f));
        fx_run(&f, A, B, FS / 2);
        fx_init(&f, k, FS, knob_for(-1.0f));
        fx_run(&f, A + FS, B + FS, FS / 2);
        check(count_bad(B, FS, 4.0f) == 0, "REINIT %s mid-stream re-initialise is clean", FXN[k]);
    }
}

/* ---------------------------- T7 Space decay ---------------------------- */
static void t_decay(void)
{
    int n = FS * 5;
    memset(A, 0, (size_t)n * 2 * sizeof(float));
    A[0] = A[1] = 1.0f;
    run_fixed(SPACE, knob_for(1.0f), A, B, n, 256);
    float early = 0, late = 0;
    for (int i = 0; i < FS / 2; i++) if (fabsf(B[2 * i]) > early) early = fabsf(B[2 * i]);
    for (int i = FS * 4; i < n; i++) if (fabsf(B[2 * i]) > late) late = fabsf(B[2 * i]);
    check(count_bad(B, n, 4.0f) == 0 && late < early * 0.001f,
          "DECAY SPACE full: impulse tail falls from %.3f to %.2e after 4 s (< 0.1%%)", early, late);
}

/* T7b (d24): Space idles at neutral. Loud input at full, then neutral with silence
 * for `wait` s, then full again with silence: back within the 0.25 s grace the tail
 * goes on (tank kept); after it the tank has been cleared, so nothing old comes back. */
static float space_back(double wait)
{
    static fx_t f; fx_init(&f, SPACE, FS, knob_for(1.0f));
    int a = FS, w = (int)(wait * FS), b = FS / 2;
    gen_music(A, a);
    fx_run(&f, A, B, a);
    memset(A, 0, (size_t)(w + b) * 2 * sizeof(float));
    fx_set(&f, 0.5f);
    for (int i = 0; i < w; i += 256) fx_run(&f, A + 2 * i, B, w - i < 256 ? w - i : 256);
    fx_set(&f, knob_for(1.0f));
    fx_run(&f, A, B, b);
    return peak(B, b);
}
static void t_spaceidle(void)
{
    float in_grace = space_back(0.10), mid_clear = space_back(0.30), idle = space_back(1.0);
    printf("INFO SPACE back to full after neutral: 0.10 s %.2e, 0.30 s %.2e, 1.0 s %.2e (peak)\n",
           in_grace, mid_clear, idle);
    check(in_grace > 1e-3f, "SPACE back within the grace time: tail goes on (%.2e)", in_grace);
    check(mid_clear < 1e-6f && idle < 1e-6f,
          "SPACE back after the grace time: clean tank, no old tail (%.2e, %.2e < 1e-6)", mid_clear, idle);
}

/* ----------------------- T8 PARAMETER (d23, AUX knob) ------------------- */
static double tone_gain(int kind, float amt, double hz)
{
    int n = FS;
    gen_sine(A, n, hz, 0.3f);
    run_fixed(kind, knob_for(amt), A, B, n, 256);
    return db(rms(B, FS / 2, n) / rms(A, FS / 2, n));
}
static double crush_err(float amt)
{
    int n = FS;
    gen_music(A, n);
    run_fixed(CRUSH, knob_for(amt), A, B, n, 256);
    for (int i = 0; i < 2 * n; i++) C[i] = B[i] - A[i];
    return db(rms(C, FS / 2, n) / rms(A, FS / 2, n));
}
static void t_param(void)
{
    /* neutral: hashes made by tests/cfx_ref.h. Crush = d22's cfx_dsp.h (main bf1a52e).
     * Sweep re-made on purpose in d24 (gate detector, close time and hysteresis changed;
     * d22 / d23 hash was 4a300459356fe361) and in d25 (hit gate; d24 45c2b3db856aa0a7). */
    uint64_t hc = cfx_ref_run(0), hs = cfx_ref_run(1);
    check(hc == 0xc157ff90453e8b40ull && hs == 0xce04245a39d32064ull,
          "PARAM neutral: Crush bit-identical to d22, Sweep to d25 (%016llx %016llx)",
          (unsigned long long)hc, (unsigned long long)hs);
    static const float PS[3] = { -1.0f, 0.0f, 1.0f };
    double e[2][3];
    for (int side = 0; side < 2; side++)
        for (int j = 0; j < 3; j++) { g_par = PS[j]; e[side][j] = crush_err(side ? 0.3f : -0.3f); }
    g_par = 0;
    printf("INFO CRUSH +-0.30 error vs dry: p=-1 %.1f / %.1f dB, p=0 %.1f / %.1f, p=+1 %.1f / %.1f\n",
           e[0][0], e[1][0], e[0][1], e[1][1], e[0][2], e[1][2]);
    check(e[0][0] < e[0][1] - 3 && e[0][1] < e[0][2] - 3 && e[1][0] < e[1][1] - 3 && e[1][1] < e[1][2] - 3,
          "PARAM CRUSH clockwise = more effect, both COLOR sides (3 dB steps or more)");
    double g3[3], g5[3];
    for (int j = 0; j < 3; j++) { g_par = PS[j]; g3[j] = tone_gain(SWEEP, 0.5f, 250); g5[j] = tone_gain(SWEEP, 0.5f, 6000); }
    g_par = 0;
    printf("INFO SWEEP +0.50 band: 250 Hz %.1f / %.1f / %.1f dB, 6 kHz %.1f / %.1f / %.1f dB (p = -1 / 0 / +1)\n",
           g3[0], g3[1], g3[2], g5[0], g5[1], g5[2]);
    check(g3[2] < g3[1] - 3 && g3[1] <= g3[0] && g5[0] < g5[1] - 3 && g5[1] < g5[2] + 0.5,
          "PARAM SWEEP right: band centre moves up clockwise (250 Hz falls, 6 kHz rises)");
    {   /* left (d25): PARAMETER = the hit gate's sensitivity; clockwise = more hits open it */
        int miss[3], nm; double dav, dmx, tail;
        for (int j = 0; j < 3; j++) hit_score(SWEEP, 174, BREAK, 1, PS[j], &miss[j], &nm, &dav, &dmx, &tail);
        int det[3]; for (int j = 0; j < 3; j++) { static cfx_sweep x; int n = FS * 8, hh[400], nh;
            g_seed = 777; drums(A, n, 174, BREAK, hh, &nh); bed(A, n, 0.3f, 0.15f, 45.0);
            cfx_sweep_init(&x, FS, knob_for(-0.5f)); cfx_sweep_bpm(&x, 174); cfx_sweep_param(&x, PS[j], 1);
            cfx_sweep_process(&x, A, B, n); det[j] = (int)x.hit.hits; }
        printf("INFO SWEEP -0.50 gate at 174 BPM, break + bed: gate openings %d / %d / %d, main hits missed %d / %d / %d (p = -1 / 0 / +1)\n",
               det[0], det[1], det[2], miss[0], miss[1], miss[2]);
        check(det[0] < det[1] && det[1] < det[2] && miss[2] <= miss[1] && miss[1] <= miss[0],
              "PARAM SWEEP left: PARAMETER = sensitivity, clockwise opens on more hits");
    }
    /* level: every COLOR position x full PARAMETER either way stays within 12 dB, finite */
    int n = FS * 2, bad = 0; double lo = 99, hi = -99;
    gen_music(A, n);
    double dry = rms(A, FS / 2, n);
    static const int PK[NPK] = { CRUSH, SWEEP, SPACE, NOISEP, PITCHP, JET, GCOMP, FECHO, TREM, ZIP, CSWEEP, VOWEL };   /* the effects with a PARAMETER */
    for (int kk = 0; kk < NPK; kk++) {
        double klo = 99, khi = -99;
        for (int j = 0; j < NAMT; j++)
            for (int pp = 0; pp < 3; pp += 2) {
                int k = PK[kk];
                if ((k == SWEEP || k == GCOMP) && AMTS[j] < 0) continue;   /* the gates: tested separately */
                g_par = PS[pp];
                run_fixed(k, knob_for(AMTS[j]), A, B, n, 256);
                double d = db(rms(B, FS / 2, n) / dry);
                if (d < lo) lo = d;
                if (d > hi) hi = d;
                if (d < klo) klo = d;
                if (d > khi) khi = d;
                bad += count_bad(B, n, 8.0f);
            }
        printf("INFO PARAM %s full left / right over all COLOR positions: %.1f .. %+.1f dB of dry\n", FXN[PK[kk]], klo, khi);
    }
    g_par = 0;
    check(lo > -12.0 && hi < 12.0 && !bad, "PARAM every effect full left / right: level %.1f .. %+.1f dB of dry (within 12 dB), no bad samples", lo, hi);
    /* COLOR neutral: exact bypass whatever PARAMETER is */
    int same = 1;
    for (int kk = 0; kk < NPK; kk++) for (int pp = 0; pp < 3; pp += 2) {
        int k = PK[kk];
        g_par = PS[pp]; run_fixed(k, 0.5f, A, B, FS, 256);
        for (int i = 0; i < 2 * FS; i++) if (B[i] != A[i]) same = 0;
    }
    g_par = 0;
    check(same, "PARAM COLOR at centre: output == input with PARAMETER full left or right");
    /* PARAMETER turned while playing: no clicks beyond what the effect itself makes */
    fx_t f; fx_init(&f, CRUSH, FS, knob_for(0.5f));
    float mx = 0, prev = 0; gen_music(A, FS);
    for (int b = 0; b * 256 < FS; b++) {
        g_par = -1.0f + 2.0f * (float)b / (FS / 256); fx_set(&f, knob_for(0.5f));
        fx_run(&f, A + 2 * 256 * b, B + 2 * 256 * b, 256);
    }
    g_par = 0;
    for (int i = 1; i < FS; i++) { float d = fabsf(B[2 * i] - B[2 * i - 2]); if (d > mx) mx = d; prev = d; }
    (void)prev;
    check(count_bad(B, FS, 8.0f) == 0 && mx < 2.0f, "PARAM turned across its range while Crush plays: finite, max step %.3f", mx);
}

/* ------------------------- T9 Noise+ (d24, bank 2) ----------------------- */
/* Stock NOISE noise level per COLOR step at TRIM centre, dBFS RMS: a model of
 * rbp 1.08 SoundColorFxNoise (calcParameter, Whitenoise_Fil_Coef, execute),
 * worked out exactly (closed-loop filter energy x the noise power 1/3). */
static const struct { int step; float db; } NOISE_STOCK[] = {
    {  0, -29.97f}, { 20, -28.08f}, { 40, -26.57f}, { 60, -27.70f}, { 80, -30.30f},
    {100, -36.91f}, {110, -45.76f}, {140, -45.00f}, {150, -33.37f}, {170, -29.29f},
    {200, -29.16f}, {220, -31.27f}, {240, -36.42f}, {255, -40.97f} };
static float knob_step(int step) { return ((float)(step * 4) + 1.5f) / 1023.0f; }
static double noise_only(int step, float trim, int secs)
{
    int n = FS * secs;
    memset(A, 0, (size_t)n * 2 * sizeof(float));
    static fx_t f; fx_init(&f, NOISEP, FS, knob_step(step));
    cfx_noise_trim(&f.n, trim);
    for (int i = 0; i < n; i += 256) fx_run(&f, A + 2 * i, B + 2 * i, n - i < 256 ? n - i : 256);
    return db(rms(B, FS / 4, n));
}
static void t_noiseplus(void)
{
    double worst = 0; int ws = 0;
    printf("INFO NOISE+ noise dBFS at TRIM centre, step: ours / stock model:");
    for (int j = 0; j < (int)(sizeof NOISE_STOCK / sizeof *NOISE_STOCK); j++) {
        double d = noise_only(NOISE_STOCK[j].step, CFX_NOISE_TRIM0, 4);
        double e = fabs(d - NOISE_STOCK[j].db);
        printf(" %d:%.1f/%.1f", NOISE_STOCK[j].step, d, NOISE_STOCK[j].db);
        if (e > worst) { worst = e; ws = NOISE_STOCK[j].step; }
    }
    printf("\n");
    check(worst < 1.0, "NOISE+ PARAMETER centre: noise level per COLOR step = stock model within 1 dB (worst %.2f dB at step %d)", worst, ws);
    double near = noise_only(124, CFX_NOISE_TRIM0, 1), near2 = noise_only(132, CFX_NOISE_TRIM0, 1);
    check(near < -200 && near2 < -200, "NOISE+ no noise in stock's own dead zone (steps 124 / 132: %.0f / %.0f dBFS)", near, near2);
    double t1 = noise_only(40, 1.0f, 6) - noise_only(40, CFX_NOISE_TRIM0, 6);
    check(fabs(t1 - 8.79) < 0.3, "NOISE+ follows the channel TRIM as stock: TRIM full = %+.2f dB (stock curve +8.79)", t1);
    double pl, pr, p0 = noise_only(40, CFX_NOISE_TRIM0, 6);
    g_par = -1.0f; pl = noise_only(40, CFX_NOISE_TRIM0, 6) - p0;
    g_par = 1.0f;  pr = noise_only(40, CFX_NOISE_TRIM0, 6) - p0;
    g_par = 0;
    check(fabs(pl + 12.0) < 0.3 && fabs(pr - 12.0) < 0.3, "NOISE+ PARAMETER = noise volume: full left %+.2f dB, full right %+.2f dB (-12 / +12)", pl, pr);
    /* the dry signal passes untouched: (music run) - (silence run) == music */
    int n = FS * 2;
    gen_music(C, n);
    static fx_t f;
    fx_init(&f, NOISEP, FS, knob_step(60)); fx_run(&f, C, B, n);
    memset(A, 0, (size_t)n * 2 * sizeof(float));
    fx_init(&f, NOISEP, FS, knob_step(60)); fx_run(&f, A, A, n);
    float dm = 0; for (int i = 0; i < 2 * n; i++) { float d = fabsf(B[i] - A[i] - C[i]); if (d > dm) dm = d; }
    check(dm < 1e-6f, "NOISE+ dry signal untouched, noise only added (max diff %.2g)", dm);
}

/* ------------------------- T10 Pitch+ (d24, bank 2) ---------------------- */
/* frequency of the output: the strongest DFT bin (Goertzel) between want/1.5 and
 * want*1.5 over 0.5 .. 1.5 s, 5 Hz grid, then 0.25 Hz around the best */
static double goertzel(const float *x, int a, int b, double hz)
{
    double w = 2 * M_PI * hz / FS, c = 2 * cos(w), s1 = 0, s2 = 0;
    for (int i = a; i < b; i++) { double s0 = x[2 * i] + c * s1 - s2; s2 = s1; s1 = s0; }
    return s1 * s1 + s2 * s2 - c * s1 * s2;
}
static double out_hz(float amt, double hz, double want)
{
    int n = FS * 3 / 2;
    gen_sine(A, n, hz, 0.4f);
    run_fixed(PITCHP, knob_for(amt), A, B, n, 256);
    double best = 0, bp = -1;
    for (double f = want / 1.5; f < want * 1.5; f += 5) { double p = goertzel(B, FS / 2, n, f); if (p > bp) { bp = p; best = f; } }
    double c = best;
    for (double f = c - 5; f <= c + 5; f += 0.25) { double p = goertzel(B, FS / 2, n, f); if (p > bp) { bp = p; best = f; } }
    return best;
}
static void t_pitchplus(void)
{
    static const struct { float amt, par, semi; } PT[] = {
        { 1.0f, 0.0f, 12.0f }, { -1.0f, 0.0f, -12.0f }, { 0.5f, 0.0f, 6.0f }, { -0.5f, 0.0f, -6.0f },
        { 1.0f, -1.0f, 1.0f }, { -1.0f, -1.0f, -1.0f }, { 1.0f, 1.0f, 24.0f }, { -1.0f, 1.0f, -24.0f } };
    double worst = 0;
    printf("INFO PITCH+ 330 Hz in, COLOR/PARAMETER -> Hz (want):");
    for (int j = 0; j < (int)(sizeof PT / sizeof *PT); j++) {
        g_par = PT[j].par;
        double want = 330.0 * pow(2.0, PT[j].semi / 12.0), got = out_hz(PT[j].amt, 330.0, want);
        double e = fabs(1200.0 * log2(got / want));       /* cents */
        printf(" %+.1f/%+.0f->%.1f(%.1f)", PT[j].amt, PT[j].par, got, want);
        if (e > worst) worst = e;
    }
    g_par = 0;
    printf("\n");
    check(worst < 5.0, "PITCH+ pitch: +-12 semitones at full COLOR (PARAMETER centre = stock's ends), +-1 at PARAMETER left, +-24 at right (worst %.1f cents)", worst);
    /* level: a shifted sine keeps its level (the two windows sum to 1) */
    double lo = 99, hi = -99;
    for (int j = 0; j < 4; j++) {
        int n = FS * 2; gen_sine(A, n, 330.0, 0.4f);
        run_fixed(PITCHP, knob_for(PT[j].amt), A, B, n, 256);
        double d = db(rms(B, FS / 2, n) / rms(A, FS / 2, n));
        if (d < lo) lo = d;
        if (d > hi) hi = d;
    }
    check(lo > -1.0 && hi < 1.0, "PITCH+ shifted sine keeps its level (splices in phase): %.1f .. %+.1f dB", lo, hi);
    /* the reading tap stays inside its delay range: music, every position, PARAMETER -1 / 0 / +1 */
    {
        int n = FS * 2; float dmin = 1e9f, dmax = -1e9f; long splices = 0;
        gen_music(A, n);
        for (int pp = -1; pp <= 1; pp++)
            for (int j = 0; j < NAMT; j++) {
                g_par = (float)pp;
                static fx_t f; fx_init(&f, PITCHP, FS, knob_for(AMTS[j]));
                for (int i = 0; i < n; i += 64) {
                    int xf0 = f.q.xf;
                    fx_run(&f, A + 2 * i, B + 2 * i, 64);
                    if (f.q.xf > xf0 || (xf0 == 0 && f.q.xf)) splices++;
                    if (f.q.d < dmin) dmin = f.q.d;
                    if (f.q.d > dmax) dmax = f.q.d;
                }
            }
        g_par = 0;
        printf("INFO PITCH+ tap delay %.0f .. %.0f frames over all positions (%ld splices seen)\n", dmin, dmax, splices);
        check(dmin > 1.5f && dmax < (float)(cfx_pitch_frames(FS) - 3), "PITCH+ the tap never runs off its delay line (%.0f .. %.0f of %d frames)",
              dmin, dmax, cfx_pitch_frames(FS));
    }
    /* latency: a click comes out about half a window (20 ms) late at full right */
    int n = FS / 2;
    memset(A, 0, (size_t)n * 2 * sizeof(float));
    static fx_t f; fx_init(&f, PITCHP, FS, knob_for(1.0f));
    fx_run(&f, A, B, FS / 10);
    A[2 * (FS / 10)] = A[2 * (FS / 10) + 1] = 1.0f;
    fx_run(&f, A + 2 * (FS / 10), B + 2 * (FS / 10), n - FS / 10);
    double cen = 0, w = 0;
    for (int i = FS / 10; i < n; i++) { double e = (double)B[2 * i] * B[2 * i]; cen += e * (i - FS / 10); w += e; }
    double ms = w > 0 ? cen / w * 1000.0 / FS : -1;
    printf("INFO PITCH+ click energy centre %.1f ms after the click (full right)\n", ms);
    check(ms > 0 && ms < 36.0, "PITCH+ latency within the delay range (%.1f ms < 36)", ms);
}

/* ------------------------ T11 d24 step 4: Jet, Gate/Comp, Filter Echo ------------------------ */
/* frame of the largest |output| after an impulse at frame 0, searching from frame `from` */
static int peak_at(const float *x, int from, int to, float *val)
{
    int at = from; float m = -1;
    for (int i = from; i < to; i++) if (fabsf(x[2 * i]) > m) { m = fabsf(x[2 * i]); at = i; }
    if (val) *val = m;
    return at;
}
static void impulse_run(int kind, float amt, float par, int n)
{
    memset(A, 0, (size_t)n * 2 * sizeof(float));
    g_par = par;
    static fx_t f; fx_init(&f, kind, FS, knob_for(amt));
    fx_run(&f, A, B, FS / 10);                       /* let the knob and delay settle */
    A[2 * (FS / 10)] = A[2 * (FS / 10) + 1] = 0.5f;
    fx_run(&f, A + 2 * (FS / 10), B + 2 * (FS / 10), n - FS / 10);
    g_par = 0;
    memmove(B, B + 2 * (FS / 10), (size_t)(n - FS / 10) * 2 * sizeof(float));
}
static void t_jet(void)
{
    /* delay of the first echo: 11.3 ms full left, about 1 ms next to neutral, 0.25 ms full right */
    static const float JA[3] = { -1.0f, 0.03f, 1.0f };
    static const double WANT[3] = { 11.31, 1.0 * 0.95, 0.25 };   /* 0.03: 1 ms x 2^(-2 x 0.032) */
    double got[3]; int ok = 1;
    for (int j = 0; j < 3; j++) {
        impulse_run(JET, JA[j], -1.0f, FS / 2);
        got[j] = peak_at(B, 3, FS / 50, NULL) * 1000.0 / FS;
        if (fabs(got[j] - WANT[j]) > 0.06) ok = 0;
    }
    printf("INFO JET first echo after %.2f / %.2f / %.2f ms (COLOR -1 / +0.03 / +1)\n", got[0], got[1], got[2]);
    check(ok, "JET delay: 11.3 ms full left (notches low), ~1 ms next to neutral, 0.25 ms full right (high)");
    /* PARAMETER = resonance: second echo / first echo = feedback */
    static const float PS[3] = { -1.0f, 0.0f, 1.0f };
    double r[3];
    for (int j = 0; j < 3; j++) {
        impulse_run(JET, -1.0f, PS[j], FS / 2);
        int d = peak_at(B, 3, FS / 50, NULL);
        double e1 = 0, e2 = 0;                     /* sums: interpolation keeps them */
        for (int i = d - 3; i <= d + 3; i++) e1 += B[2 * i];
        for (int i = 2 * d - 4; i <= 2 * d + 4; i++) e2 += B[2 * i];
        r[j] = e2 / e1;
    }
    printf("INFO JET echo ratio (feedback) %.2f / %.2f / %.2f (p = -1 / 0 / +1)\n", r[0], r[1], r[2]);
    check(fabs(r[0] - 0.20) < 0.03 && fabs(r[1] - 0.55) < 0.03 && fabs(r[2] - 0.90) < 0.03,
          "JET PARAMETER = resonance: feedback 0.20 / 0.55 / 0.90");
    /* knob swept slowly across the left side: the jet glides, no steps */
    int n = FS * 3; gen_sine(A, n, 440.0, 0.4f);
    float dx = 0; for (int i = 1; i < n; i++) { float d = fabsf(A[2 * i] - A[2 * i - 2]); if (d > dx) dx = d; }
    static fx_t f; fx_init(&f, JET, FS, 0.5f);
    for (int i = 0; i < n; i += 128) {
        fx_set(&f, (float)(0.5 - 0.5 * i / (double)n));
        fx_run(&f, A + 2 * i, B + 2 * i, 128);
    }
    float dy = 0; for (int i = 1; i < n; i++) { float d = fabsf(B[2 * i] - B[2 * i - 2]); if (d > dy) dy = d; }
    check(dy < 2.0f * dx && count_bad(B, n, 4.0f) == 0, "JET knob swept centre -> full left: no steps (max step %.4f vs dry %.4f)", dy, dx);
}

/* compressor: loud (0.5) / quiet (0.05, -20 dB) halves of 500 ms each; returns the
 * loud - quiet level difference in the output and the loud part's change */
static void comp_measure(float amt, float par, double *spread, double *loud)
{
    int n = FS * 5;
    for (int i = 0; i < n; i++) {
        float a = ((i / (FS / 2)) & 1) ? 0.05f : 0.5f;
        float v = a * (float)sin(2 * M_PI * 300.0 * i / FS);
        A[2 * i] = A[2 * i + 1] = v;
    }
    g_par = par;
    run_fixed(GCOMP, knob_for(amt), A, B, n, 256);
    g_par = 0;
    double ls = 0, qs = 0;
    for (int c = 2; c < 10; c += 2) {                /* 500 ms halves; skip the first second, read the last 250 ms */
        int l0 = c * FS / 2 + FS / 4, q0 = (c + 1) * FS / 2 + FS / 4;
        ls += db(rms(B, l0, l0 + FS / 4)); qs += db(rms(B, q0, q0 + FS / 4));
    }
    *spread = (ls - qs) / 4; *loud = ls / 4 - db(rms(A, FS, FS + FS / 4) * 1.0);
}
/* d25: PARAMETER = attack at the compressor side. Punch = the peak in the first 5 ms
 * of each kick against the level 30-80 ms after it (dB), house pattern at 128 BPM over
 * bed 1, through full right: a slower attack lets the start of each hit through. */
static double comp_punch(float par, int dry)
{
    int n = FS * 6, hits[400], nh;
    g_seed = 777; drums(A, n, 128, HOUSE, hits, &nh); bed(A, n, 0.3f, 0.15f, 45.0);
    const float *y = A;
    if (!dry) { g_par = par; run_fixed(GCOMP, knob_for(1.0f), A, B, n, 256); g_par = 0; y = B; }
    double sum = 0; int m = 0;
    for (int h = 0; h < nh; h++) {
        int t = hits[h]; if (t < 2 * FS || t + FS / 10 >= n) continue;
        float pk = peak(y + 2 * t, FS / 200);
        sum += db(pk / rms(y, t + FS * 30 / 1000, t + FS * 80 / 1000)); m++;
    }
    return m ? sum / m : 0;
}
static void t_gcomp(void)
{
    double sp[3], ld[3];
    comp_measure(0.1f, 0.0f, &sp[0], &ld[0]);
    comp_measure(0.5f, 0.0f, &sp[1], &ld[1]);
    comp_measure(1.0f, 0.0f, &sp[2], &ld[2]);
    double sf, lf, sg, lg; comp_measure(1.0f, 1.0f, &sf, &lf); comp_measure(1.0f, -1.0f, &sg, &lg);
    printf("INFO GATE/COMP comp, loud-quiet spread (input 20 dB) / loud part change: +0.1 %.1f/%+.1f, +0.5 %.1f/%+.1f, full %.1f/%+.1f, full p+1 %.1f/%+.1f, full p-1 %.1f/%+.1f dB\n",
           sp[0], ld[0], sp[1], ld[1], sp[2], ld[2], sf, lf, sg, lg);
    check(sp[0] > sp[1] + 2 && sp[1] > sp[2] + 2 && sp[2] < 12.0, "GATE/COMP right: denser the further right (spread %.1f > %.1f > %.1f dB)", sp[0], sp[1], sp[2]);
    check(ld[2] > -1.5 && ld[2] < 1.5 && lf > -1.5 && lf < 1.5 && lg > -1.5 && lg < 1.5,
          "GATE/COMP right: loud parts within 1.5 dB (full %+.1f, full p+1 %+.1f, full p-1 %+.1f dB)", ld[2], lf, lg);
    double c0 = comp_punch(-1.0f, 0), c1 = comp_punch(0.0f, 0), c2 = comp_punch(1.0f, 0), cd = comp_punch(0, 1);
    printf("INFO GATE/COMP full right, kick start (0-5 ms peak) over its body (30-80 ms) on drums + bed: dry %.1f dB; PARAMETER -1 %.1f, 0 %.1f, +1 %.1f dB\n", cd, c0, c1, c2);
    check(c0 >= c1 - 0.2 && c1 > c2 + 3.0 && c0 > cd + 2.0, "GATE/COMP PARAMETER = attack at full COLOR: left keeps the kick's start (%.1f dB, centre %.1f, dry %.1f), right flattens it (%.1f dB, 3 dB or more)", c0, c1, cd, c2);
}

/* Filter Echo idle like Space: back within the grace the tail goes on, later a clean line */
static float fecho_back(double wait)
{
    static fx_t f; fx_init(&f, FECHO, FS, knob_for(-0.5f));
    int a = FS / 2, w = (int)(wait * FS), b = FS / 2;
    gen_music(A, a);
    fx_run(&f, A, B, a);
    memset(A, 0, (size_t)(w + b) * 2 * sizeof(float));
    fx_set(&f, 0.5f);
    for (int i = 0; i < w; i += 256) fx_run(&f, A + 2 * i, B, w - i < 256 ? w - i : 256);
    fx_set(&f, knob_for(-0.5f));
    fx_run(&f, A, B, b);
    return peak(B, b);
}
static void t_fecho(void)
{
    /* echo after half a beat: 234.4 ms at 128 BPM (default), 300 ms at 100 BPM */
    float e1, e2;
    impulse_run(FECHO, -0.4f, 0.0f, FS);
    int d = peak_at(B, FS / 20, FS / 2, &e1);
    static fx_t f; fx_init(&f, FECHO, FS, knob_for(-0.4f));
    cfx_fecho_bpm(&f.e, 100.0f);
    memset(A, 0, (size_t)FS * 2 * sizeof(float));
    fx_run(&f, A, B, FS / 10);
    A[2 * (FS / 10)] = A[2 * (FS / 10) + 1] = 0.5f;
    fx_run(&f, A + 2 * (FS / 10), B + 2 * (FS / 10), FS - FS / 10);
    int d2 = peak_at(B, FS / 10 + FS / 20, FS, &e2) - FS / 10;
    printf("INFO FILTER ECHO first repeat after %.1f ms (128 BPM), %.1f ms (100 BPM)\n", d * 1000.0 / FS, d2 * 1000.0 / FS);
    check(fabs(d * 1000.0 / FS - 234.4) < 2.0 && fabs(d2 * 1000.0 / FS - 300.0) < 2.0, "FILTER ECHO repeats after half a beat (128 and 100 BPM)");
    /* PARAMETER = feedback: energy of repeats 2-4 vs repeat 1 grows clockwise */
    static const float PS[3] = { -1.0f, 0.0f, 1.0f };
    double r[3];
    for (int j = 0; j < 3; j++) {
        impulse_run(FECHO, -0.4f, PS[j], FS * 2);
        int D = 10336;
        double r1 = rms(B, D - 400, D + 2000), r3 = rms(B, 3 * D - 400, 3 * D + 2000);
        r[j] = db(r3 / r1);
    }
    printf("INFO FILTER ECHO 3rd vs 1st repeat %.1f / %.1f / %.1f dB (p = -1 / 0 / +1)\n", r[0], r[1], r[2]);
    check(r[0] < r[1] - 6 && r[1] < r[2] - 6, "FILTER ECHO PARAMETER = feedback: longer echo clockwise");
    /* filters: left = low-pass (5 kHz cut, 100 Hz kept), right = high-pass (100 Hz cut, 5 kHz kept) */
    double lpl = tone_gain(FECHO, -0.8f, 100), lph = tone_gain(FECHO, -0.8f, 5000);
    double hpl = tone_gain(FECHO, 0.8f, 100), hph = tone_gain(FECHO, 0.8f, 5000);
    printf("INFO FILTER ECHO 100 Hz / 5 kHz: left -0.8 %.1f / %.1f dB, right +0.8 %.1f / %.1f dB\n", lpl, lph, hpl, hph);
    check(lph < lpl - 20 && hpl < hph - 20, "FILTER ECHO left = low-pass, right = high-pass");
    float in_grace = fecho_back(0.10), clear = fecho_back(0.60);
    printf("INFO FILTER ECHO back after neutral: 0.10 s %.2e, 0.60 s %.2e (peak)\n", in_grace, clear);
    check(in_grace > 1e-3f && clear < 1e-6f, "FILTER ECHO back within the grace time: tail goes on; later: clean line");
}
static void t_spacepar(void)
{
    double t[3]; static const float PS[3] = { -1.0f, 0.0f, 1.0f };
    for (int j = 0; j < 3; j++) {
        int n = FS * 3;
        gen_music(A, n);
        for (int i = FS; i < n; i++) A[2 * i] = A[2 * i + 1] = 0;
        g_par = PS[j];
        run_fixed(SPACE, knob_for(0.5f), A, B, n, 256);
        g_par = 0;
        t[j] = db(rms(B, FS * 3 / 2, FS * 2));
    }
    printf("INFO SPACE +0.50 tail 0.5-1.0 s after stop: %.1f / %.1f / %.1f dBFS (p = -1 / 0 / +1)\n", t[0], t[1], t[2]);
    check(t[0] < t[1] - 6 && t[1] < t[2] - 6, "SPACE PARAMETER = feedback: longer tail clockwise");
}


/* ------------------------- T12 bank 4 (d25) ------------------------------ */
/* period (ms) of the level envelope: 1 ms RMS, first autocorrelation peak past its first zero */
static double env_period(const float *y, int a, int b)
{
    int nw = (b - a) / (FS / 1000); static double e[20000]; double m = 0;
    for (int w = 0; w < nw; w++) { e[w] = rms(y, a + w * FS / 1000, a + (w + 1) * FS / 1000); m += e[w]; }
    m /= nw; for (int w = 0; w < nw; w++) e[w] -= m;
    double r0 = 0; for (int w = 0; w < nw; w++) r0 += e[w] * e[w];
    double cur; int dn = 0;
    for (int L = 1; L < nw / 2; L++) {
        cur = 0; for (int w = 0; w + L < nw; w++) cur += e[w] * e[w + L];
        cur *= (double)nw / (nw - L);
        if (cur < 0) dn = 1;                          /* past the first zero */
        else if (dn && cur > 0.5 * r0) {             /* rising again: find the top */
            int best = L; double bv = cur;
            for (int K = L + 1; K < nw / 2; K++) { double c = 0; for (int w = 0; w + K < nw; w++) c += e[w] * e[w + K]; c *= (double)nw / (nw - K); if (c >= bv) { bv = c; best = K; } else break; }
            return best;
        }
    }
    return 0;
}
/* frequency of a tone in y between frames a and b, from zero crossings */
static double zc_hz(const float *y, int a, int b)
{
    int first = -1, last = -1, cnt = 0;
    for (int i = a + 1; i < b; i++) if (y[2 * (i - 1)] < 0 && y[2 * i] >= 0) { if (first < 0) first = i; last = i; cnt++; }
    return cnt > 1 ? (double)FS * (cnt - 1) / (last - first) : 0;
}
static void t_bank4(void)
{
    int n = FS * 3;
    /* Tremolo: rate in beats at the deck BPM, depth */
    gen_sine(A, n, 1000.0, 0.5f);
    static const struct { float amt; double beats; } TR[4] = { { -1.0f, 0.125 }, { -0.1f, 1.0 }, { 1.0f, 0.0625 }, { 0.4f, 0.25 } };
    int ok = 1;
    for (int j = 0; j < 4; j++) {
        static cfx_trem t; cfx_trem_init(&t, FS, knob_for(TR[j].amt)); cfx_trem_bpm(&t, 128.0f); cfx_trem_param(&t, 0.0f, 1);
        cfx_trem_process(&t, A, B, n);
        double per = env_period(B, FS / 2, n), want = TR[j].beats * 60000.0 / 128.0;
        printf("INFO TREMOLO COLOR %+.2f at 128 BPM: period %.1f ms (%.4g beat = %.1f ms)\n", TR[j].amt, per, TR[j].beats, want);
        if (fabs(per - want) > 0.03 * want + 1.0) ok = 0;
    }
    check(ok, "TREMOLO rate = 1 .. 1/8 beat (left) and 1/2 .. 1/16 beat (right) at the deck BPM (within 3 %%)");
    double dep[3];
    for (int j = 0; j < 3; j++) {
        static cfx_trem t; cfx_trem_init(&t, FS, knob_for(1.0f)); cfx_trem_param(&t, (float)(j - 1), 1);
        cfx_trem_process(&t, A, B, n);
        double mn = 1e9, mx = 0; for (int w = FS / 2; w + FS / 1000 < n; w += FS / 1000) { double r = rms(B, w, w + FS / 1000); if (r < mn) mn = r; if (r > mx) mx = r; }
        dep[j] = db(mn / mx);
    }
    printf("INFO TREMOLO full right, chop floor vs peak: %.1f / %.1f / %.1f dB (PARAMETER -1 / 0 / +1)\n", dep[0], dep[1], dep[2]);
    check(dep[0] > dep[1] + 6 && dep[1] > dep[2] + 6 && dep[2] < -40, "TREMOLO PARAMETER = depth, full right chops to silence (%.1f dB)", dep[2]);
    /* Zip: the pitch falls (left) / rises (right) through each zip */
    gen_sine(A, n, 440.0, 0.5f);
    double f[2][2];
    for (int side = 0; side < 2; side++) {
        static cfx_zip z; cfx_zip_init(&z, FS, knob_for(side ? 1.0f : -1.0f), g_zipmem, (int)(sizeof g_zipmem / sizeof *g_zipmem));
        cfx_zip_bpm(&z, 120.0f); cfx_zip_param(&z, 0.0f, 1);
        cfx_zip_process(&z, A, B, n);
        int T = FS / 4, c0 = FS;                                /* 1/2 beat at 120 BPM; a cycle boundary at 1 s */
        f[side][0] = zc_hz(B, c0 + T * 15 / 100, c0 + T * 25 / 100);
        f[side][1] = zc_hz(B, c0 + T * 75 / 100, c0 + T * 85 / 100);
    }
    double wd0 = 440 * pow(2, -0.4), wd1 = 440 * pow(2, -1.6), wu0 = 440 * pow(2, 0.2), wu1 = 440 * pow(2, 0.8);
    printf("INFO ZIP full left: %.0f Hz at 20 %% of a zip, %.0f Hz at 80 %% (want %.0f / %.0f); full right %.0f / %.0f (want %.0f / %.0f)\n",
           f[0][0], f[0][1], wd0, wd1, f[1][0], f[1][1], wu0, wu1);
    check(fabs(f[0][0] / wd0 - 1) < 0.06 && fabs(f[0][1] / wd1 - 1) < 0.06 && fabs(f[1][0] / wu0 - 1) < 0.06 && fabs(f[1][1] / wu1 - 1) < 0.06,
          "ZIP pitch glides down 2 octaves (left) / up 1 octave (right) over each zip (within 6 %%)");
    /* Zip right after initialize(): the head never reads audio older than what was written */
    { static cfx_zip z; for (int i = 0; i < 65536; i++) g_zipmem[i] = 7.0f;
      cfx_zip_init(&z, FS, knob_for(1.0f), g_zipmem, (int)(sizeof g_zipmem / sizeof *g_zipmem));
      cfx_zip_process(&z, A, B, FS / 2);
      check(peak(B, FS / 2) <= 0.51f, "ZIP right just after initialize(): no stale memory read (peak %.2f)", peak(B, FS / 2)); }
    /* Classic Sweep: notch / band-pass */
    double nl = tone_gain(CSWEEP, -1.0f, 100), nk = tone_gain(CSWEEP, -1.0f, 1000), nm = tone_gain(CSWEEP, -0.5f, 8000 * pow(2, -6.321928 * 0.5 * (61.0 / 63.0) * 1.0));
    double bh = tone_gain(CSWEEP, 1.0f, 8000), bl = tone_gain(CSWEEP, 1.0f, 500);
    printf("INFO CLASSIC SWEEP full left: 100 Hz %.1f dB, 1 kHz %.1f dB; -0.5 at its notch %.1f dB; full right: 8 kHz %+.1f dB, 500 Hz %.1f dB\n", nl, nk, nm, bh, bl);
    check(nl < -30 && nk > -1.5 && nm < -20, "CLASSIC SWEEP left: notch sweeps down, 100 Hz cut at full (%.1f dB), the rest passes", nl);
    check(bh > 3 && bl < bh - 20, "CLASSIC SWEEP right: band-pass up to 8 kHz at full (8 kHz %+.1f, 500 Hz %.1f dB)", bh, bl);
    /* Vowel: "oo" left, "ee" right */
    double oo300 = tone_gain(VOWEL, -1.0f, 300), oo2290 = tone_gain(VOWEL, -1.0f, 2290), ee300 = tone_gain(VOWEL, 1.0f, 300), ee2290 = tone_gain(VOWEL, 1.0f, 2290);
    double ah730 = tone_gain(VOWEL, 0.34f, 730), ah2290 = tone_gain(VOWEL, 0.34f, 1500);
    printf("INFO VOWEL full left (oo): 300 Hz %+.1f, 2290 Hz %+.1f dB; full right (ee): 300 Hz %+.1f, 2290 Hz %+.1f dB; +0.34: 730 Hz %+.1f, 1.5 kHz %+.1f dB\n",
           oo300, oo2290, ee300, ee2290, ah730, ah2290);
    check(oo300 > oo2290 + 6 && ee2290 > ee300 - 3 && ee2290 > oo2290 + 4, "VOWEL left = oo (low formants), right = ee (high second formant)");
    double q[3]; for (int j = 0; j < 3; j++) { g_par = (float)(j - 1); q[j] = tone_gain(VOWEL, 1.0f, 2600) - tone_gain(VOWEL, 1.0f, 2290); } g_par = 0;
    printf("INFO VOWEL full right, 2.6 kHz vs the 2290 Hz formant: %.1f / %.1f / %.1f dB (PARAMETER -1 / 0 / +1)\n", q[0], q[1], q[2]);
    check(q[0] > q[1] + 2 && q[1] > q[2] + 2, "VOWEL PARAMETER = resonance: clockwise narrower formants");
}

int main(void)
{
    g_dirty = 1;
    A = malloc((size_t)MAXN * 2 * sizeof(float));
    B = malloc((size_t)MAXN * 2 * sizeof(float));
    C = malloc((size_t)MAXN * 2 * sizeof(float));
    g_gain = malloc((size_t)MAXN * sizeof(float));
    if (!A || !B || !C || !g_gain) return 2;
    t_math();
    t_centre();
    t_continuity();
    t_positions();
    t_nodropout();
    t_hitgate();
    t_blocks();
    t_robust();
    t_decay();
    t_spaceidle();
    t_param();
    t_noiseplus();
    t_pitchplus();
    t_jet();
    t_gcomp();
    t_fecho();
    t_spacepar();
    t_bank4();
    printf("RESULT %s (%d passed, %d failed)\n", g_fail ? "FAIL" : "ALL_PASS", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
