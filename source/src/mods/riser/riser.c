/* riser.c -- RISER module of XDJ-RR Mods: a noise wash with its own hall + tremolo (a self-made
 * "Revolo", after TEILE's Teil2), on the two free mic tone knobs, into the master.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Settings:  riser = on             (default off)
 *            riser_knob = hi         (hi = volume on MIC EQ HI, tremolo on MIC EQ LOW [default];
 *                                     lo = the two swapped)
 *            riser_trem_shape = soft (soft = smooth wobble [default]; hard = square gate/stutter)
 *            riser_trem_hz = 24      (2..40: the tremolo rate at the top of the knob)
 *            riser_db = -6           (-30..-1: the wash's own peak ceiling in dBFS)
 *            riser_hz = 1000         (300..16000: the fixed low-cut, the colour of the wash)
 *            riser_sel = 5           (the Beat FX select value of the MASTER position; *unconfirmed*)
 *            riser_debug = on        (logs the knob values it reads)
 *
 * The knobs: the physical MIC LEVEL pot is analog on the XDJ-RR -- the firmware never sees it
 * (confirmed on the unit, PR #10). The two mic tone knobs, MIC EQ HI and MIC EQ LOW, DO send
 * digital events, and keep sending them with the MIC switch OFF (fxeq uses them that way). So the
 * riser rides both: one is the wash VOLUME, the other the tremolo SPEED (riser_knob swaps them). It
 * hooks their events (MicInnards::onEv_EqHi / onEv_EqLow), calls stock first (so they still do mic
 * EQ while the mic is on) and keeps the values. fxeq uses the same two knobs, so riser and fxeq
 * cannot both be on: with fxeq on, the knobs are taken and the riser refuses.
 *
 * It plays while the MIC switch is OFF, the Beat FX channel switch is on MASTER, and the Beat FX
 * ON button is lit. The wash is a white-noise wash into the master, independent of the decks and
 * whether a track plays; the volume knob sets its level, the tremolo knob pulses it (off at the
 * bottom, faster/deeper as you turn up) -- the pulse is on the wash (noise + hall) only, never on
 * the music. Echo / Delay / Flanger / Reverb keep working in parallel on their own knob.
 *
 * The Beat FX ON button is the on/off: turn it off and the wash stops but the hall RINGS OUT
 * (the tremolo fades out too, so the tail is smooth). DSP: riser_dsp.h.
 *
 * Where the sound goes in: the core's Beat FX block hook (rrm_bfx_set_inject), on the Beat FX
 * channel's buffer before the stock operateBeatEffect; the riser adds only while that channel is
 * the master (select = riser_sel). With Beat FX ON the wash goes through the stock Beat FX too.
 *
 * Safety:
 *   - pickup: after loading and after each MIC OFF the volume knob does nothing until it has been
 *     turned fully down once, so a knob left up never starts the noise by surprise;
 *   - button off: the hall rings out (safe: still on the master);
 *   - MIC ON or the Beat FX switch off MASTER: the riser stops and its hall is cleared within one
 *     poll (250 ms), so nothing ever lands on a deck channel;
 *   - its own ceiling (riser_db) and a soft clip of the sum above 0.95 while it sounds.
 *
 * Hooks: MicInnards::onEv_EqHi and onEv_EqLow (stock first, values kept) and the core's Beat FX
 * hook. All stock-checked. Beat FX ON is read through rrm_beatfx_on() (the live panel state, works
 * with rrfx off). Audio thread: no locks, no allocation, no log, no firmware calls.
 */
#include "../../core/rrm.h"
#include "riser.h"
#include "riser_dsp.h"
#define logmsg rrm_log

int rrm_beatfx_on(void);   /* rrfx.c: Beat FX ON/OFF as the panel shows it (1 on, 0 off, -1 unknown) */

typedef int (*fn_micf)(void *mi, uint32_t v);
typedef int (*fn_getvalid)(void *dj, int ch);
typedef int (*fn_getsel)(void *dj);

#define RISER_MEM 30000                                 /* floats; riser_floats(44100) = 27312 */
static float g_mem[RISER_MEM];
static riser_t g_r;
static volatile int g_on, g_armed, g_vol_known, g_trem_known, g_mic_off = -1, g_sel = -1,
                    g_sel_master = RISER_SEL_MASTER, g_bfx = -1, g_reset;
static volatile uint32_t g_vol_bits, g_trem_bits, g_tgt, g_trate_bits, g_tdepth_bits, g_nev, g_bad;
static volatile uint32_t g_inj, g_live_blocks, g_resets;
static float g_ceil_db = -6.0f, g_fc = RISER_FC, g_trem_max = RISER_TREM_MAXHZ;
static int g_dbg, g_hard;

/* The two mic tone knobs: one is the wash volume, the other the tremolo speed (riser_knob swaps). */
static uint32_t g_vol_slot = MIC_SLOT_EQHI, g_vol_orig = MIC_ORIG_EQHI,
                g_trem_slot = MIC_SLOT_EQLOW, g_trem_orig = MIC_ORIG_EQLOW;
static const char *g_vol_name = "MIC EQ HI", *g_trem_name = "MIC EQ LOW";

/* tremolo knob (0..1) -> rate (Hz) and depth (0..1): off in a dead zone, then faster and deeper */
static void trem_map(float L, float *rate, float *depth)
{
    if (!(L > 0.03f)) { *rate = 0.0f; *depth = 0.0f; return; }
    float t = cfx_clamp((L - 0.03f) / 0.97f, 0.0f, 1.0f);
    *rate = RISER_TREM_MINHZ + t * (g_trem_max - RISER_TREM_MINHZ);
    *depth = 0.30f + 0.60f * t;
}

/* --------------------------------- audio --------------------------------- */
static void inject(float *music, int n)
{
    if (!g_on) return;
    g_inj++;
    if (g_reset) {                                      /* asked by the poll thread: clear the hall */
        riser_init_fc(&g_r, RISER_FS, g_ceil_db, g_fc, g_mem, RISER_MEM);
        g_reset = 0; g_resets++;
    }
    if (g_mic_off != 1 || g_sel != g_sel_master) return;   /* not on master: leave the block alone */
    uint32_t ab = g_tgt, rb = g_trate_bits, db = g_tdepth_bits;
    float a, rate, dep; memcpy(&a, &ab, 4); memcpy(&rate, &rb, 4); memcpy(&dep, &db, 4);
    riser_set(&g_r, a);
    riser_set_trem(&g_r, rate, dep, g_hard);
    if (riser_process(&g_r, music, n)) g_live_blocks++;
}

/* --------------------------------- knobs --------------------------------- */
static void publish(void)                               /* any thread: store only */
{
    float vk; uint32_t vb = g_vol_bits; memcpy(&vk, &vb, 4);
    float tk; uint32_t tb = g_trem_bits; memcpy(&tk, &tb, 4);
    int on_master = g_mic_off == 1 && g_sel == g_sel_master;
    int engaged = on_master && g_bfx != 0;              /* Beat FX ON (or unknown) gates the wash */
    if (g_mic_off != 1) g_armed = 0;
    else if (!g_armed && g_vol_known && riser_amount(vk) == 0.0f) g_armed = 1;   /* pickup: volume fully down once */
    int active = engaged && g_armed && g_vol_known;
    float a = active ? riser_amount(vk) : 0.0f;         /* button off / not armed -> 0, the hall rings out */
    float rate = 0.0f, depth = 0.0f;
    if (g_trem_known) trem_map(tk, &rate, &depth);
    if (!active) depth = 0.0f;                           /* ring out smoothly: no pulsing on the tail */
    uint32_t ua, ur, ud; memcpy(&ua, &a, 4); memcpy(&ur, &rate, 4); memcpy(&ud, &depth, 4);
    __atomic_store_n(&g_trate_bits, ur, __ATOMIC_RELEASE);
    __atomic_store_n(&g_tdepth_bits, ud, __ATOMIC_RELEASE);
    __atomic_store_n(&g_tgt, ua, __ATOMIC_RELEASE);
}
static int h_vol(void *mi, uint32_t v)                  /* the volume knob's onEv */
{
    int r = CALL(fn_micf, g_vol_orig)(mi, v);
    float f; memcpy(&f, &v, 4);
    if (f >= 0.0f && f <= 1.0f) { g_vol_bits = v; g_vol_known = 1; } else g_bad++;
    g_nev++; publish();
    if (g_dbg) { static long t; long n = rrm_now_ms(); if (n - t >= 250) { t = n; logmsg("RISER_DBG %s vol = %.3f", g_vol_name, (double)f); } }
    return r;
}
static int h_trem(void *mi, uint32_t v)                 /* the tremolo knob's onEv */
{
    int r = CALL(fn_micf, g_trem_orig)(mi, v);
    float f; memcpy(&f, &v, 4);
    if (f >= 0.0f && f <= 1.0f) { g_trem_bits = v; g_trem_known = 1; } else g_bad++;
    g_nev++; publish();
    if (g_dbg) { static long t; long n = rrm_now_ms(); if (n - t >= 250) { t = n; logmsg("RISER_DBG %s trem = %.3f", g_trem_name, (double)f); } }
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

/* --------------------------------- module -------------------------------- */
static int riser_init_mod(void)
{
    if (!rrm_dj()) { logmsg("RISER_REFUSED no DjEngineIF -- mic knobs as stock"); return -1; }
    if (*(volatile uint32_t *)(uintptr_t)(A_DJ_GETBFXSEL + 8) != GETBFXSEL_W2 ||
        *(volatile uint32_t *)(uintptr_t)(A_DJ_GETBFXSEL + 12) != GETBFXSEL_W3) {
        logmsg("RISER_REFUSED getBeatEffectSelectChannel not stock -- mic knobs as stock"); return -1;
    }
    if (riser_floats(RISER_FS) > RISER_MEM) { logmsg("RISER_REFUSED hall memory too small"); return -1; }
    g_ceil_db = (float)cfg_int("riser_db", -6, -30, -1);
    g_sel_master = cfg_int("riser_sel", RISER_SEL_MASTER, 0, 15);
    g_fc = (float)cfg_int("riser_hz", (int)RISER_FC, 300, 16000);
    g_trem_max = (float)cfg_int("riser_trem_hz", (int)RISER_TREM_MAXHZ, 2, 40);
    { char v[24];
      if (rrm_cfg("riser_knob", v, sizeof v) && (v[0] == 'l' || v[0] == 'L')) {   /* lo: swap the two knobs */
          g_vol_slot = MIC_SLOT_EQLOW; g_vol_orig = MIC_ORIG_EQLOW; g_vol_name = "MIC EQ LOW";
          g_trem_slot = MIC_SLOT_EQHI; g_trem_orig = MIC_ORIG_EQHI; g_trem_name = "MIC EQ HI";
      }
      g_hard = rrm_cfg("riser_trem_shape", v, sizeof v) && (v[0] == 'h' || v[0] == 'H');   /* hard = square */
      g_dbg = rrm_cfg("riser_debug", v, sizeof v) && (v[0] == 'o' || v[0] == 'O' || v[0] == '1' || v[0] == 't' || v[0] == 'T'); }
    riser_init_fc(&g_r, RISER_FS, g_ceil_db, g_fc, g_mem, RISER_MEM);
    if (rrm_bfx_install() != 0 || !rrm_bfx_op_hooked()) {
        logmsg("RISER_REFUSED Beat FX block hook not available -- mic knobs as stock"); return -1;
    }
    rrm_patch p[2] = { { g_vol_slot, g_vol_orig, (void *)h_vol, g_vol_name },
                       { g_trem_slot, g_trem_orig, (void *)h_trem, g_trem_name } };
    if (rrm_patch_all(p, 2) != 0) {
        logmsg("RISER_REFUSED mic EQ knobs not stock (fxeq may hold them) -- mic knobs as stock"); return -1;
    }
    g_mic_off = read_mic() == 0;
    g_sel = read_sel();
    g_bfx = rrm_beatfx_on();
    publish();
    rrm_bfx_set_inject(inject);
    g_on = 1;
    logmsg("RISER_READY wash volume on %s, tremolo on %s (%s); MIC OFF + Beat FX on MASTER (select %d) + Beat FX ON; "
           "ceiling %.0f dBFS, low-cut %.0f Hz; now mic %s, select %d, Beat FX %s; turn %s fully down once to start",
           g_vol_name, g_trem_name, g_hard ? "hard" : "soft", g_sel_master, (double)g_ceil_db, (double)g_fc,
           g_mic_off ? "OFF" : "on", g_sel, g_bfx > 0 ? "ON" : g_bfx == 0 ? "off" : "?", g_vol_name);
    logmsg("RISER_KNOBSRC volume=%s tremolo=%s via onEv hooks; Beat FX ON gates it (MIC LEVEL is analog, not readable)",
           g_vol_name, g_trem_name);
    return 0;
}

static void riser_poll(void)
{
    static int last_mic = -2, last_sel = -100, last_bfx = -2, last_armed = -1;
    static unsigned last_nev, last_bad;
    static long last_knob_ms, last_stat_ms;
    static uint32_t last_live, last_clip, last_resets;
    long now = rrm_now_ms();
    int mic = read_mic(), sel = read_sel(), bfx = rrm_beatfx_on();
    int off = mic == 0;
    if (off != g_mic_off || sel != g_sel || bfx != g_bfx) {
        int was_master = g_mic_off == 1 && g_sel == g_sel_master;
        g_mic_off = off; g_sel = sel; g_bfx = bfx;
        publish();
        int now_master = off && sel == g_sel_master;
        if (was_master && !now_master) g_reset = 1;        /* left master / mic on: clear (never bleed to a deck) */
    }                                                      /* button off while on master: no reset -> hall rings out */
    if (mic != last_mic || sel != last_sel || bfx != last_bfx) {
        int on_master = off && sel == g_sel_master;
        logmsg("RISER_STATE mic %d (%s), Beat FX select %d (%s), Beat FX %s -> revolo %s", mic, off ? "OFF" : "on", sel,
               sel == g_sel_master ? "master" : "not the master", bfx > 0 ? "ON" : bfx == 0 ? "off" : "?",
               on_master && bfx != 0 ? "LIVE" : on_master ? "ringing out" : "off");
        last_mic = mic; last_sel = sel; last_bfx = bfx;
    }
    if (g_armed != last_armed) {
        logmsg("RISER_ARM %s", g_armed ? "volume knob picked up fully down: ready" : "waiting for the volume knob fully down");
        last_armed = g_armed;
    }
    if (g_nev != last_nev && now - last_knob_ms >= 1000) {
        float vk; uint32_t vb = g_vol_bits; memcpy(&vk, &vb, 4);
        float tk; uint32_t tb = g_trem_bits; memcpy(&tk, &tb, 4);
        uint32_t ab = g_tgt, rb = g_trate_bits, db = g_tdepth_bits; float a, rate, dep;
        memcpy(&a, &ab, 4); memcpy(&rate, &rb, 4); memcpy(&dep, &db, 4);
        logmsg("RISER_KNOB vol=%.3f -> amount %.3f; trem=%.3f -> %.1f Hz depth %.2f", (double)vk, (double)a, (double)tk, (double)rate, (double)dep);
        last_nev = g_nev; last_knob_ms = now;
    }
    if (now - last_stat_ms >= 10000) {
        if (g_live_blocks != last_live)
            logmsg("RISER_BLOCKS %u blocks with the wash sounding, %u samples softened at the top (10 s); %u resets",
                   g_live_blocks - last_live, g_r.clipped - last_clip, g_resets);
        last_live = g_live_blocks; last_clip = g_r.clipped; last_stat_ms = now;
    }
    if (g_resets != last_resets) { logmsg("RISER_RESET hall cleared (%u so far): left the master while sounding", g_resets); last_resets = g_resets; }
    if (g_bad != last_bad) { logmsg("RISER_ODD %u knob values outside 0..1 ignored", g_bad); last_bad = g_bad; }
}

int rrm_riser_info(float *amount, int *live, int *armed)
{
    if (!g_on) return -1;
    uint32_t tb = g_tgt; memcpy(amount, &tb, 4);
    *live = g_mic_off == 1 && g_sel == g_sel_master && g_bfx != 0; *armed = g_armed;
    return 0;
}

const rrm_module rrm_mod_riser = { "riser", 0, riser_init_mod, riser_poll, 0 };
