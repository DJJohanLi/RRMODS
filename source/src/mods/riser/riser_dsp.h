/* riser_dsp.h -- XDJ-RR Mods: the noise riser DSP (pure math; used by src/mods/riser and the bench).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * One knob (0..1) plays a white-noise wash into the master, after the idea of a noise source
 * that feeds a reverb (as on TEILE's Revolo): the noise goes through a fixed low-cut and into a
 * long, bright hall, and is heard mostly through it; the hall is on the noise only, never on the
 * music. The colour and the hall never change: the low-cut stays at riser_hz (default 1 kHz,
 * 24 dB/oct: no bass, no low mids, but body above), each side's noise goes through its own four
 * input diffusers (Dattorro's lengths, allpass g 0.70) into its own side of the hall (largest,
 * brightest: room 0.965, damping 0.10), so the wash is dense, smooth and wide, and a +5 dB shelf
 * at 6 kHz adds air on top. The knob sets only the volume, a^2 x the ceiling (-12 dB at half way).
 *
 * Turning it back to 0 stops the noise at once but lets the hall ring out (about 1.7 s to
 * -60 dB), so a fast turn down gives a wash that fades away. After 0.5 s below -90 dBFS the
 * riser goes idle and costs nothing.
 *
 * Output: added to the music in place, the riser itself soft-limited to its ceiling; while
 * the riser sounds, a soft clip above 0.95 keeps the sum from hard clipping.
 * Hall: Freeverb (8 damped combs + 4 allpasses per side, +23 samples stereo spread), the
 * same tank as Color FX Space (cfx_dsp.h), with its own memory.
 *
 * Stereo, interleaved L R; audio thread safe (no allocation, no locks, no libm).
 */
#ifndef RRM_RISER_DSP_H
#define RRM_RISER_DSP_H
#include <stdint.h>
#include <string.h>
#include "../colorfx/cfx_dsp.h"

#define RISER_FC        1000.0f     /* the fixed low-cut (Hz), riser_hz: no bass, no low mids */
#define RISER_AIR_HZ    6000.0f     /* "air": a high shelf on the wash ...           */
#define RISER_AIR_DB    5.0f        /* ... of +5 dB                                  */
#define RISER_ND        4           /* input diffusers per side (allpass, g 0.70)    */
#define RISER_FB        0.965f      /* hall: room (comb feedback), always the largest */
#define RISER_DAMP      0.10f       /* hall: damping, always the brightest          */
#define RISER_DRY       0.22f       /* a little dry noise; the wash is mostly the hall (noise feeds the hall) */
#define RISER_TANK_IN   0.015f      /* Freeverb's fixed input gain                 */
#define RISER_WET       0.36f       /* hall level (riser_test: full knob, RMS about 8..12 dB under the ceiling) */
#define RISER_KNOB_MS   25.0f       /* knob chase                                  */
#define RISER_QUIET_DB  -90.0f
#define RISER_QUIET_S   0.5f
#define RISER_CLIP      0.95f       /* soft clip of the sum above this, while sounding */
#define RISER_TREM_MINHZ 1.0f       /* tremolo on the wash: knob just off the dead zone */
#define RISER_TREM_MAXHZ 24.0f      /* ... up to a fast stutter at the top of the knob  */
#define RISER_TREM_MS   20.0f       /* tremolo depth smoothing (click-free, smooth ring-out) */

static const int riser_diff44[RISER_ND] = { 142, 107, 379, 277 };   /* Dattorro's input diffusers */
typedef struct { float *buf; int len, idx; } riser_apd;
typedef struct {
    float fs, ceil;
    riser_apd dl[RISER_ND], dr[RISER_ND];
    cfx_bq air;
    uint32_t sl, sr;
    cfx_bq hp1, hp2;
    float fc;
    cfx_chase knob;
    cfx_comb cl[CFX_SPACE_NC], cr[CFX_SPACE_NC];
    cfx_ap al[CFX_SPACE_NA], ar[CFX_SPACE_NA];
    int ok, active, quiet, quiet_max;
    float lvl, fb, damp, a;
    float tph, trate, tdep, tdep_t, tk; int thard;   /* tremolo on the wash output (Revolo-style) */
    uint32_t blocks, clipped;   /* counters for the poll thread's log */
} riser_t;

static inline float riser_noise(uint32_t *s)          /* xorshift32 -> uniform -1..1 */
{
    uint32_t x = *s; x ^= x << 13; x ^= x >> 17; x ^= x << 5; *s = x;
    return (float)(int32_t)x * (1.0f / 2147483648.0f);
}
/* knob 0..1 -> amount 0..1 with a small dead zone at the bottom */
static inline float riser_amount(float v)
{
    if (!(v > 0.03f)) return 0.0f;
    return cfx_clamp((v - 0.03f) / 0.97f, 0.0f, 1.0f);
}
/* smooth limiter: unity up to knee, then knee + (c - knee) * u / (1 + u), never above c */
static inline float riser_soft(float x, float knee, float c)
{
    float a = x < 0 ? -x : x;
    if (a <= knee) return x;
    float w = c - knee, u = (a - knee) / w, o = knee + w * u / (1.0f + u);
    return x < 0 ? -o : o;
}
static inline void riser_ctrl(riser_t *x)
{
    float a = cfx_chase_step(&x->knob);
    x->a = a;
    x->lvl = x->ceil * a * a;                             /* volume only: a^2 */
    x->tdep += (x->tdep_t - x->tdep) * x->tk;             /* smooth the tremolo depth */
}

static inline int riser_floats(float fs)
{
    int t = cfx_space_floats(fs);
    for (int i = 0; i < RISER_ND; i++) t += 2 * (cfx_space_len(riser_diff44[i], fs) + 7);
    return t;
}
static inline float riser_apd_step(riser_apd *a, float x)      /* Schroeder allpass, g = 0.70 */
{
    float d = a->buf[a->idx], w = x + 0.70f * d, y = d - 0.70f * w;
    a->buf[a->idx] = w;
    if (++a->idx >= a->len) a->idx = 0;
    return y;
}
/* RBJ high shelf, S = 1 */
static inline void riser_shelf(cfx_bq *q, float fc, float db, float fs)
{
    float A = cfx_exp2(db / 12.0411998f), s, c;
    cfx_sincos(2.0f * CFX_PI * fc / fs, &s, &c);
    float al = s * 0.70710678f, sq = 2.0f * cfx_exp2(0.5f * cfx_log2(A)) * al;
    float a0 = (A + 1) - (A - 1) * c + sq;
    q->b0 = A * ((A + 1) + (A - 1) * c + sq) / a0; q->b1 = -2 * A * ((A - 1) + (A + 1) * c) / a0;
    q->b2 = A * ((A + 1) + (A - 1) * c - sq) / a0; q->a1 = 2 * ((A - 1) - (A + 1) * c) / a0;
    q->a2 = ((A + 1) - (A - 1) * c - sq) / a0;
    cfx_bq_clear(q);
}

/* mem: riser_floats(fs) floats (contents don't matter: cleared here). ceil_db: the riser's peak
 * ceiling; fc: the low-cut (Hz, 1000..16000; RISER_FC by default). */
static inline void riser_init_fc(riser_t *x, float fs, float ceil_db, float fc, float *mem, int cap)
{
    memset(x, 0, sizeof *x);
    x->fs = fs;
    x->ceil = cfx_exp2(cfx_clamp(ceil_db, -30.0f, -1.0f) / 6.0205999f);
    x->sl = 0x9e3779b9u; x->sr = 0x7f4a7c15u;
    cfx_chase_init(&x->knob, fs, 0.0f);
    x->knob.k = 1.0f - cfx_exp(-(float)CFX_CTRL / (RISER_KNOB_MS * 0.001f * fs));
    x->fc = cfx_clamp(fc, 300.0f, 16000.0f);
    riser_shelf(&x->air, RISER_AIR_HZ, RISER_AIR_DB, fs);
    cfx_bq_set(&x->hp1, 1, x->fc, 0.70710678f, fs); cfx_bq_coefs(&x->hp2, &x->hp1);
    x->fb = RISER_FB; x->damp = RISER_DAMP;
    x->tk = 1.0f - cfx_exp(-(float)CFX_CTRL / (RISER_TREM_MS * 0.001f * fs));
    x->quiet_max = (int)(RISER_QUIET_S * fs);
    riser_ctrl(x);
    if (!mem || riser_floats(fs) > cap) return;
    memset(mem, 0, sizeof(float) * (size_t)riser_floats(fs));
    float *p = mem;
    for (int i = 0; i < CFX_SPACE_NC; i++) {
        int n = cfx_space_len(cfx_space_comb44[i], fs);
        x->cl[i].buf = p; x->cl[i].len = n; p += n;
        x->cr[i].buf = p; x->cr[i].len = n + CFX_SPACE_SPREAD; p += n + CFX_SPACE_SPREAD;
    }
    for (int i = 0; i < CFX_SPACE_NA; i++) {
        int n = cfx_space_len(cfx_space_ap44[i], fs);
        x->al[i].buf = p; x->al[i].len = n; p += n;
        x->ar[i].buf = p; x->ar[i].len = n + CFX_SPACE_SPREAD; p += n + CFX_SPACE_SPREAD;
    }
    for (int i = 0; i < RISER_ND; i++) {                  /* the right side 7 samples longer: wider */
        int n = cfx_space_len(riser_diff44[i], fs);
        x->dl[i].buf = p; x->dl[i].len = n; p += n;
        x->dr[i].buf = p; x->dr[i].len = n + 7; p += n + 7;
    }
    x->ok = 1;
}
static inline void riser_init(riser_t *x, float fs, float ceil_db, float *mem, int cap)
{ riser_init_fc(x, fs, ceil_db, RISER_FC, mem, cap); }
static inline void riser_set(riser_t *x, float amount) { x->knob.target = cfx_clamp(amount, 0.0f, 1.0f); }
/* Tremolo on the wash output (noise + hall, Revolo-style): rate in Hz (0 = none), depth 0..1
 * (smoothed, so a drop to 0 lets the hall ring out smoothly), hard = square gate else smooth. */
static inline void riser_set_trem(riser_t *x, float rate, float depth, int hard)
{
    x->trate = rate < 0.0f ? 0.0f : rate;
    x->tdep_t = cfx_clamp(depth, 0.0f, 1.0f);
    x->thard = hard;
}

/* Adds the riser to music (n stereo frames, in place). Returns 1 if anything was added. */
static inline int riser_process(riser_t *x, float *music, int n)
{
    if (!x->ok) return 0;
    if (!x->active) {
        if (!(x->knob.target > 0.0f)) return 0;          /* idle: nothing to do */
        x->active = 1; x->quiet = 0;
    }
    float tl[CFX_CTRL], tr[CFX_CTRL], nl[CFX_CTRL], nr[CFX_CTRL], wl[CFX_CTRL], wr[CFX_CTRL];
    float qthr = cfx_exp2(RISER_QUIET_DB / 6.0205999f);
    int i = 0;
    while (i < n) {
        riser_ctrl(x);
        int m = n - i < CFX_CTRL ? n - i : CFX_CTRL;
        float lvl = x->lvl;
        for (int j = 0; j < m; j++) {
            float a = 0.0f, b = 0.0f;
            if (lvl > 0.0f) {
                a = lvl * riser_noise(&x->sl); b = lvl * riser_noise(&x->sr);
                a = cfx_bq_l(&x->hp2, cfx_bq_l(&x->hp1, a));
                b = cfx_bq_r(&x->hp2, cfx_bq_r(&x->hp1, b));
            }
            nl[j] = a; nr[j] = b;
            float da = a, db = b;                         /* each side its own noise through its own diffusers */
            for (int k = 0; k < RISER_ND; k++) { da = riser_apd_step(&x->dl[k], da); db = riser_apd_step(&x->dr[k], db); }
            tl[j] = cfx_den(da) * (2.0f * RISER_TANK_IN) + CFX_SPACE_ANTIDN;
            tr[j] = cfx_den(db) * (2.0f * RISER_TANK_IN) + CFX_SPACE_ANTIDN;
            wl[j] = wr[j] = 0.0f;
        }
        for (int k = 0; k < CFX_SPACE_NC; k++) {
            cfx_comb_blk(&x->cl[k], tl, wl, m, x->fb, x->damp);
            cfx_comb_blk(&x->cr[k], tr, wr, m, x->fb, x->damp);
        }
        for (int k = 0; k < CFX_SPACE_NA; k++) { cfx_ap_blk(&x->al[k], wl, m); cfx_ap_blk(&x->ar[k], wr, m); }
        float pk = 0.0f;
        for (int j = 0; j < m; j++) {
            float ol = riser_soft(cfx_bq_l(&x->air, RISER_DRY * nl[j] + RISER_WET * wl[j]), 0.5f * x->ceil, x->ceil);
            float orr = riser_soft(cfx_bq_r(&x->air, RISER_DRY * nr[j] + RISER_WET * wr[j]), 0.5f * x->ceil, x->ceil);
            if (x->trate > 0.0f) {                         /* tremolo on the wash output (noise + hall) */
                x->tph += x->trate * (1.0f / x->fs);
                if (x->tph >= 1.0f) x->tph -= 1.0f;
                if (x->tdep > 0.0001f) {
                    float u;
                    if (x->thard) u = x->tph < 0.5f ? 0.0f : 1.0f;
                    else { float t = x->tph < 0.5f ? x->tph + x->tph : 2.0f - (x->tph + x->tph); u = t * t * (3.0f - 2.0f * t); }
                    float g = 1.0f - x->tdep * u;
                    ol *= g; orr *= g;
                }
            }
            float al = cfx_absf(ol), ar = cfx_absf(orr);
            if (al > pk) pk = al;
            if (ar > pk) pk = ar;
            float *s = music + 2 * (i + j);
            float sl = s[0] + ol, sr = s[1] + orr;
            if (cfx_absf(sl) > RISER_CLIP || cfx_absf(sr) > RISER_CLIP) x->clipped++;
            s[0] = cfx_den(riser_soft(sl, RISER_CLIP, 1.0f));
            s[1] = cfx_den(riser_soft(sr, RISER_CLIP, 1.0f));
        }
        if (x->knob.target <= 0.0f && x->a <= 0.0f && pk < qthr) {
            x->quiet += m;
            if (x->quiet >= x->quiet_max) { x->active = 0; x->quiet = 0; i += m; break; }
        } else x->quiet = 0;
        i += m;
    }
    x->blocks++;
    return 1;
}
#endif
