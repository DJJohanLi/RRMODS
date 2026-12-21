/* riser.c -- RISER module of XDJ-RR Mods: a noise wash with its own hall on the MIC LEVEL knob.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Settings:  riser = on          (default off)
 *            riser_db = -6       (-30..-1: the riser's own peak ceiling in dBFS)
 *            riser_hz = 1000     (300..16000: the fixed low-cut, the colour of the wash)
 *            riser_sel = 5       (the Beat FX select value of the MASTER position; *unconfirmed*,
 *                                 see rr108.h "riser"; the log shows every value it sees)
 *
 * With the MIC switch OFF and the Beat FX channel switch on MASTER, the MIC LEVEL knob plays a
 * white-noise wash into the master, independent of the decks, their faders and whether a track
 * plays. Colour and hall are fixed at the top (low-cut riser_hz, the largest, brightest hall);
 * the knob sets only the volume. Knob back down = the noise stops and the hall rings out. The
 * hall is on the noise only. DSP: riser_dsp.h.
 *
 * Where the sound goes in: the core's Beat FX block hook (rrm_bfx_set_inject), on the Beat FX
 * channel's buffer before the stock operateBeatEffect; the riser adds only while that channel is
 * the master (select = riser_sel). With Beat FX ON, the wash goes through the Beat FX too.
 *
 * Safety:
 *   - pickup: after loading and after each MIC OFF the knob does nothing until it has been
 *     turned to zero once (its position is only known from a move), so a knob left up never
 *     starts the noise by surprise;
 *   - MIC ON / TALKOVER or the Beat FX switch off MASTER: the riser stops (within one poll,
 *     250 ms) and its hall is cleared, so nothing ever lands on a deck channel;
 *   - its own ceiling (riser_db) and a soft clip of the sum above 0.95 while it sounds.
 *
 * Hooks: MicInnards::onEv_Trim (MIC_SLOT_TRIM, stock first, value kept) and the core's Beat FX
 * hook. Both stock-checked. Audio thread: no locks, no allocation, no log.
 */
#include "../../core/rrm.h"
#include "riser.h"
#include "riser_dsp.h"
#define logmsg rrm_log

typedef int (*fn_micf)(void *mi, uint32_t v);
typedef int (*fn_getvalid)(void *dj, int ch);
typedef int (*fn_getsel)(void *dj);

#define RISER_MEM 30000                                 /* floats; riser_floats(44100) = 27312 */
static float g_mem[RISER_MEM];
static riser_t g_r;
static volatile int g_on, g_armed, g_known, g_mic_off = -1, g_sel = -1, g_sel_master = RISER_SEL_MASTER, g_reset;
static volatile uint32_t g_knob_bits, g_tgt, g_nev, g_bad;
static volatile uint32_t g_inj, g_live_blocks, g_resets;
static float g_ceil_db = -6.0f, g_fc = RISER_FC;

/* MIC LEVEL source. The onEv_Trim hook (below) never fired for the physical MIC LEVEL pot on the
 * unit (no RISER_KNOB in the first hardware run, PR #10), so the knob is read straight from the
 * MicChannel's TRIM word at +192 -- the ADC value, updated whether the MIC switch is on or off.
 * *unconfirmed* that +192 of the MicChannel is the physical LEVEL knob; riser_debug logs it so a
 * hardware run shows it. riser_knob = hook falls back to the old event hook. */
static void *g_micch;                              /* MicChannel object, found once */
static int g_use_ch = 1, g_dbg;                    /* riser_knob = channel (default) / hook; riser_debug */
static uint32_t g_chan_last; static int g_chan_base;

/* --------------------------------- audio --------------------------------- */
static void inject(float *music, int n)
{
    if (!g_on) return;
    g_inj++;
    if (g_reset) {                                      /* asked by the poll thread: clear the hall */
        riser_init_fc(&g_r, RISER_FS, g_ceil_db, g_fc, g_mem, RISER_MEM);
        g_reset = 0; g_resets++;
    }
    if (g_mic_off != 1 || g_sel != g_sel_master) return;   /* not ours: leave the block alone */
    uint32_t b = g_tgt; float a; memcpy(&a, &b, 4);
    riser_set(&g_r, a);
    if (riser_process(&g_r, music, n)) g_live_blocks++;
}

/* --------------------------------- knob ---------------------------------- */
static void publish(void)                               /* any thread: store only */
{
    float k; uint32_t kb = g_knob_bits; memcpy(&k, &kb, 4);
    int live = g_mic_off == 1 && g_sel == g_sel_master;
    if (g_mic_off != 1) g_armed = 0;
    else if (!g_armed && g_known && riser_amount(k) == 0.0f) g_armed = 1;   /* pickup: zero once */
    float a = live && g_armed && g_known ? riser_amount(k) : 0.0f;
    uint32_t u; memcpy(&u, &a, 4);
    __atomic_store_n(&g_tgt, u, __ATOMIC_RELEASE);
}
static int h_trim(void *mi, uint32_t v)
{
    int r = CALL(fn_micf, MIC_ORIG_TRIM)(mi, v);
    float f; memcpy(&f, &v, 4);
    if (f >= 0.0f && f <= 1.0f) { g_knob_bits = v; g_known = 1; } else g_bad++;
    g_nev++;
    publish();
    return r;
}

/* -------------------------------- settings ------------------------------- */
static int cfg_int(const char *key, int def, int lo, int hi)
{
    char v[24];
    if (!rrm_cfg(key, v, sizeof v)) return def;
    const char *p = v; int neg = 0, d = 0; long x = 0;
    if (*p == '-') { neg = 1; p++; } else if (*p == '+') p++;
    for (; *p >= '0' && *p <= '9' && d < 6; p++, d++) x = x * 10 + (*p - '0');
    if (neg) x = -x;
    if (!d || x < lo || x > hi) { logmsg("RISER %s = %s ignored (%d..%d), using %d", key, v, lo, hi, def); return def; }
    return (int)x;
}

static int read_mic(void) { void *dj = rrm_dj(); return dj ? CALL(fn_getvalid, DJIF_GETVALID)(dj, DJ_CH_MIC) : -1; }
static int read_sel(void) { void *dj = rrm_dj(); return dj ? CALL(fn_getsel, A_DJ_GETBFXSEL)(dj) : -1; }

/* The MicChannel, found by walking the MixerEngine channel vector for its vptr (as colorfx does
 * for the deck channels). Its TRIM at +192 is the MIC LEVEL. Retries until the engine is up. */
static void *find_micch(void)
{
    if (g_micch) return g_micch;
    void *me = *(void **)(uintptr_t)A_ME_SINGLETON;
    if (!me) return NULL;
    void **b = *(void ***)me, **e = *(void ***)((char *)me + 4);
    if (!b || e < b || e - b > 16) return NULL;
    for (void **p = b; p < e; p++)
        if (*p && U32(*p, 0) == MICCH_VPTR) { g_micch = *p; break; }
    return g_micch;
}

/* --------------------------------- module -------------------------------- */
static int riser_init_mod(void)
{
    if (!rrm_dj()) { logmsg("RISER_REFUSED no DjEngineIF -- MIC LEVEL as stock"); return -1; }
    if (*(volatile uint32_t *)(uintptr_t)(A_DJ_GETBFXSEL + 8) != GETBFXSEL_W2 ||
        *(volatile uint32_t *)(uintptr_t)(A_DJ_GETBFXSEL + 12) != GETBFXSEL_W3) {
        logmsg("RISER_REFUSED getBeatEffectSelectChannel not stock -- MIC LEVEL as stock"); return -1;
    }
    if (riser_floats(RISER_FS) > RISER_MEM) { logmsg("RISER_REFUSED hall memory too small"); return -1; }
    g_ceil_db = (float)cfg_int("riser_db", -6, -30, -1);
    g_sel_master = cfg_int("riser_sel", RISER_SEL_MASTER, 0, 15);
    g_fc = (float)cfg_int("riser_hz", (int)RISER_FC, 300, 16000);
    { char v[24];
      if (rrm_cfg("riser_knob", v, sizeof v) && (v[0] == 'h' || v[0] == 'H')) g_use_ch = 0;   /* "hook" */
      g_dbg = rrm_cfg("riser_debug", v, sizeof v) && (v[0] == 'o' || v[0] == 'O' || v[0] == '1' || v[0] == 't' || v[0] == 'T'); }
    riser_init_fc(&g_r, RISER_FS, g_ceil_db, g_fc, g_mem, RISER_MEM);
    if (rrm_bfx_install() != 0 || !rrm_bfx_op_hooked()) {
        logmsg("RISER_REFUSED Beat FX block hook not available -- MIC LEVEL as stock"); return -1;
    }
    rrm_patch p = { MIC_SLOT_TRIM, MIC_ORIG_TRIM, (void *)h_trim, "MicInnards::onEv_Trim (MIC LEVEL)" };
    if (rrm_patch_all(&p, 1) != 0) { logmsg("RISER_REFUSED MIC LEVEL slot not stock -- MIC LEVEL as stock"); return -1; }
    g_mic_off = read_mic() == 0;
    g_sel = read_sel();
    publish();
    rrm_bfx_set_inject(inject);
    g_on = 1;
    logmsg("RISER_READY MIC LEVEL (MIC OFF, Beat FX on MASTER = select %d) = noise wash volume into the master, ceiling %.0f dBFS, "
           "low-cut %.0f Hz, hall max; now mic %s, Beat FX select %d; turn MIC LEVEL to zero once to start", g_sel_master, (double)g_ceil_db, (double)g_fc,
           g_mic_off ? "OFF" : "on", g_sel);
    logmsg("RISER_KNOBSRC %s; MicChannel %s", g_use_ch ? "MicChannel TRIM +192 (*unconfirmed*), hook as a fallback" : "onEv_Trim hook",
           find_micch() ? "found" : "not found yet (the poll thread retries)");
    return 0;
}

static void riser_poll(void)
{
    static int last_mic = -2, last_sel = -100, last_armed = -1;
    static unsigned last_nev, last_bad;
    static long last_knob_ms, last_stat_ms;
    static uint32_t last_live, last_clip, last_resets;
    long now = rrm_now_ms();
    if (g_use_ch) {                                     /* MIC LEVEL from the MicChannel TRIM (+192) */
        void *mc = find_micch();
        if (mc) {
            float f = *(const volatile float *)((char *)mc + IC_TRIM);
            uint32_t fb; memcpy(&fb, &f, 4);
            if (!g_chan_base) {                         /* first read = baseline, not a move */
                g_chan_last = fb; g_chan_base = 1;
                if (g_dbg) logmsg("RISER_DBG MicChannel %p TRIM(+%d) baseline %.3f", mc, (int)IC_TRIM, (double)f);
            } else if (fb != g_chan_last) {             /* the pot moved: synthesise a knob event */
                g_chan_last = fb;
                if (f >= 0.0f && f <= 1.0f) {
                    g_knob_bits = fb; g_known = 1; g_nev++; publish();
                    if (g_dbg) logmsg("RISER_DBG MicChannel TRIM moved -> %.3f", (double)f);
                } else g_bad++;
            }
        }
    }
    int mic = read_mic(), sel = read_sel();
    int off = mic == 0;
    if (off != g_mic_off || sel != g_sel) {
        int was_live = g_mic_off == 1 && g_sel == g_sel_master;
        g_mic_off = off; g_sel = sel;
        publish();
        if (was_live && !(off && sel == g_sel_master)) g_reset = 1;   /* stop and clear the hall */
    }
    if (mic != last_mic || sel != last_sel) {
        logmsg("RISER_STATE mic %d (%s), Beat FX select %d (%s) -> riser %s", mic, off ? "OFF" : "on", sel,
               sel == g_sel_master ? "master" : "not the master", off && sel == g_sel_master ? "LIVE" : "off");
        last_mic = mic; last_sel = sel;
    }
    if (g_armed != last_armed) {
        logmsg("RISER_ARM %s", g_armed ? "MIC LEVEL picked up at zero: live" : "waiting for MIC LEVEL at zero");
        last_armed = g_armed;
    }
    if (g_nev != last_nev && now - last_knob_ms >= 1000) {
        float k; uint32_t kb = g_knob_bits; memcpy(&k, &kb, 4);
        uint32_t tb = g_tgt; float a; memcpy(&a, &tb, 4);
        logmsg("RISER_KNOB level=%.3f -> amount %.3f", (double)k, (double)a);
        last_nev = g_nev; last_knob_ms = now;
    }
    if (now - last_stat_ms >= 10000) {
        if (g_live_blocks != last_live)
            logmsg("RISER_BLOCKS %u blocks with the riser sounding, %u samples softened at the top (10 s); %u resets",
                   g_live_blocks - last_live, g_r.clipped - last_clip, g_resets);
        last_live = g_live_blocks; last_clip = g_r.clipped; last_stat_ms = now;
    }
    if (g_resets != last_resets) { logmsg("RISER_RESET hall cleared (%u so far): the riser stopped while sounding", g_resets); last_resets = g_resets; }
    if (g_bad != last_bad) { logmsg("RISER_ODD %u MIC LEVEL values outside 0..1 ignored", g_bad); last_bad = g_bad; }
}

int rrm_riser_info(float *amount, int *live, int *armed)
{
    if (!g_on) return -1;
    uint32_t tb = g_tgt; memcpy(amount, &tb, 4);
    *live = g_mic_off == 1 && g_sel == g_sel_master; *armed = g_armed;
    return 0;
}

const rrm_module rrm_mod_riser = { "riser", 0, riser_init_mod, riser_poll, 0 };
