/* eq600.c -- XDJ-RR Mods: DJM-600 style boost tables for the stock channel EQ (d40).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * See eq600.h. The stock EQ's boost rows are each close to one RBJ shape per band with a gain
 * that rises with the step (within 0.4 dB between steps, CALC 2026-12-01). A new row keeps the
 * band's shape and gets scale x the stock row's own gain at the reference frequency, so the knob
 * keeps Pioneer's taper and full right gives 2 x +6.0 = +12.0 dB. No libm: small double helpers.
 */
#include <stdio.h>
#include <stdint.h>
#include "eq600.h"

enum { K_HISHELF = 0, K_PEAK = 1, K_LOSHELF = 2 };
const eq600_shape EQ600_SHAPE[3] = {
    { K_HISHELF, 2587.03, 0.4997,  20000.0 },     /* HI: reference 20 kHz (the shelf's top) */
    { K_PEAK,    1000.0,  0.15578, 1000.0  },     /* MID: the centre                         */
    { K_LOSHELF, 210.22,  0.66606, 20.0    },     /* LOW: reference 20 Hz                    */
};

/* ------------------------------ small math ---------------------------------- */
static const double PI = 3.14159265358979323846, LN2 = 0.69314718055994530942, LN10 = 2.30258509299404568402;
static double fabs_d(double x) { return x < 0 ? -x : x; }
static double sin_d(double x)                     /* any x */
{
    while (x > PI) x -= 2 * PI;
    while (x < -PI) x += 2 * PI;
    double x2 = x * x, t = x, s = x;
    for (int k = 1; k < 14; k++) { t *= -x2 / ((2 * k) * (2 * k + 1)); s += t; }
    return s;
}
static double cos_d(double x) { return sin_d(x + PI / 2); }
static double exp_d(double x)
{
    if (x < -700) return 0;
    if (x > 700) x = 700;
    int k = (int)(x / LN2); if (k * LN2 > x) k--;
    double r = x - k * LN2, t = 1, s = 1;          /* 0 <= r < ln2 */
    for (int i = 1; i < 25; i++) { t *= r / i; s += t; }
    union { double d; uint64_t u; } v = { s };
    v.u += (uint64_t)(int64_t)k << 52;
    return v.d;
}
static double ln_d(double x)                      /* x > 0 */
{
    if (!(x > 0)) return -1e300;
    union { double d; uint64_t u; } v = { x };
    int e = (int)((v.u >> 52) & 0x7ff) - 1023;
    v.u = (v.u & 0x000fffffffffffffull) | 0x3ff0000000000000ull;   /* m in [1, 2) */
    double m = v.d, z = (m - 1) / (m + 1), z2 = z * z, t = z, s = 0;
    for (int k = 1; k < 60; k += 2) { s += t / k; t *= z2; }
    return 2 * s + e * LN2;
}
static double sqrt_d(double x)
{
    if (x <= 0) return 0;
    double y = x > 1 ? x : 1;
    for (int i = 0; i < 60; i++) y = 0.5 * (y + x / y);
    return y;
}
static int finite_f(float f) { return f == f && f < 3.0e38f && f > -3.0e38f; }

/* ------------------------------- rows ---------------------------------------- */
void eq600_row(int band, double db, float out[5])
{
    const eq600_shape *s = &EQ600_SHAPE[band];
    double A = exp_d(db * LN10 / 40.0), w = 2 * PI * s->f0 / EQ600_FS, c = cos_d(w), sn = sin_d(w);
    double al = sn / (2 * s->q), b0, b1, b2, a0, a1, a2;
    if (s->kind == K_PEAK) {
        b0 = 1 + al * A; b1 = -2 * c; b2 = 1 - al * A; a0 = 1 + al / A; a1 = -2 * c; a2 = 1 - al / A;
    } else {
        double sq = 2 * sqrt_d(A) * al;
        if (s->kind == K_LOSHELF) {
            b0 = A * ((A + 1) - (A - 1) * c + sq); b1 = 2 * A * ((A - 1) - (A + 1) * c); b2 = A * ((A + 1) - (A - 1) * c - sq);
            a0 = (A + 1) + (A - 1) * c + sq; a1 = -2 * ((A - 1) + (A + 1) * c); a2 = (A + 1) + (A - 1) * c - sq;
        } else {
            b0 = A * ((A + 1) + (A - 1) * c + sq); b1 = -2 * A * ((A - 1) + (A + 1) * c); b2 = A * ((A + 1) + (A - 1) * c - sq);
            a0 = (A + 1) - (A - 1) * c + sq; a1 = 2 * ((A - 1) - (A + 1) * c); a2 = (A + 1) - (A - 1) * c - sq;
        }
    }
    out[0] = (float)(b0 / a0); out[1] = (float)(b1 / a0); out[2] = (float)(b2 / a0);
    out[3] = (float)(a1 / a0); out[4] = (float)(a2 / a0);
}

double eq600_gain_db(const float r[5], double f)
{
    double w = 2 * PI * f / EQ600_FS, c1 = cos_d(w), s1 = sin_d(w), c2 = cos_d(2 * w), s2 = sin_d(2 * w);
    /* H(z) at z^-1 = e^-jw: (b0 + b1 z^-1 + b2 z^-2) / (1 + a1 z^-1 + a2 z^-2) */
    double nr = r[0] + r[1] * c1 + r[2] * c2, ni = -(r[1] * s1 + r[2] * s2);
    double dr = 1 + r[3] * c1 + r[4] * c2, di = -(r[3] * s1 + r[4] * s2);
    double num = nr * nr + ni * ni, den = dr * dr + di * di;
    if (!(den > 0) || !(num > 0)) return -300;
    return 10.0 * ln_d(num / den) / LN10;
}

double eq600_pole(const float r[5])
{
    double a1 = r[3], a2 = r[4], d = a1 * a1 - 4 * a2;
    if (d >= 0) {                                  /* two real poles */
        double s = sqrt_d(d), p1 = fabs_d((-a1 + s) / 2), p2 = fabs_d((-a1 - s) / 2);
        return p1 > p2 ? p1 : p2;
    }
    return sqrt_d(a2);                             /* complex pair: |p|^2 = a2 */
}

/* ------------------------------- build --------------------------------------- */
#define WHY(...) do { if (why && n) snprintf(why, n, __VA_ARGS__); return -1; } while (0)
static const double CHECK_F[5] = { 50.0, 300.0, 1000.0, 4000.0, 15000.0 };

int eq600_build(int band, const float *stock, float *out, double scale, char *why, size_t n)
{
    if (band < 0 || band > 2 || !stock || !out) WHY("bad arguments");
    if (!(scale >= 1.0 && scale <= 3.0)) WHY("scale %.2f outside 1..3", scale);
    const eq600_shape *s = &EQ600_SHAPE[band];
    /* the stock table is what we think: finite, row 128 flat, row 255 = the shape */
    for (int i = 0; i < EQ600_ROWS * 5; i++) if (!finite_f(stock[i])) WHY("stock row %d not finite", i / 5);
    double g255 = eq600_gain_db(stock + 255 * 5, s->fref);
    if (!(g255 > 5.0 && g255 < 7.0)) WHY("stock row 255 gain %.2f dB at %.0f Hz, expected about +6", g255, s->fref);
    float ref[5];
    eq600_row(band, g255, ref);
    for (int k = 0; k < 5; k++) {
        double g = eq600_gain_db(stock + 128 * 5, CHECK_F[k]);
        if (fabs_d(g) > 0.02) WHY("stock row 128 not flat (%.3f dB at %.0f Hz)", g, CHECK_F[k]);
        double d = eq600_gain_db(ref, CHECK_F[k]) - eq600_gain_db(stock + 255 * 5, CHECK_F[k]);
        if (fabs_d(d) > 0.1) WHY("stock row 255 is not the expected shape (%.2f dB off at %.0f Hz)", d, CHECK_F[k]);
    }
    /* copy, then redraw the boost rows */
    for (int i = 0; i < EQ600_ROWS * 5; i++) out[i] = stock[i];
    double last = -1e9;
    for (int r = EQ600_FIRST; r < EQ600_ROWS; r++) {
        double g = eq600_gain_db(stock + r * 5, s->fref);
        if (g < 0) g = 0;                          /* the boost side never cuts */
        eq600_row(band, g * scale, out + r * 5);
        double ng = eq600_gain_db(out + r * 5, s->fref);
        for (int k = 0; k < 5; k++) if (!finite_f(out[r * 5 + k])) WHY("row %d not finite", r);
        if (!(eq600_pole(out + r * 5) < 0.9999)) WHY("row %d pole radius %.5f", r, eq600_pole(out + r * 5));
        if (ng < last - 0.01) WHY("row %d gain %.3f dB below row %d (%.3f)", r, ng, r - 1, last);
        last = ng;
    }
    return 0;
}

/* ------------------------------ d41: ISOLATOR gain table ------------------------------ */
double iso600_db(float g) { return g > 0 ? 20.0 * ln_d((double)g) / LN10 : -200.0; }

int iso600_build(const float *stock, float *out, char *why, size_t n)
{
    if (!stock || !out) { snprintf(why, n, "no table"); return -1; }
    if (stock[0] != 0.0f) { snprintf(why, n, "stock step 0 is %g, not 0 (kill)", (double)stock[0]); return -1; }
    for (int i = ISO600_UNITY_FIRST; i <= ISO600_UNITY_LAST; i++)
        if (stock[i] != 1.0f) { snprintf(why, n, "stock step %d is %.7g, not 1.0", i, (double)stock[i]); return -1; }
    for (int i = 0; i < ISO600_ROWS; i++) {
        if (!finite_f(stock[i]) || stock[i] < 0) { snprintf(why, n, "stock step %d not a gain (%g)", i, (double)stock[i]); return -1; }
        if (i && stock[i] < stock[i - 1]) { snprintf(why, n, "stock step %d lower than step %d", i, i - 1); return -1; }
    }
    double top = iso600_db(stock[ISO600_ROWS - 1]);
    if (fabs_d(top - 6.0) > 0.05) { snprintf(why, n, "stock top %+.2f dB, not +6.0", top); return -1; }
    for (int i = 0; i < ISO600_ROWS; i++) out[i] = i <= ISO600_UNITY_LAST ? stock[i] : stock[i] * stock[i];
    for (int i = 1; i < ISO600_ROWS; i++)
        if (!finite_f(out[i]) || out[i] < out[i - 1]) { snprintf(why, n, "new step %d not rising", i); return -1; }
    top = iso600_db(out[ISO600_ROWS - 1]);
    if (fabs_d(top - 12.0) > 0.1) { snprintf(why, n, "new top %+.2f dB, not +12.0", top); return -1; }
    return 0;
}
