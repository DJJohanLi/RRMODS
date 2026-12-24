/* riser_test.c -- XDJ-RR Mods: unit tests for the mid isolator and the noise riser DSP
 * (src/mods/midiso/midiso_dsp.h, src/mods/riser/riser_dsp.h). Run by build.sh under qemu with
 * the library's CPU flags; also builds and runs on the host.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "../src/mods/midiso/midiso_dsp.h"
#include "../src/mods/riser/riser_dsp.h"

static int fails, checks;
#define CHECK(cond, ...) do { checks++; int ok_ = (cond); printf("%s ", ok_ ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); if (!ok_) fails++; } while (0)
#define FS 44100.0f
#define BLK 512

static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

/* gain in dB of the isolator at f (Hz) for a fixed g, engaged: sine through, RMS after settling */
static int g_v10;                                     /* 1: measure the v10 style (LR8, 2.5 kHz) */
static double iso_db(float g, double f)
{
    static float buf[2 * BLK];
    midiso_t x; midiso_init_ex(&x, FS, g_v10 ? MIDISO_V10_LO_HZ : MIDISO_LO_HZ, g_v10 ? MIDISO_V10_HI_HZ : MIDISO_HI_HZ, g_v10);
    midiso_set(&x, g); x.g = g; midiso_engage(&x, 1);  /* no ramp */
    double ei = 0, eo = 0; long t = 0;
    for (int b = 0; b < 200; b++) {
        for (int i = 0; i < BLK; i++, t++) { float s = 0.5f * (float)sin(2 * M_PI * f * t / FS); buf[2*i] = s; buf[2*i+1] = -s; }
        double bi = 0; for (int i = 0; i < BLK; i++) bi += (double)buf[2*i] * buf[2*i];
        midiso_process(&x, buf, BLK);
        if (b >= 100) { ei += bi; for (int i = 0; i < BLK; i++) eo += (double)buf[2*i] * buf[2*i]; }
    }
    return 10 * log10((eo + 1e-30) / ei);
}

static void test_midiso(void)
{
    /* knob map */
    CHECK(midiso_knob_gain(0.5f) == 1.0f && midiso_knob_gain(0.497f) == 1.0f && midiso_knob_gain(0.505f) == 1.0f,
          "I1 knob centre (dead zone) = exactly 1.0");
    CHECK(midiso_knob_gain(0.0f) == 0.0f, "I2 knob full left = 0 (kill)");
    { float g = midiso_knob_gain(1.0f); CHECK(fabsf(20 * log10f(g) - 12.0f) < 0.05f, "I3 teil3: knob full right = +12 dB (%.2f)", 20 * log10f(g)); }
    { float g = midiso_knob_gain_b(1.0f, MIDISO_V10_BOOST); CHECK(fabsf(20 * log10f(g) - 6.0f) < 0.05f, "I3b v10: knob full right = +6 dB (%.2f)", 20 * log10f(g)); }
    { int mono = 1; float last = -1; for (int i = 0; i <= 1000; i++) { float g = midiso_knob_gain(i / 1000.0f); if (g < last) mono = 0; last = g; }
      CHECK(mono, "I4 knob map rises monotonically"); }
    { float g = midiso_knob_gain(0.25f); CHECK(20 * log10f(g) < -10 && 20 * log10f(g) > -14, "I5 knob a quarter turn: about -12 dB (%.1f)", 20 * log10f(g)); }

    /* not engaged: bit-exact and costs nothing */
    {
        static float a[2 * BLK], b[2 * BLK];
        midiso_t x; midiso_init(&x, FS, MIDISO_LO_HZ, MIDISO_HI_HZ);
        for (int i = 0; i < 2 * BLK; i++) a[i] = b[i] = (float)sin(i * 0.37) * 0.7f;
        int ch = midiso_process(&x, a, BLK);
        CHECK(!ch && !memcmp(a, b, sizeof a) && x.idle, "I6 not engaged: block untouched, stage idle");
    }
    /* engaged at the centre: flat magnitude everywhere (the bands add up to an allpass) */
    { static const double F[7] = { 40, 120, 250, 1000, 3140, 8000, 15000 }; double mx = 0;
      for (int i = 0; i < 7; i++) { double d = fabs(iso_db(1.0f, F[i])); if (d > mx) mx = d; }
      CHECK(mx < 0.05, "I6b engaged at the centre: flat from 40 Hz to 15 kHz (max %.3f dB)", mx); }
    /* the point of an isolator: only the mids move. Lows and highs stay put at every setting */
    { static const float G[4] = { 0.0f, 0.25f, 2.0f, 3.98107f };   /* kill, -12, +6, +12 dB */
      double worst = 0;
      for (int i = 0; i < 4; i++) for (int j = 0; j < 2; j++) {
          double f = j ? 12000 : 60, d = fabs(iso_db(G[i], f)); if (d > worst) worst = d; }
      CHECK(worst < 0.5, "I6c mid kill / -12 / +6 / +12 dB: 60 Hz and 12 kHz stay within 0.5 dB (worst %.2f)", worst);
      double b150 = iso_db(3.98107f, 120), b8k = iso_db(3.98107f, 9000);
      printf("INFO teil3 +12 dB: 120 Hz %+.2f dB, 1 kHz %+.2f dB, 9 kHz %+.2f dB\n", b150, iso_db(3.98107f, 1000), b8k);
      CHECK(b150 < 2.0 && b8k < 1.5, "I6d +12 dB on the mids: 120 Hz %+.2f dB (the 24 dB/oct skirt an octave under 250 Hz), 9 kHz %+.2f dB", b150, b8k); }
    /* teil3: kill depth, band edges, boost (24 dB/oct at 250 Hz / 3.14 kHz) */
    double k1 = iso_db(0.0f, 1000), k700 = iso_db(0.0f, 700);
    printf("INFO teil3 kill: 250 Hz %.1f, 500 Hz %.1f, 700 Hz %.1f, 1 kHz %.1f, 2 kHz %.1f, 3.14 kHz %.1f dB\n",
           iso_db(0.0f, 250), iso_db(0.0f, 500), k700, k1, iso_db(0.0f, 2000), iso_db(0.0f, 3140));
    CHECK(k1 < -30 && k700 < -30, "I7 teil3 kill: 700 Hz %.1f dB, 1 kHz %.1f dB (< -30)", k700, k1);
    { double c1 = iso_db(0.0f, 250), c2 = iso_db(0.0f, 3140);
      CHECK(c1 > -7.5 && c1 < -1.5 && c2 > -7.5 && c2 < -1.5, "I8 teil3 kill at the crossovers: 250 Hz %.1f, 3.14 kHz %.1f dB", c1, c2); }
    { double b12 = iso_db(midiso_knob_gain(1.0f), 1000); CHECK(fabs(b12 - 12.0) < 0.8, "I10b teil3 full right: 1 kHz %+.2f dB (+12)", b12); }
    { double h = iso_db(midiso_knob_gain(0.25f), 1000); CHECK(h < -9 && h > -15, "I11 a quarter turn left: 1 kHz %+.2f dB (about -12)", h); }
    /* v10: the deeper LR8 kill and +6 dB */
    g_v10 = 1;
    { double v1 = iso_db(0.0f, 1000), v7 = iso_db(0.0f, 700), v9 = iso_db(midiso_knob_gain_b(1.0f, MIDISO_V10_BOOST), 1000);
      double l = fabs(iso_db(midiso_knob_gain_b(1.0f, MIDISO_V10_BOOST), 60)), hh = fabs(iso_db(midiso_knob_gain_b(1.0f, MIDISO_V10_BOOST), 12000));
      CHECK(v1 < -55 && v7 < -55 && fabs(v9 - 6.0) < 0.6 && l < 0.5 && hh < 0.5,
            "I8b v10: kill 1 kHz %.1f, 700 Hz %.1f dB (< -55); full right %+.2f dB, 60 Hz / 12 kHz within 0.5 dB", v1, v7, v9); }
    g_v10 = 0;

    /* ramp and cross-fade: a sudden kill reaches -30 dB within 60 ms; leaving fades back out */
    {
        static float buf[2 * BLK];
        midiso_t x; midiso_init(&x, FS, MIDISO_LO_HZ, MIDISO_HI_HZ); midiso_engage(&x, 1);
        long t = 0; double peak = 0; int at = -1;
        for (int b = 0; b < 40; b++) {
            if (b == 10) midiso_set(&x, 0.0f);
            for (int i = 0; i < BLK; i++, t++) { float s = 0.5f * (float)sin(2 * M_PI * 1000 * t / FS); buf[2*i] = buf[2*i+1] = s; }
            midiso_process(&x, buf, BLK);
            double e = 0; for (int i = 0; i < BLK; i++) { double v = fabs(buf[2*i]); if (v > peak) peak = v; e += v * v; }
            if (b > 10 && at < 0 && 10 * log10(e / BLK / 0.125) < -30) at = b - 10;
        }
        CHECK(peak <= 0.55 && at >= 0 && at * BLK * 1000 / FS < 60, "I12 sudden kill: no real overshoot (peak %.4f), -30 dB after %.0f ms", peak, at * BLK * 1000 / FS);
        midiso_set(&x, 1.0f); midiso_engage(&x, 0);
        for (int b = 0; b < 20; b++) { for (int i = 0; i < 2 * BLK; i++) buf[i] = 0.1f; midiso_process(&x, buf, BLK); }
        static float c[2 * BLK]; for (int i = 0; i < 2 * BLK; i++) buf[i] = c[i] = (float)sin(i * 0.2);
        midiso_process(&x, buf, BLK);
        CHECK(x.idle && !memcmp(buf, c, sizeof c), "I13 not engaged again: faded out, stage idle, bit-exact");
    }
    /* engaging on a running signal: no click (the step between frames stays small) */
    {
        static float buf[2 * BLK];
        midiso_t x; midiso_init(&x, FS, MIDISO_LO_HZ, MIDISO_HI_HZ);
        long t = 0; double maxstep = 0, maxstep0 = 0; float last = 0;
        for (int b = 0; b < 30; b++) {
            if (b == 10) midiso_engage(&x, 1);
            if (b == 20) midiso_engage(&x, 0);
            for (int i = 0; i < BLK; i++, t++) { float s = 0.4f * (float)sin(2 * M_PI * 3000 * t / FS) + 0.4f * (float)sin(2 * M_PI * 80 * t / FS); buf[2*i] = buf[2*i+1] = s; }
            if (b < 10) for (int i = 0; i < BLK; i++) { double st = fabs(buf[2*i] - last); if (st > maxstep0) maxstep0 = st; last = buf[2*i]; }
            midiso_process(&x, buf, BLK);
            if (b >= 10) for (int i = 0; i < BLK; i++) { double st = fabs(buf[2*i] - last); if (st > maxstep) maxstep = st; last = buf[2*i]; }
        }
        CHECK(maxstep < maxstep0 * 1.3, "I13b engage / leave on a running signal: no click (largest step %.3f, signal's own %.3f)", maxstep, maxstep0);
    }
    /* odd input: NaN and huge values stay finite */
    {
        static float buf[2 * BLK];
        midiso_t x; midiso_init(&x, FS, MIDISO_LO_HZ, MIDISO_HI_HZ); midiso_set(&x, 0.0f); midiso_engage(&x, 1);
        for (int i = 0; i < 2 * BLK; i++) buf[i] = (i == 7) ? NAN : (i % 50 == 0 ? 1e20f : 0.1f);
        midiso_process(&x, buf, BLK); midiso_process(&x, buf, BLK);
        int fin = 1; for (int i = 0; i < 2 * BLK; i++) if (!(buf[i] == buf[i]) || buf[i] > 1e30f || buf[i] < -1e30f) fin = 0;
        CHECK(fin, "I14 NaN / huge input: output finite");
    }
    /* cost: 2 decks, 1 s of audio */
    {
        static float buf[2][2 * BLK];
        midiso_t x[2]; for (int d = 0; d < 2; d++) { midiso_init(&x[d], FS, MIDISO_LO_HZ, MIDISO_HI_HZ); midiso_set(&x[d], 0.3f); midiso_engage(&x[d], 1); }
        double t0 = now_s();
        for (int b = 0; b < (int)(FS / BLK); b++) for (int d = 0; d < 2; d++) { for (int i = 0; i < 2 * BLK; i++) buf[d][i] = 0.01f * (i & 7); midiso_process(&x[d], buf[d], BLK); }
        double dt = now_s() - t0;
        printf("INFO midiso cost: %.1f ms per second of audio, 2 decks, active (this CPU)\n", dt * 1000);
    }
}

static float g_mem[60000];
static void test_riser(void)
{
    static float buf[2 * BLK];
    CHECK(riser_floats(48000.0f) <= (int)(sizeof g_mem / sizeof *g_mem), "R0 hall memory fits up to 48 kHz (%d floats)", riser_floats(48000.0f));
    CHECK(riser_amount(0.0f) == 0 && riser_amount(0.03f) == 0 && riser_amount(1.0f) == 1.0f && riser_amount(0.5f) > 0.45f, "R1 knob map: dead zone at the bottom, full = 1");
    riser_t x; riser_init(&x, FS, -6.0f, g_mem, sizeof g_mem / sizeof *g_mem);
    CHECK(x.ok, "R2 init ok");
    /* idle: untouched */
    for (int i = 0; i < 2 * BLK; i++) buf[i] = 0.25f;
    int ch = riser_process(&x, buf, BLK);
    int same = 1; for (int i = 0; i < 2 * BLK; i++) if (buf[i] != 0.25f) same = 0;
    CHECK(!ch && same && !x.active, "R3 knob at 0: music untouched, riser idle");

    /* full: level, ceiling, spectrum (no lows), stereo */
    riser_set(&x, 1.0f);
    double e = 0, pk = 0, el = 0, eh = 0, lr = 0; long cnt = 0;
    cfx_bq lo; cfx_bq_set(&lo, 0, 150.0f, 0.707f, FS); cfx_bq_clear(&lo);
    cfx_bq hi; cfx_bq_set(&hi, 1, 6000.0f, 0.707f, FS); cfx_bq_clear(&hi);
    for (int b = 0; b < 400; b++) {                     /* 4.6 s */
        memset(buf, 0, sizeof buf);
        riser_process(&x, buf, BLK);
        if (b < 200) continue;
        for (int i = 0; i < BLK; i++) {
            double l = buf[2*i], r = buf[2*i+1];
            e += l * l; lr += l * r; cnt++;
            if (fabs(l) > pk) pk = fabs(l);
            float a = cfx_bq_l(&lo, (float)l), h = cfx_bq_l(&hi, (float)l);
            el += (double)a * a; eh += (double)h * h;
        }
    }
    double rms = 10 * log10(e / cnt), ceil = -6.0;
    printf("INFO riser full: RMS %.1f dBFS, peak %.1f dBFS, below 150 Hz %.1f dB, above 6 kHz %.1f dB, L/R correlation %.2f\n",
           rms, 20 * log10(pk), 10 * log10(el / e), 10 * log10(eh / e), lr / e);
    CHECK(20 * log10(pk) <= ceil + 0.01, "R4 full: peak %.2f dBFS within the ceiling (%.0f)", 20 * log10(pk), ceil);
    CHECK(rms > ceil - 16 && rms < ceil - 4, "R5 full: RMS %.1f dBFS, 4..16 dB under the ceiling", rms);
    CHECK(10 * log10(el / e) < -40, "R6 full: almost nothing below 150 Hz (%.1f dB)", 10 * log10(el / e));
    CHECK(10 * log10(eh / e) > -8, "R7 full: bright (above 6 kHz %.1f dB of the total)", 10 * log10(eh / e));
    CHECK(fabs(lr / e) < 0.5, "R8 full: wide stereo (L/R correlation %.2f)", lr / e);

    /* half: quieter and darker than full */
    { riser_t y; static float m2[60000]; riser_init(&y, FS, -6.0f, m2, 60000); riser_set(&y, 0.5f);
      double e2 = 0, eh2 = 0; cfx_bq h2; cfx_bq_set(&h2, 1, 6000.0f, 0.707f, FS); cfx_bq_clear(&h2);
      for (int b = 0; b < 300; b++) { memset(buf, 0, sizeof buf); riser_process(&y, buf, BLK); if (b < 150) continue;
        for (int i = 0; i < BLK; i++) { double l = buf[2*i]; e2 += l * l; float h = cfx_bq_l(&h2, (float)l); eh2 += (double)h * h; } }
      double r2 = 10 * log10(e2 / (150.0 * BLK));
      CHECK(r2 < rms - 4, "R9 half: RMS %.1f dBFS, quieter than full (%.1f)", r2, rms);
      CHECK(fabs(10 * log10(eh2 / e2) - 10 * log10(eh / e)) < 0.5, "R10 half: the same colour as full, only quieter (above 6 kHz %.1f vs %.1f dB)", 10 * log10(eh2 / e2), 10 * log10(eh / e));
      CHECK(r2 < rms - 10 && r2 > rms - 14, "R10b half: about -12 dB (%.1f dB under full)", rms - r2); }

    /* release: the noise stops, the hall rings out, then idle */
    riser_set(&x, 0.0f);
    double first = -1, at60 = -1; int idle_at = -1;
    for (int b = 0; b < 1200; b++) {                    /* up to 14 s */
        memset(buf, 0, sizeof buf);
        riser_process(&x, buf, BLK);
        double eb = 0; for (int i = 0; i < 2 * BLK; i++) eb += (double)buf[i] * buf[i];
        double db = 10 * log10(eb / (2 * BLK) + 1e-30);
        if (b == 8) first = db;                          /* 93 ms after */
        if (at60 < 0 && first > -200 && db < first - 60) at60 = b * BLK / FS;
        if (!x.active) { idle_at = b; break; }
    }
    printf("INFO riser release: %.1f dBFS 93 ms after, -60 dB after %.2f s, idle after %.2f s\n", first, at60, idle_at * BLK / FS);
    CHECK(first > rms - 20, "R11 release: the hall still sounds 93 ms after (%.1f dBFS)", first);
    CHECK(at60 > 1.2 && at60 < 10.0, "R12 release: the full hall falls 60 dB in %.2f s (1.2..10 s)", at60);
    { riser_t y; static float m5[60000]; riser_init_fc(&y, FS, -6.0f, 8000.0f, m5, 60000); riser_set(&y, 1.0f);
      double e5 = 0, eh5 = 0; cfx_bq h5; cfx_bq_set(&h5, 1, 6000.0f, 0.707f, FS); cfx_bq_clear(&h5);
      for (int b = 0; b < 300; b++) { memset(buf, 0, sizeof buf); riser_process(&y, buf, BLK); if (b < 150) continue;
        for (int i = 0; i < BLK; i++) { double l = buf[2*i]; e5 += l * l; float h = cfx_bq_l(&h5, (float)l); eh5 += (double)h * h; } }
      CHECK(10 * log10(eh5 / e5) > 10 * log10(eh / e) + 1, "R12b riser_hz 8000: a thinner, brighter wash than the default (above 6 kHz %.1f vs %.1f dB)", 10 * log10(eh5 / e5), 10 * log10(eh / e)); }
    CHECK(idle_at > 0, "R13 release: riser idle again after %.2f s", idle_at * BLK / FS);
    for (int i = 0; i < 2 * BLK; i++) buf[i] = 0.25f;
    ch = riser_process(&x, buf, BLK);
    same = 1; for (int i = 0; i < 2 * BLK; i++) if (buf[i] != 0.25f) same = 0;
    CHECK(!ch && same, "R14 idle: music untouched again");

    /* loud music under a full riser: never past full scale */
    { riser_t y; static float m3[60000]; riser_init(&y, FS, -3.0f, m3, 60000); riser_set(&y, 1.0f);
      double mx = 0;
      for (int b = 0; b < 300; b++) { for (int i = 0; i < BLK; i++) { float s = 0.98f * (float)sin(i * 0.05); buf[2*i] = s; buf[2*i+1] = -s; }
        riser_process(&y, buf, BLK); for (int i = 0; i < 2 * BLK; i++) if (fabs(buf[i]) > mx) mx = fabs(buf[i]); }
      CHECK(mx <= 1.0, "R15 loud music + full riser at -3 dB: sum never past full scale (max %.4f, %u samples softened)", mx, y.clipped); }

    /* cost */
    { riser_t y; static float m4[60000]; riser_init(&y, FS, -6.0f, m4, 60000); riser_set(&y, 1.0f);
      double t0 = now_s();
      for (int b = 0; b < (int)(FS / BLK); b++) { memset(buf, 0, sizeof buf); riser_process(&y, buf, BLK); }
      printf("INFO riser cost: %.1f ms per second of audio, full (this CPU)\n", (now_s() - t0) * 1000); }
}

int main(void)
{
    test_midiso();
    test_riser();
    printf("\nRESULT %s (%d checks, %d failures)\n", fails ? "FAIL" : "ALL_PASS", checks, fails);
    return fails ? 1 : 0;
}
