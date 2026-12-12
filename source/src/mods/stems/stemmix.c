/* stemmix.c -- XDJ-RR Mods: the stems mix in getStreamAt (build d30 step 4).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * State per deck: w = the stock share of the output (1 = stock), g[r] = the gain of stem r in
 * the stems share. Targets: all stems audible → w = 1, g = 1; else w = 0, g[r] = audible ? 1 : 0.
 * Both move linearly by 1 / SMX_FADE per frame of each call. The time-stretch reads overlapping
 * stretches (three calls per output block, Master Tempo), so a fade runs over SMX_FADE frames
 * read, a few ms of output either way.
 *   out = w · stock + (1 − w) · Σ g[r] · stem[r] / 32768 / headroom
 * Nothing but stock until smx_confirm (step 5's timing check). See stemmix.h for the rules.
 * Step 10, diff mode (the default): w = 0 normally (it rises to 1 only to fade out a held
 * subtraction at a miss), g[r] as above:
 *   out = stock − (1 − w) · Σ (1 − g[r]) · stem[r] / 32768 / headroom
 * so every stem audible = stock untouched, and only the muted stems are read. Steady calls (no
 * fade) build the stems part T (sum: Σ audible, diff: Σ muted, × scale) and keep it per reader;
 * the next steady call copies the frames it shares with that block and reads only the rest.
 * Audio-thread code: no locks, allocation, system calls or logging.
 */
#include "../../core/rrm.h"
#include "stembank.h"
#include "stemcache.h"
#include "stemmix.h"

/* per deck: the settings (worker / poll thread). gen changes with anything a kept block depends on */
static struct md {
    volatile int32_t shift;
    volatile float scale;                 /* 1 / 32768 / headroom */
    volatile unsigned want;               /* audible stems */
    volatile int ok;                      /* the shift is confirmed (step 5): stems may be heard */
    volatile uint32_t gen;                /* step 10 */
} g_md[2] = { { 0, 1.0f / 32768, SMX_ALL, 0, 1 }, { 0, 1.0f / 32768, SMX_ALL, 0, 1 } };

static volatile int g_mode = SMX_SUM;     /* step 11: sum is the mix again; diff = test setting stems_mix = diff */
static volatile uint32_t g_mode_gen = 1;  /* bumped by smx_mode: each reader restarts at stock */
static volatile int g_reuse = 1;          /* bench switch */

/* per deck and reading thread (step 8, d30 run 3: two readers of one deck at different places
 * shared one fade and cut each other): the fade state, the held stems sample, the counts.
 * Step 10: the last steady block's stems part (lb: frames lb_f .. lb_f + lb_n, made under gen). */
static struct mx {
    float w, g[3];
    float hl, hr;                         /* sum: the stems share of the last frame; diff: the last subtraction */
    uint32_t mode_gen, lb_gen, lb_f, lb_n;
    volatile uint32_t mixed, notready, frames, waiting, reused;
} g_mx[2][SMX_SLOTS];

static int16_t g_s[2][SMX_SLOTS][3][SMX_MAXN * 2];   /* audio thread: the stems of one call, per reader */
static float g_t[2][SMX_SLOTS][SMX_MAXN * 2];        /* step 10: the stems part of this call */
static float g_lb[2][SMX_SLOTS][SMX_MAXN * 2];       /* step 10: … and of the reader's last steady call */

static void mx_reset(struct mx *m, int mode)
{
    m->w = mode == SMX_DIFF ? 0.0f : 1.0f;            /* stock either way: diff subtracts nothing while g = 1 */
    m->g[0] = m->g[1] = m->g[2] = 1.0f; m->hl = m->hr = 0.0f; m->lb_n = 0;
}
__attribute__((constructor)) static void mx_init(void)
{
    for (int d = 0; d < 2; d++) for (int j = 0; j < SMX_SLOTS; j++) { mx_reset(&g_mx[d][j], g_mode); g_mx[d][j].mode_gen = g_mode_gen; }
}

static void bump(int d) { g_md[d].gen++; __sync_synchronize(); }

void smx_attach(int d, int32_t shift, float headroom)
{
    if (d < 0 || d > 1) return;
    if (!(headroom >= 0.05f && headroom <= 1.0f)) headroom = 1.0f;
    g_md[d].ok = 0;
    __sync_synchronize();
    g_md[d].shift = shift;
    g_md[d].scale = 1.0f / 32768.0f / headroom;
    bump(d);
    for (int j = 0; j < SMX_SLOTS; j++) mx_reset(&g_mx[d][j], g_mode);   /* step 8: a new track starts every reader at stock */
}

void smx_confirm(int d, int32_t shift)
{
    if (d < 0 || d > 1) return;
    g_md[d].shift = shift;
    bump(d);
    g_md[d].ok = 1;
}
int smx_confirmed(int d) { return d >= 0 && d <= 1 && g_md[d].ok; }

void smx_audible(int d, unsigned mask)
{
    if (d < 0 || d > 1 || g_md[d].want == (mask & SMX_ALL)) return;
    g_md[d].want = mask & SMX_ALL;
    bump(d);
}
unsigned smx_get_audible(int d) { return d >= 0 && d <= 1 ? g_md[d].want : SMX_ALL; }

void smx_mode(int mode)
{
    mode = mode == SMX_SUM ? SMX_SUM : SMX_DIFF;
    if (mode == g_mode) return;
    g_mode = mode;
    __sync_synchronize();
    g_mode_gen++;
    bump(0); bump(1);
}
int smx_get_mode(void) { return g_mode; }
unsigned smx_roles_needed(int d)
{
    unsigned a = smx_get_audible(d);
    if (a == SMX_ALL) return 0;
    return g_mode == SMX_DIFF ? ~a & SMX_ALL : a;
}
void smx_test_reuse(int on) { g_reuse = on; }

int64_t smx_frame(int d, uint32_t pos)
{
    int64_t f = (int64_t)pos - (d >= 0 && d <= 1 ? g_md[d].shift : 0);
    return f < 0 ? -1 : f;
}

void smx_get_slot_stats(int d, int j, struct smx_stats *s)
{
    memset(s, 0, sizeof *s);
    if (d < 0 || d > 1 || j < 0 || j >= SMX_SLOTS) return;
    struct mx *m = &g_mx[d][j];
    s->mixed = m->mixed; s->notready = m->notready; s->frames = m->frames; s->waiting = m->waiting; s->reused = m->reused;
}
void smx_get_stats(int d, struct smx_stats *s)
{
    memset(s, 0, sizeof *s);
    for (int j = 0; j < SMX_SLOTS; j++) {
        struct smx_stats t; smx_get_slot_stats(d, j, &t);
        s->mixed += t.mixed; s->notready += t.notready; s->frames += t.frames; s->waiting += t.waiting; s->reused += t.reused;
    }
}
void smx_clear_stats(int d)
{
    if (d < 0 || d > 1) return;
    for (int j = 0; j < SMX_SLOTS; j++) { struct mx *m = &g_mx[d][j]; m->mixed = m->notready = m->frames = m->waiting = m->reused = 0; }
}

static inline float toward(float v, float t, float step)
{
    if (v < t) { v += step; return v > t ? t : v; }
    if (v > t) { v -= step; return v < t ? t : v; }
    return v;
}

/* frames [a, a + len) of the stems part into T (T[0] = frame f): Σ a[r] · stem[r] over the roles
 * with a[r] != 0, summed in role order (the step 9 arithmetic, so the samples are the same).
 * 0 = done, -1 = a page not ready. */
static int part(int d, int j, uint32_t f, uint32_t a, uint32_t len, const float k[3], float *T)
{
    int16_t (*sb)[SMX_MAXN * 2] = g_s[d][j];
    const int16_t *p[3]; float c[3]; int na = 0;
    for (int r = 0; r < 3; r++) {
        if (k[r] == 0.0f) continue;
        if (stc_read(d, r, a, len, sb[r])) return -1;
        p[na] = sb[r]; c[na++] = k[r];
    }
    float *o = T + 2 * (size_t)(a - f);
    uint32_t m2 = 2 * len;
    if (na == 2) { const int16_t *x = p[0], *y = p[1]; float ax = c[0], ay = c[1];
                   for (uint32_t i = 0; i < m2; i++) o[i] = (float)x[i] * ax + (float)y[i] * ay; }
    else if (na == 1) { const int16_t *x = p[0]; float ax = c[0];
                        for (uint32_t i = 0; i < m2; i++) o[i] = (float)x[i] * ax; }
    else if (na == 3) { const int16_t *x = p[0], *y = p[1], *z = p[2]; float ax = c[0], ay = c[1], az = c[2];
                        for (uint32_t i = 0; i < m2; i++) o[i] = (float)x[i] * ax + (float)y[i] * ay + (float)z[i] * az; }
    else for (uint32_t i = 0; i < m2; i++) o[i] = 0.0f;
    return 0;
}

/* step 10: the stems part of a steady call (frames f .. f + n), reusing the reader's last block
 * where they overlap. Returns T (n frames) or NULL (a page not ready; the kept block is dropped). */
static const float *steady_part(int d, int j, struct mx *m, uint32_t gen, uint32_t f, uint32_t n, const float k[3])
{
    float *T = g_t[d][j], *L = g_lb[d][j];
    uint32_t e = f + n, lo = f, hi = f;
    if (g_reuse && m->lb_n && m->lb_gen == gen) {
        uint32_t lf = m->lb_f, le = lf + m->lb_n;
        if (lf == f && le == e) { m->reused += n; return L; }      /* the same frames again (a paused deck): the last block */
        lo = f > lf ? f : lf; hi = e < le ? e : le;
        if (hi > lo) memcpy(T + 2 * (size_t)(lo - f), L + 2 * (size_t)(lo - lf), (size_t)(hi - lo) * 8);
        else lo = hi = f;
    }
    if ((lo > f && part(d, j, f, f, lo - f, k, T)) || (e > hi && part(d, j, f, hi, e - hi, k, T))) { m->lb_n = 0; return NULL; }
    m->reused += hi - lo;
    memcpy(L, T, (size_t)n * 8);
    m->lb_f = f; m->lb_n = n; m->lb_gen = gen;
    return L;
}

int smx_process(int d, uint32_t pos, float *out, uint32_t n) { return smx_process_at(d, 0, pos, out, n); }

int smx_process_at(int d, int j, uint32_t pos, float *out, uint32_t n)
{
    if (d < 0 || d > 1 || j < 0 || j >= SMX_SLOTS || !out || !n) return 0;
    struct md *k = &g_md[d];
    struct mx *m = &g_mx[d][j];
    const int diff = g_mode == SMX_DIFF;
    if (m->mode_gen != g_mode_gen) { mx_reset(m, diff ? SMX_DIFF : SMX_SUM); m->mode_gen = g_mode_gen; }   /* step 10: a mode change: stock */
    uint32_t gen = k->gen;
    unsigned want = k->want;
    float t[3] = { (float)(want & 1), (float)(want >> 1 & 1), (float)(want >> 2 & 1) };
    float tw = diff ? 0.0f : want == SMX_ALL ? 1.0f : 0.0f;
    if (diff ? want == SMX_ALL && m->g[0] >= 1.0f && m->g[1] >= 1.0f && m->g[2] >= 1.0f
             : m->w >= 1.0f && tw >= 1.0f) {               /* stock: untouched, nothing read */
        m->g[0] = m->g[1] = m->g[2] = 1.0f;
        return 0;
    }
    if (!k->ok) {                                     /* timing not confirmed yet: stock (and fade in from stock later) */
        m->w = 1.0f; m->g[0] = t[0]; m->g[1] = t[1]; m->g[2] = t[2];
        m->waiting++;
        return 0;
    }
    const float step = 1.0f / (float)SMX_FADE, sc = k->scale;
    int64_t f = smx_frame(d, pos);
    int ok = f >= 0 && n <= SMX_MAXN && f + n <= 0xffffffffll;
    float w = m->w, g0 = m->g[0], g1 = m->g[1], g2 = m->g[2];
    int steady = w == tw && g0 == t[0] && g1 == t[1] && g2 == t[2];
    if (ok && steady) {                               /* no fade: the stems part, kept and reused (step 10) */
        float c[3];
        for (int r = 0; r < 3; r++) c[r] = diff ? (t[r] == 0.0f ? sc : 0.0f) : (t[r] != 0.0f ? t[r] * sc : 0.0f);
        const float *T = steady_part(d, j, m, gen, (uint32_t)f, n, c);
        if (T) {
            if (diff) for (uint32_t i = 0; i < 2 * n; i++) out[i] = out[i] - T[i];
            else memcpy(out, T, (size_t)n * 8);
            m->hl = T[2 * n - 2]; m->hr = T[2 * n - 1];
            m->mixed++; m->frames += n;
            return 1;
        }
        ok = 0;
    }
    m->lb_n = 0;                                      /* a fade or a miss: the next steady call starts afresh */
    int need[3];
    int16_t (*sb)[SMX_MAXN * 2] = g_s[d][j];
    for (int r = 0; r < 3; r++) {
        need[r] = diff ? (m->g[r] < 1.0f || t[r] < 1.0f) : (m->g[r] > 0.0f || t[r] > 0.0f);
        if (ok && need[r] && stc_read(d, r, (uint32_t)f, n, sb[r])) ok = 0;
    }
    if (!ok) {                                        /* stock this time; fade in again later */
        m->notready++;
        int heard = diff ? w < 1.0f && (g0 < 1.0f || g1 < 1.0f || g2 < 1.0f) : w < 1.0f;
        if (heard) {                                  /* step 8: stems were heard: fade to stock from the held sample, no cut */
            float hl = m->hl, hr = m->hr;
            for (uint32_t i = 0; i < n; i++) {
                w = toward(w, 1.0f, step);
                if (diff) { out[2 * i] -= (1.0f - w) * hl; out[2 * i + 1] -= (1.0f - w) * hr; }
                else { out[2 * i] = w * out[2 * i] + (1.0f - w) * hl; out[2 * i + 1] = w * out[2 * i + 1] + (1.0f - w) * hr; }
            }
            m->w = w;
            if (w >= 1.0f) { m->g[0] = t[0]; m->g[1] = t[1]; m->g[2] = t[2]; }
            m->frames += n;
            return 1;
        }
        m->w = 1.0f; m->g[0] = t[0]; m->g[1] = t[1]; m->g[2] = t[2];
        return 0;
    }
    const int16_t *s0 = sb[0], *s1 = sb[1], *s2 = sb[2];
    float l = 0.0f, rr = 0.0f;
    if (diff) {                                       /* a fade: out = stock − (1 − w) · Σ (1 − g) · stem */
        for (uint32_t i = 0; i < n; i++) {
            w = toward(w, tw, step); g0 = toward(g0, t[0], step); g1 = toward(g1, t[1], step); g2 = toward(g2, t[2], step);
            float a0 = need[0] ? 1.0f - g0 : 0.0f, a1 = need[1] ? 1.0f - g1 : 0.0f, a2 = need[2] ? 1.0f - g2 : 0.0f;
            l = ((float)s0[2 * i] * a0 + (float)s1[2 * i] * a1 + (float)s2[2 * i] * a2) * sc;
            rr = ((float)s0[2 * i + 1] * a0 + (float)s1[2 * i + 1] * a1 + (float)s2[2 * i + 1] * a2) * sc;
            out[2 * i] -= (1.0f - w) * l;
            out[2 * i + 1] -= (1.0f - w) * rr;
        }
    } else {
        for (uint32_t i = 0; i < n; i++) {
            w = toward(w, tw, step); g0 = toward(g0, t[0], step); g1 = toward(g1, t[1], step); g2 = toward(g2, t[2], step);
            float a0 = need[0] ? g0 : 0.0f, a1 = need[1] ? g1 : 0.0f, a2 = need[2] ? g2 : 0.0f;
            l = ((float)s0[2 * i] * a0 + (float)s1[2 * i] * a1 + (float)s2[2 * i] * a2) * sc;
            rr = ((float)s0[2 * i + 1] * a0 + (float)s1[2 * i + 1] * a1 + (float)s2[2 * i + 1] * a2) * sc;
            out[2 * i] = w * out[2 * i] + (1.0f - w) * l;
            out[2 * i + 1] = w * out[2 * i + 1] + (1.0f - w) * rr;
        }
    }
    m->hl = l; m->hr = rr;
    m->w = w; m->g[0] = g0; m->g[1] = g1; m->g[2] = g2;
    m->mixed++; m->frames += n;
    return 1;
}
