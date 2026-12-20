/* midiso.c -- MIDISO module of XDJ-RR Mods: the AUX knob as a mid isolator on both decks.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Settings:  midiso = on             (default off; needs parameter = on, whose AUX hooks it uses;
 *                                     then the AUX knob is the mid isolator, not PARAMETER)
 *            midiso_style = teil3    teil3: TEILE TEIL3 B& spec (250 Hz / 3.14 kHz, 24 dB/oct, +12 dB)
 *                                    v10:   DJM-V10 range (-inf..+6 dB; 200 Hz / 2.5 kHz, 48 dB/oct ours)
 *            midiso_low_hz, midiso_high_hz, midiso_boost_db (3..12), midiso_slope (24 / 48):
 *                                    override single values of the style
 *
 * With the AUX gain switch OFF, the AUX knob is a mid isolator for both decks at once, after
 * each deck's own EQ: centre = off (exactly stock), left = less mid down to a full kill, right
 * = up to the style's boost (+12 dB teil3, +6 dB v10). The channel EQ stays as it is (UTILITY EQ CURVE = EQ), so the channel MID knobs
 * keep working and the AUX knob acts on top of them, like a master isolator's MID: only the mid
 * band moves, the lows and highs stay. AUX on LINE or PORTABLE: the aux input works as stock and
 * the mid isolator is off. DSP and styles:
 * midiso_dsp.h.
 *
 * Safety pickup: after loading and after each switch to OFF, the knob does nothing until it has
 * been in its centre once, so a knob left at full left never kills the mids by surprise.
 *
 * While the knob is live and picked up, the isolator runs (at the centre its magnitude is flat, the
 * phase turns like any analog isolator's); otherwise the block is untouched, bit for bit, with a
 * 20 ms cross-fade between the two.
 *
 * Hook: the Equalizer's execute slot (EQ_VT_EXEC, stock EQ_FN_EXEC; rr108.h "midiso"): stock
 * first and unchanged, then our stage on its output, in place. Stock-checked, one slot. The
 * mixer module checks the same slot word in its own init; it is registered before this module,
 * so it sees the stock word. Objects with another vptr, implausible pointers or sizes are passed
 * on untouched and counted (MIDISO_ODD). On EQ CURVE = ISOLATOR the Equalizer is not run and
 * the mid isolator does nothing (logged once a minute while the knob asks for a change).
 *
 * The knob value comes from the PARAMETER module (its listener, on the panel thread); the audio
 * thread reads one aligned word. Audio thread: no locks, no allocation, no log.
 */
#include "../../core/rrm.h"
#include "../param/param.h"
#include "midiso.h"
#include "midiso_dsp.h"
#define logmsg rrm_log

typedef void (*fn_exec)(void *self, const float *in, float *out, int n);

#define MI_MAX 4                                        /* deck objects (the RR has 2) */
typedef struct { void *volatile obj; midiso_t s; } mi_slot;
static mi_slot g_slot[MI_MAX];
static volatile uint32_t g_tgt = 0x3f800000u;           /* the gain target, float bits (1.0)  */
static volatile int g_on, g_armed, g_live, g_eng;     /* g_eng: the stage is engaged (live and picked up) */
static float g_flo = MIDISO_LO_HZ, g_fhi = MIDISO_HI_HZ, g_boost = MIDISO_BOOST_DB;
static int g_lr8;
static const char *g_style = "teil3";
static volatile uint32_t g_blocks, g_changed, g_odd, g_full, g_nev;
static volatile int g_first_n;                          /* first plausible block: frames      */
static volatile uint32_t g_first_vp;                    /* first odd object's vptr            */

static int plausible(const void *p) { uintptr_t u = (uintptr_t)p; return u >= 0x10000u && !(u & 3u); }

/* ------------------------------- audio --------------------------------- */
static void h_eqexec(void *self, const float *in, float *out, int n)
{
    CALL(fn_exec, EQ_FN_EXEC)(self, in, out, n);
    if (!g_on) return;
    if (!plausible(self) || !plausible(in) || !plausible(out) || n <= 0 || n > 4096 || U32(self, 0) != EQ_VPTR) {
        if (!g_odd && plausible(self)) g_first_vp = U32(self, 0);
        g_odd++;
        return;
    }
    g_blocks++;
    if (!g_first_n) g_first_n = n;
    uint32_t b = g_tgt; float gt; memcpy(&gt, &b, 4);
    int eng = g_eng;
    mi_slot *s = NULL;
    for (int i = 0; i < MI_MAX; i++) if (g_slot[i].obj == self) { s = &g_slot[i]; break; }
    if (!s) {
        if (!eng) return;                                   /* not engaged: no slot needed yet */
        for (int i = 0; i < MI_MAX && !s; i++) {
            void *e = NULL;
            if (g_slot[i].obj == NULL && __atomic_compare_exchange_n(&g_slot[i].obj, &e, self, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                midiso_init_ex(&g_slot[i].s, MIDISO_FS, g_flo, g_fhi, g_lr8);
                s = &g_slot[i];
            }
        }
        if (!s) { g_full++; return; }
    }
    midiso_set(&s->s, gt);
    midiso_engage(&s->s, eng);
    if (midiso_process(&s->s, out, n)) g_changed++;
}

/* ------------------------------ the knob -------------------------------- */
static volatile float g_knob = -1.0f, g_gain = 1.0f;
static void on_aux(void)                                /* panel thread: store only */
{
    float k; int sw, att, act;
    if (rrm_param_info(&k, &sw, &att, &act) != 0) return;
    int live = act && k >= 0.0f && k <= 1.0f;
    float g = live ? midiso_knob_gain_b(k, g_boost) : 1.0f;
    if (!live) g_armed = 0;
    else if (!g_armed && g == 1.0f) g_armed = 1;        /* pickup: the centre once */
    float use = live && g_armed ? g : 1.0f;
    uint32_t u; memcpy(&u, &use, 4);
    __atomic_store_n(&g_tgt, u, __ATOMIC_RELEASE);
    g_eng = live && g_armed;
    g_knob = k; g_gain = use; g_live = live; g_nev++;
}

/* ------------------------------ settings -------------------------------- */
static float cfg_hz(const char *key, float def, float lo, float hi)
{
    char v[24];
    if (!rrm_cfg(key, v, sizeof v)) return def;
    long x = 0; int d = 0;
    for (const char *p = v; *p >= '0' && *p <= '9' && d < 7; p++, d++) x = x * 10 + (*p - '0');
    if (!d || x < (long)lo || x > (long)hi) { logmsg("MIDISO %s = %s ignored (%.0f..%.0f), using %.0f", key, v, (double)lo, (double)hi, (double)def); return def; }
    return (float)x;
}

/* -------------------------------- module -------------------------------- */
static int midiso_init_mod(void)
{
    { float k; int sw, att, act;
      if (rrm_param_info(&k, &sw, &att, &act) != 0) {
          logmsg("MIDISO_REFUSED needs parameter = on (the AUX knob hooks) -- AUX as before");
          return -1;
      } }
    char st[16];
    if (rrm_cfg("midiso_style", st, sizeof st) && !strcmp(st, "v10")) {
        g_style = "v10"; g_flo = MIDISO_V10_LO_HZ; g_fhi = MIDISO_V10_HI_HZ; g_boost = MIDISO_V10_BOOST; g_lr8 = 1;
    } else if (rrm_cfg("midiso_style", st, sizeof st) && strcmp(st, "teil3"))
        logmsg("MIDISO midiso_style = %s unknown (teil3 / v10), using teil3", st);
    g_flo = cfg_hz("midiso_low_hz", g_flo, 40, 2000);
    g_fhi = cfg_hz("midiso_high_hz", g_fhi, 500, 16000);
    g_boost = cfg_hz("midiso_boost_db", g_boost, 3, 12);
    { float sl = cfg_hz("midiso_slope", g_lr8 ? 48 : 24, 24, 48);
      if (sl != 24 && sl != 48) logmsg("MIDISO midiso_slope = %.0f: 24 or 48, keeping %d", (double)sl, g_lr8 ? 48 : 24);
      else g_lr8 = sl == 48; }
    if (g_fhi < 2 * g_flo) { logmsg("MIDISO split %.0f / %.0f Hz: the mid band must be an octave wide, high split now %.0f Hz",
                                    (double)g_flo, (double)g_fhi, (double)(2 * g_flo)); g_fhi = 2 * g_flo; }
    rrm_patch p = { EQ_VT_EXEC, EQ_FN_EXEC, (void *)h_eqexec, "Equalizer::execute" };
    if (rrm_patch_all(&p, 1) != 0) {
        logmsg("MIDISO_REFUSED Equalizer::execute slot not stock (0x%x) -- channel EQ stock, AUX knob has no effect",
               *(volatile uint32_t *)(uintptr_t)EQ_VT_EXEC);
        return -1;
    }
    g_on = 1;
    rrm_param_listen(on_aux);
    rrm_param_set_midiso(1);                            /* PARAMETER neutral from now on */
    on_aux();
    logmsg("MIDISO_READY AUX knob (AUX gain OFF) = mid isolator on both decks after the channel EQ: style %s, split %.0f / %.0f Hz, "
           "%d dB/oct, left = kill, centre = off, right = +%.0f dB; %s", g_style, (double)g_flo, (double)g_fhi, g_lr8 ? 48 : 24, (double)g_boost,
           g_live ? (g_armed ? "live now" : "turn AUX to the centre once to start") : "AUX not on OFF: off");
    return 0;
}

static void midiso_poll(void)
{
    static unsigned last_nev, last_odd, last_full;
    static int last_armed = -1, last_live = -1, first_done;
    static long last_ms, last_iso_ms, last_stat_ms;
    static uint32_t last_blocks, last_changed;
    long now = rrm_now_ms();
    if (g_first_n && !first_done) { first_done = 1; logmsg("MIDISO_FIRST Equalizer block: %d frames (arguments as expected)", g_first_n); }
    int armed = g_armed, live = g_live;
    if (armed != last_armed || live != last_live) {
        logmsg("MIDISO_STATE %s%s", live ? "AUX OFF: knob live" : "AUX not OFF: off (stock)",
               live && !armed ? ", waiting for the knob to pass the centre" : "");
        last_armed = armed; last_live = live;
    }
    unsigned nev = g_nev;
    if (nev != last_nev && (now - last_ms >= 1000)) {        /* at most one knob line a second */
        float g = g_gain;
        logmsg("MIDISO_KNOB knob=%.3f -> mid %s%.1f dB", (double)g_knob, g <= 0.0f ? "kill " : "", g > 0.0f ? 20.0 * cfx_log2(g) * 0.30103 : -200.0);
        last_nev = nev; last_ms = now;
    }
    uint32_t bl = g_blocks, ch = g_changed;
    uint32_t tb = g_tgt; float tg; memcpy(&tg, &tb, 4);
    if (tg != 1.0f && bl == last_blocks && now - last_iso_ms > 60000) {
        logmsg("MIDISO no Equalizer blocks while the knob asks for %.1f dB: EQ CURVE is probably ISOLATOR (the mid isolator works on EQ)",
               tg > 0.0f ? 20.0 * cfx_log2(tg) * 0.30103 : -200.0);
        last_iso_ms = now;
    }
    if (now - last_stat_ms >= 10000 && ch != last_changed) {
        logmsg("MIDISO_BLOCKS %u Equalizer blocks, %u changed by the mid isolator (10 s)", bl - last_blocks, ch - last_changed);
        last_changed = ch; last_stat_ms = now;
    }
    if (now - last_stat_ms >= 10000) last_stat_ms = now;
    last_blocks = bl;
    if (g_odd != last_odd) { logmsg("MIDISO_ODD %u Equalizer calls passed on untouched (first odd vptr 0x%x)", g_odd, g_first_vp); last_odd = g_odd; }
    if (g_full != last_full) { logmsg("MIDISO_FULL %u blocks of a 5th Equalizer object passed on untouched", g_full); last_full = g_full; }
}

int rrm_midiso_info(float *gain, int *live, int *armed)
{
    if (!g_on) return -1;
    *gain = g_gain; *live = g_live; *armed = g_armed;
    return 0;
}

const rrm_module rrm_mod_midiso = { "midiso", 0, midiso_init_mod, midiso_poll, 0 };
