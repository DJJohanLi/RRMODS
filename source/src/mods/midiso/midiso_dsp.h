/* midiso_dsp.h -- XDJ-RR Mods: the mid isolator DSP (pure math; used by src/mods/midiso and the bench).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * A true 3-band isolator for one deck (a 3-way Linkwitz-Riley crossover, as in analog
 * isolators), run after the stock channel EQ:
 *
 *     low  = LP_lo(x)                       split at f_lo
 *     rest = HP_lo(x)
 *     mid  = LP_hi(rest),  high = HP_hi(rest)   split the rest at f_hi
 *     low' = AP_hi(low) = LP_hi(low) + HP_hi(low)   (the low band gets the same phase as mid + high)
 *     y    = low' + g * mid + high
 *
 * The three bands add up to an allpass: at g = 1 the magnitude is flat (the phase turns, like
 * any analog isolator's). Only the mid band follows the knob: a boost or cut leaves the lows and
 * highs where they are. (Our first version took mid = x - low - high; that remainder carried the
 * phase error of the low and high filters, so a +12 dB mid boost also raised 150 Hz and 5 kHz by
 * about +14 dB: it only got louder. Fixed here.)
 *
 * Engaged / not engaged: while the knob is not live (AUX not OFF, or not yet picked up) the
 * stage is skipped and the block is untouched, bit for bit. Engaging and leaving cross-fade over
 * 20 ms between the untouched and the isolated sound, so the phase turn never clicks.
 *
 * Two styles (midiso_style), each after a published spec:
 *   teil3  TEILE TEIL3 B& (analog master isolator): crossovers 250 Hz and 3.14 kHz, 4-pole
 *          filters = 24 dB/oct (LR4: two 2nd-order Butterworth), +12 dB boost, full cut.
 *          The default.
 *   v10    Pioneer DJM-V10 isolator range, -inf to +6 dB (modest boost, like its EQ). Its crossovers
 *          and slopes are not published: low edge 200 Hz (the V10 bass band); 2.5 kHz and LR8 (48 dB/oct, a deeper kill)
 *          are our choice, not Pioneer's.
 * g follows its target per sample with a 10 ms ramp: fast enough to cut on the beat, no zipper
 * noise on a sweep.
 *
 * Knob (the AUX knob, 0..1) -> g: the stock dead zone in the centre (cfx_knob_amount: steps
 * 126..129 of 256) is exactly 1.0; left: g = (1 + a)^2, -12 dB half way to the left and a true
 * 0 at full left; right: up to the style's boost at full right, linear in dB.
 *
 * Stereo, interleaved L R; audio thread safe (no allocation, no locks, no libm).
 */
#ifndef RRM_MIDISO_DSP_H
#define RRM_MIDISO_DSP_H
#include <stdint.h>
#include <string.h>
#include "../colorfx/cfx_dsp.h"

#define MIDISO_LO_HZ     250.0f     /* teil3 (default): 250 Hz / 3.14 kHz, LR4, +12 dB */
#define MIDISO_HI_HZ     3140.0f
#define MIDISO_V10_HI_HZ 2500.0f    /* v10: 200 Hz / 2.5 kHz, LR8, +6 dB               */
#define MIDISO_V10_LO_HZ 200.0f     /* v10 low edge = the V10's documented 200 Hz bass band; high + slope ours */
#define MIDISO_RAMP_MS   10.0f
#define MIDISO_XFADE_MS  20.0f
#define MIDISO_BOOST_DB  12.0f     /* teil3 */
#define MIDISO_V10_BOOST 6.0f
#define MIDISO_QB2       0.70710678f /* LR4 = 2nd-order Butterworth (Q 0.7071) twice              */
#define MIDISO_Q1        0.54119610f /* LR8 = 4th-order Butterworth (biquads Q 0.5412 and 1.3066) */
#define MIDISO_Q2        1.30656296f /*       twice                                              */

typedef struct {
    float fs, flo, fhi;
    cfx_bq lpl[4], hpl[4];        /* split at f_lo                     */
    cfx_bq lpm[4], hpm[4];        /* split the rest at f_hi            */
    cfx_bq apl[4], aph[4];        /* the low band's allpass at f_hi    */
    int nbq;                      /* biquads per filter: 2 (LR4) or 4 (LR8) */
    float g, gt, k;               /* mid gain: current, target, ramp coefficient per frame */
    float mix, kx;                /* 0 = untouched .. 1 = isolated; cross-fade step per frame */
    int eng;                      /* 1: engaged (the knob is live) */
    int idle;                     /* 1: not engaged and faded out: the stage is skipped */
} midiso_t;

static inline float midiso_knob_gain_b(float v, float boost_db)
{
    float a = cfx_knob_amount(v);                        /* -1 .. 0 (dead zone) .. +1 */
    if (a < 0.0f) { float t = 1.0f + a; return t * t; }  /* full left: exactly 0 = kill */
    if (a > 0.0f) return cfx_exp2(a * boost_db / 6.0205999f);
    return 1.0f;
}
static inline float midiso_knob_gain(float v) { return midiso_knob_gain_b(v, MIDISO_BOOST_DB); }

static inline void midiso_clear(midiso_t *x)
{
    for (int k = 0; k < 4; k++) {
        cfx_bq_clear(&x->lpl[k]); cfx_bq_clear(&x->hpl[k]); cfx_bq_clear(&x->lpm[k]);
        cfx_bq_clear(&x->hpm[k]); cfx_bq_clear(&x->apl[k]); cfx_bq_clear(&x->aph[k]);
    }
}
/* lr8 = 0: LR4 (24 dB/oct), 1: LR8 (48 dB/oct) */
static inline void midiso_init_ex(midiso_t *x, float fs, float flo, float fhi, int lr8)
{
    memset(x, 0, sizeof *x);
    flo = cfx_clamp(flo, 40.0f, 2000.0f);
    fhi = cfx_clamp(fhi, 500.0f, 16000.0f);
    if (fhi < flo * 2.0f) fhi = flo * 2.0f;              /* keep a mid band at least an octave wide */
    x->fs = fs; x->flo = flo; x->fhi = fhi;
    x->nbq = lr8 ? 4 : 2;
    for (int i = 0; i < x->nbq; i++) {
        float q = lr8 ? ((i & 1) ? MIDISO_Q2 : MIDISO_Q1) : MIDISO_QB2;
        cfx_bq_set(&x->lpl[i], 0, flo, q, fs); cfx_bq_set(&x->hpl[i], 1, flo, q, fs);
        cfx_bq_set(&x->lpm[i], 0, fhi, q, fs); cfx_bq_set(&x->hpm[i], 1, fhi, q, fs);
        cfx_bq_coefs(&x->apl[i], &x->lpm[i]); cfx_bq_coefs(&x->aph[i], &x->hpm[i]);
    }
    midiso_clear(x);
    x->g = x->gt = 1.0f;
    x->k = 1.0f - cfx_exp(-1.0f / (MIDISO_RAMP_MS * 0.001f * fs));
    x->kx = 1.0f / (MIDISO_XFADE_MS * 0.001f * fs);
    x->idle = 1;
}
static inline void midiso_init(midiso_t *x, float fs, float flo, float fhi) { midiso_init_ex(x, fs, flo, fhi, 0); }
static inline void midiso_set(midiso_t *x, float g) { x->gt = cfx_clamp(g, 0.0f, 4.0f); }
static inline void midiso_engage(midiso_t *x, int on) { x->eng = on ? 1 : 0; }

/* one filter chain (n biquads), left or right */
#define MIDISO_RUN(bq, v, side) do { for (int q_ = 0; q_ < x->nbq; q_++) v = cfx_bq_##side(&(bq)[q_], v); } while (0)

/* In place on buf (n stereo frames). Returns 1 if the block was changed. */
static inline int midiso_process(midiso_t *x, float *buf, int n)
{
    if (x->idle) {
        if (!x->eng) return 0;                           /* the common case: nothing to do */
        x->idle = 0; x->mix = 0.0f;                      /* filters start clear, faded in */
    }
    float g = x->g, gt = x->gt, k = x->k, mix = x->mix, mt = x->eng ? 1.0f : 0.0f, kx = x->kx;
    for (int i = 0; i < n; i++) {
        float d = gt - g;
        g = (d < 1e-4f && d > -1e-4f) ? gt : g + d * k;  /* 1e-4 = 0.001 dB; also below float steps near 1 */
        mix = mix < mt ? (mix + kx > mt ? mt : mix + kx) : (mix - kx < mt ? mt : mix - kx);
        float in[2] = { buf[2 * i], buf[2 * i + 1] }, out[2];
        for (int c = 0; c < 2; c++) {
            float lo = in[c], re = in[c], mi, hi, la, lb;
            if (c == 0) { MIDISO_RUN(x->lpl, lo, l); MIDISO_RUN(x->hpl, re, l); }
            else        { MIDISO_RUN(x->lpl, lo, r); MIDISO_RUN(x->hpl, re, r); }
            mi = re; hi = re; la = lo; lb = lo;
            if (c == 0) { MIDISO_RUN(x->lpm, mi, l); MIDISO_RUN(x->hpm, hi, l); MIDISO_RUN(x->apl, la, l); MIDISO_RUN(x->aph, lb, l); }
            else        { MIDISO_RUN(x->lpm, mi, r); MIDISO_RUN(x->hpm, hi, r); MIDISO_RUN(x->apl, la, r); MIDISO_RUN(x->aph, lb, r); }
            float y = la + lb + g * mi + hi;
            out[c] = cfx_den(in[c] + mix * (y - in[c]));
        }
        buf[2 * i] = out[0]; buf[2 * i + 1] = out[1];
    }
    x->g = g; x->mix = mix;
    if (!x->eng && mix == 0.0f) { x->idle = 1; midiso_clear(x); }   /* faded out: skip from the next block */
    return 1;
}
#endif
