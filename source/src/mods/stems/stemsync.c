/* stemsync.c -- XDJ-RR Mods: the stems timing check (build d30 step 5).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * See stemsync.h. States per deck: IDLE → ARMED (worker) → FILL (audio thread, first call) →
 * DONE (audio thread, every frame of the window seen) → IDLE (worker, after the check). The audio
 * thread moves ARMED → FILL and FILL → DONE with compare-and-swap, so a stop or a new load on the
 * worker (→ IDLE / ARMED) always wins over a capture that was still running.
 */
#include "../../core/rrm.h"
#include "stembank.h"
#include "stemcache.h"
#include "stemmix.h"
#include "stemsync.h"
#include <math.h>

#define BARRIER() __sync_synchronize()
#define JUMP      44100u                 /* a call this far outside the window = a jump: restart */
#define WAIT_MS   2000                   /* a finished capture whose full-mix pages never came: retry */

enum { ST_IDLE = 0, ST_ARMED, ST_FILL, ST_DONE };

static struct sy {
    volatile int st;
    /* audio thread (ARMED / FILL) */
    uint32_t start, filled;
    uint32_t bits[SSY_CAP / 32];
    float cap[SSY_CAP];
    /* worker */
    int active;
    int32_t pred;
    uint32_t frames;
    long t_arm, t_done, rearm_ms;
    uint32_t rounds;                  /* step 12: rounds of SSY_MAXMISS misses since the load */
    struct ssy_stats s;
} g_sy[2];

static int g_turn;

/* ------------------------------ audio thread ------------------------------ */

static inline void restart(struct sy *k, uint32_t pos)
{
    k->start = pos; k->filled = 0;
    memset(k->bits, 0, sizeof k->bits);
}

void ssy_feed(int d, uint32_t pos, const float *out, uint32_t n)
{
    if (d < 0 || d > 1 || !out || !n) return;
    struct sy *k = &g_sy[d];
    int st = k->st;
    if (st == ST_ARMED) {
        if (!__sync_bool_compare_and_swap(&k->st, ST_ARMED, ST_FILL)) return;
        restart(k, pos);
    } else if (st != ST_FILL) return;
    if ((uint64_t)pos + n + JUMP < k->start || (uint64_t)pos > (uint64_t)k->start + SSY_CAP + JUMP) restart(k, pos);
    for (uint32_t i = 0; i < n; i++) {
        uint32_t f = pos + i;
        if (f < k->start) continue;
        uint32_t o = f - k->start;
        if (o >= SSY_CAP) break;
        k->cap[o] = out[2 * i];
        uint32_t b = 1u << (o & 31);
        if (!(k->bits[o >> 5] & b)) { k->bits[o >> 5] |= b; k->filled++; }
    }
    if (k->filled >= SSY_CAP) { BARRIER(); __sync_bool_compare_and_swap(&k->st, ST_FILL, ST_DONE); }
}

/* --------------------------- the correlation ----------------------------- */

static float g_xd[SSY_CAP / SSY_DEC], g_yd[(SSY_CAP + 2 * SSY_RANGE) / SSY_DEC + 1];
static float g_cc[2 * SSY_RANGE / SSY_DEC + 2];
/* g_cc: the coarse correlation per placement (for the runner-up search) */

/* normalized correlation of x (mean removed, energy ex) with y[o .. o + n) */
static double ncorr(const float *x, uint32_t n, double ex, const float *y)
{
    double sy = 0, syy = 0, sxy = 0;
    for (uint32_t i = 0; i < n; i++) { double v = y[i]; sy += v; syy += v * v; sxy += x[i] * v; }
    double vy = syy - sy * sy / n;
    if (vy <= 1e-12 * n) return 0;
    return sxy / sqrt(ex * vy);           /* x is mean-free: Σ x · (y − ȳ) = Σ x · y */
}

int ssy_correlate(const float *x0, uint32_t n, const float *y, uint32_t yn, struct ssy_res *res)
{
    static float x[SSY_CAP];
    res->o = 0; res->corr = 0; res->second = 0;
    if (n < 16 * SSY_DEC || n > SSY_CAP || yn < n || yn > SSY_CAP + 2 * SSY_RANGE) return SSY_QUIET;
    double mx = 0;
    for (uint32_t i = 0; i < n; i++) mx += x0[i];
    mx /= n;
    double ex = 0;
    for (uint32_t i = 0; i < n; i++) { x[i] = (float)(x0[i] - mx); ex += (double)x[i] * x[i]; }
    if (ex / n < 1e-6) return SSY_QUIET;                  /* below -60 dBFS rms */
    double my = 0, ey = 0;
    for (uint32_t i = 0; i < yn; i++) my += y[i];
    my /= yn;
    for (uint32_t i = 0; i < yn; i++) ey += ((double)y[i] - my) * ((double)y[i] - my);
    if (ey / yn < 1e-6) return SSY_QUIET;

    /* coarse: blocks of SSY_DEC frames averaged, every placement o = j · SSY_DEC */
    uint32_t nd = n / SSY_DEC, ynd = yn / SSY_DEC, nj = ynd - nd + 1;
    double exd = 0, mxd = 0;
    for (uint32_t i = 0; i < nd; i++) { float s = 0; for (int t = 0; t < SSY_DEC; t++) s += x[i * SSY_DEC + t]; g_xd[i] = s / SSY_DEC; mxd += g_xd[i]; }
    mxd /= nd;
    for (uint32_t i = 0; i < nd; i++) { g_xd[i] -= (float)mxd; exd += (double)g_xd[i] * g_xd[i]; }
    for (uint32_t i = 0; i < ynd; i++) { float s = 0; for (int t = 0; t < SSY_DEC; t++) s += y[i * SSY_DEC + t]; g_yd[i] = s / SSY_DEC; }
    if (exd <= 0) return SSY_QUIET;
    double sy = 0, syy = 0;
    for (uint32_t i = 0; i < nd; i++) { sy += g_yd[i]; syy += (double)g_yd[i] * g_yd[i]; }
    uint32_t jb = 0; float best = -2;
    for (uint32_t j = 0; j < nj; j++) {
        if (j) {                                          /* slide the window sums by one block */
            double a = g_yd[j - 1], b = g_yd[j + nd - 1];
            sy += b - a; syy += b * b - a * a;
        }
        float c = 0;
        const float *yy = g_yd + j;
        for (uint32_t i = 0; i < nd; i++) c += g_xd[i] * yy[i];
        double vy = syy - sy * sy / nd;
        float r = vy > 1e-12 * nd ? (float)(c / sqrt(exd * vy)) : 0.0f;
        g_cc[j] = r;
        if (r > best) { best = r; jb = j; }
    }
    float second = -2; uint32_t j2 = jb;
    for (uint32_t j = 0; j < nj; j++) if ((j + 2 < jb || j > jb + 2) && g_cc[j] > second) { second = g_cc[j]; j2 = j; }

    /* fine: every frame within 2 coarse steps of the best */
    int64_t lo = (int64_t)jb * SSY_DEC - 2 * SSY_DEC, hi = (int64_t)jb * SSY_DEC + 2 * SSY_DEC;
    if (lo < 0) lo = 0;
    if (hi > (int64_t)(yn - n)) hi = yn - n;
    double fb = -2; int64_t ob = lo;
    for (int64_t o = lo; o <= hi; o++) {
        double r = ncorr(x, n, ex, y + o);
        if (r > fb) { fb = r; ob = o; }
    }
    /* the runner-up, also at full rate (within one coarse step of its coarse lag), so both
     * peaks are compared on the same footing */
    double fs = -2;
    if (j2 != jb) {
        int64_t l2 = (int64_t)j2 * SSY_DEC - SSY_DEC, h2 = (int64_t)j2 * SSY_DEC + SSY_DEC;
        if (l2 < 0) l2 = 0;
        if (h2 > (int64_t)(yn - n)) h2 = yn - n;
        for (int64_t o = l2; o <= h2; o++) {
            if (o >= ob - 2 * SSY_DEC && o <= ob + 2 * SSY_DEC) continue;
            double r = ncorr(x, n, ex, y + o);
            if (r > fs) fs = r;
        }
    }
    res->o = (int32_t)ob; res->corr = (float)fb; res->second = (float)fs;
    if (fb < SSY_MIN) return SSY_NOMATCH;
    if (fs > fb - SSY_MARGIN) return SSY_AMBIG;
    return SSY_OK;
}

/* -------------------------------- worker --------------------------------- */

void ssy_arm(int d, int32_t predicted, uint32_t frames)
{
    if (d < 0 || d > 1) return;
    struct sy *k = &g_sy[d];
    k->st = ST_IDLE; BARRIER();
    memset(&k->s, 0, sizeof k->s); k->rounds = 0;
    k->pred = predicted; k->frames = frames;
    k->t_arm = rrm_now_ms(); k->t_done = 0; k->rearm_ms = 0;
    k->active = 1;
    BARRIER();
    k->st = ST_ARMED;
}

void ssy_stop(int d)
{
    if (d < 0 || d > 1) return;
    g_sy[d].active = 0;
    g_sy[d].st = ST_IDLE;
    BARRIER();
}

void ssy_get_stats(int d, struct ssy_stats *s) { if (d >= 0 && d <= 1) *s = g_sy[d].s; }

static void again(struct sy *k, long now)
{
    k->t_done = 0;
    k->rearm_ms = now + SSY_RETRY_MS;
    BARRIER();
    k->st = ST_IDLE;
}

static int16_t g_y16[(SSY_CAP + 2 * SSY_RANGE) * 2];
static float g_y[SSY_CAP + 2 * SSY_RANGE];

static int work_deck(int d)
{
    struct sy *k = &g_sy[d];
    if (!k->active) return 0;
    long now = rrm_now_ms();
    if (k->st == ST_IDLE && k->rearm_ms && now >= k->rearm_ms) { k->rearm_ms = 0; BARRIER(); k->st = ST_ARMED; return 0; }
    if (k->st != ST_DONE) return 0;
    BARRIER();
    if (!k->t_done) k->t_done = now;
    /* the full-mix role around the predicted place, ± SSY_RANGE (clipped to the track) */
    int64_t c0 = (int64_t)k->start - k->pred;
    int64_t ylo = c0 - SSY_RANGE, yhi = c0 + SSY_CAP + SSY_RANGE;
    if (ylo < 0) ylo = 0;
    if (yhi > (int64_t)k->frames) yhi = k->frames;
    int clipped = c0 - SSY_RANGE < 0 || c0 + SSY_CAP + SSY_RANGE > (int64_t)k->frames;   /* step 12: the search window cut by the track's start or end */
    if (yhi - ylo < (int64_t)SSY_CAP + 2 * SSY_DEC) {    /* the very start or end of the track */
        k->s.captures++; k->s.quiet++; again(k, now);
        return 1;
    }
    uint32_t yn = (uint32_t)(yhi - ylo);
    if (stc_read(d, STM_FULL, (uint32_t)ylo, yn, g_y16)) {
        if (now - k->t_done > WAIT_MS) again(k, now);    /* the play position moved on: a new capture */
        return 0;
    }
    for (uint32_t i = 0; i < yn; i++) g_y[i] = (float)g_y16[2 * i] / 32768.0f;
    struct ssy_res r;
    int rc = ssy_correlate(k->cap, SSY_CAP, g_y, yn, &r);
    k->s.captures++;
    int32_t shift = (int32_t)((int64_t)k->start - (ylo + r.o));
    uint32_t s10 = k->start / 4410;
    if (rc == SSY_OK) {
        k->s.confirmed = 1; k->s.shift = shift; k->s.corr = r.corr; k->s.ms = now - k->t_arm;
        smx_confirm(d, shift);
        stc_roles(d, (1u << STM_FULL) - 1);              /* the full mix is not needed any more */
        k->active = 0; k->st = ST_IDLE;
        char dif[64] = "";
        if (shift != k->pred) snprintf(dif, sizeof dif, ", %+d frames from the prediction", (int)(shift - k->pred));
        rrm_log("STEMS_SYNC deck %d confirmed: shift %d frames (predicted %d%s), corr %.4f (next best %.2f), capture at %u:%02u.%u, %ld ms after load, %u captures (%u quiet, %u unclear); full mix no longer cached",
                d + 1, (int)shift, (int)k->pred, dif, (double)r.corr, (double)r.second, s10 / 600, s10 / 10 % 60, s10 % 10,
                k->s.ms, k->s.captures, k->s.quiet, k->s.ambig);
        return 1;
    }
    if (rc == SSY_QUIET) { k->s.quiet++; again(k, now); return 1; }
    if (rc == SSY_AMBIG) { k->s.ambig++; again(k, now); return 1; }
    if (clipped) { k->s.quiet++; again(k, now); return 1; }   /* step 12 (run 8): a capture at 0:00.0 never matched (the MP3 priming before the bank's first frame); not a miss */
    k->s.miss++;
    rrm_log("STEMS_SYNC deck %d no match at %u:%02u.%u: best corr %.4f at shift %d (predicted %d), miss %u of %d",
            d + 1, s10 / 600, s10 / 10 % 60, s10 % 10, (double)r.corr, (int)shift, (int)k->pred, k->s.miss, SSY_MAXMISS);
    if (k->s.miss >= SSY_MAXMISS) {                      /* step 12: no more "stock until the next load"; */
        k->s.refused = 1; k->s.miss = 0; k->rounds++;      /* the deck stays stock and tries again later */
        if (k->rounds == 1 || k->rounds % 12 == 0)
            rrm_log("STEMS_SYNC deck %d no match in %d loud captures (round %u): stock for now, trying again every %d s",
                    d + 1, SSY_MAXMISS, k->rounds, SSY_BACKOFF_MS / 1000);
        k->t_done = 0; k->rearm_ms = now + SSY_BACKOFF_MS; BARRIER(); k->st = ST_IDLE;
        return 1;
    }
    again(k, now);
    return 1;
}

int ssy_work(void)
{
    int a = g_turn; g_turn ^= 1;
    if (work_deck(a)) return 1;
    return work_deck(a ^ 1);
}
