/* fxtime.c -- XDJ-RR Mods: free Beat FX TIME on SHIFT + LEVEL/DEPTH (d28).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * The RR engine takes any Beat FX time between each type's min and max
 * (DjEngineIF::setBeatEffectTime), but the RR panel only steps through the beat
 * buttons. The XDJ-RX2 has a TIME knob and a handler for it
 * (MasterInnards::onEv_BeatFxTime, RX2 0x2eda04); the RR lacks the handler, not
 * the engine. This module is that handler, driven
 * by the LEVEL/DEPTH knob while either deck's SHIFT is held:
 *
 *   SHIFT + turn LEVEL/DEPTH = Beat FX time. The knob is absolute (0..1023,
 *   op 5); its movement while SHIFT is held becomes the change. Time types:
 *   x2 per quarter of the knob's travel (the whole travel = x16), at least
 *   1 ms per event, so short times move finely and long ones quickly. Reverb
 *   and Pitch (UI code 3 / 6) step their percent instead (the whole travel =
 *   the type's whole range, at least 1 per event), as the RX2 does.
 *   Clamped to the engine's min / max for the current type.
 *
 * After each change, as the RX2: setBeatEffectTime(ms), the nearest beat button
 * from the RR's own checkBeatGrayOut(ms, step) (dormant on the RR) set with
 * setBeatEffectBeatButton(btn, false) -- false keeps our time and moves only
 * the button, so the stock screen shows the nearest beat (the fallback, always
 * on) -- FX quantize off, and MasterInnards+220 = 12 so the player's status
 * update does not put the old button's time back. The beat arrows, the type
 * switch and a BPM change act as stock afterwards (a BPM change or an arrow
 * press goes back to a beat button's time: *unconfirmed* on the unit).
 *
 * While SHIFT is held the LEVEL/DEPTH events are kept from the player, so the
 * effect level does not move. The level stays where it was until the knob is
 * turned without SHIFT; the player then takes the knob's position (a jump if
 * the knob moved with SHIFT).
 *
 * Readout: the MODS
 * menu's plane shows the time ("312 ms", or "75 %") over the stock beat number
 * while the knob turns and 1.5 s after (src/mods/menu, rrm_menu_readout);
 * not while the menu or the MODS browser is open.
 *
 * Log: FXTIME lines once the knob has rested 1 s (light logging); FXTIME_READY.
 * Engine calls run on the player's message thread, like every other module's.
 * RAM only, nothing saved. Setting: fxtime = on (default) | off.
 */
#include "../../core/rrm.h"
#include "../../platform/input.h"
#include "../menu/menu.h"

#define logmsg rrm_log

typedef int  (*get_fn)(void *dj);
typedef int  (*set_fn)(void *dj, int v);
typedef int  (*setbtn_fn)(void *dj, int btn, int apply_time);
typedef int  (*gray_fn)(void *mi, long ms, long step);
typedef void *(*msg_fn)(void *arg);
typedef void *(*callonmsg_fn)(void *mm, msg_fn fn, void *arg);

static int g_on;
static volatile int g_shift[3];               /* SHIFT per key channel (key thread) */
static volatile int g_last_raw = -1;          /* last LEVEL/DEPTH value seen (any SHIFT state) */
static volatile int32_t g_acc;                /* knob movement not applied yet (key thread adds, message thread takes) */
static volatile unsigned g_events, g_held;
/* for the log (message thread writes, poll thread reads) */
static volatile long g_last_ms;
static volatile int g_from = -1, g_to = -1, g_pct, g_btn = -1, g_btn_was = -1, g_q = -1, g_steps, g_type = -1;
static volatile int g_logged = 1;

static const char *btn_name(int b)
{
    static const char *const N[12] = { "1/16", "1/8", "1/4", "1/2", "3/4", "1", "2", "4", "8", "16", "32", "64" };
    return b >= 0 && b < 12 ? N[b] : "?";
}

static void *find_mi(void)
{
    void *mgr = *(void **)(uintptr_t)(A_UIOBJMGR_HOLDER + 0x110);
    if (!mgr) return NULL;
    void *mixer = *(void **)((char *)mgr + 0xe4);
    if (!mixer) return NULL;
    void *mi = *(void **)((char *)mixer + 0xa0);
    if (!mi || *(uint32_t *)mi != MSI_VPTR) return NULL;
    return mi;
}

/* the new value for a knob movement d (raw units, +-1023) */
static int rrm_fxtime_step(int cur, int d, int lo, int hi, int pct)
{
    if (!d) return cur;
    long n;
    if (pct) {
        n = cur + (long)d * (hi - lo) / 1023;
        if (n == cur) n = cur + (d > 0 ? 1 : -1);
    } else {
        double f = 1.0, x = d / 256.0;            /* 2^x without libm's exp2 (glibc 2.13 has it, keep it plain) */
        int neg = x < 0; if (neg) x = -x;
        while (x >= 1.0) { f *= 2.0; x -= 1.0; }
        f *= 1.0 + x * (0.6931472 + x * (0.2402265 + x * 0.0555041));
        if (neg) f = 1.0 / f;
        n = (long)(cur * f + 0.5);
        if (n == cur) n = cur + (d > 0 ? 1 : -1);
    }
    if (n < lo) n = lo;
    if (n > hi) n = hi;
    return (int)n;
}

/* message thread: apply what the knob moved */
static void *msg_apply(void *arg)
{
    (void)arg;
    void *dj = rrm_dj(), *mi = find_mi();
    int32_t d = __atomic_exchange_n(&g_acc, 0, __ATOMIC_ACQ_REL);
    if (!dj || !mi || !d) return NULL;
    int code = (int)U32(mi, MI_CODE), pct = code == 3 || code == 6;
    int cur, lo, hi, now;
    if (pct) {
        cur = CALL(get_fn, A_DJ_GETPCT)(dj); hi = CALL(get_fn, A_DJ_GETBFXMAXP)(dj); lo = CALL(get_fn, A_DJ_GETBFXMINP)(dj);
        if (lo > hi) return NULL;
        int n = rrm_fxtime_step(cur, d, lo, hi, 1);
        if (n == cur) { g_last_ms = rrm_now_ms(); return NULL; }   /* at the end already: no change (RX2) */
        CALL(set_fn, A_DJ_SETPCT)(dj, n);
        now = CALL(get_fn, A_DJ_GETPCT)(dj);
    } else {
        cur = CALL(get_fn, A_DJ_GETBFXTIME)(dj); hi = CALL(get_fn, A_DJ_GETBFXMAXT)(dj); lo = CALL(get_fn, A_DJ_GETBFXMINT)(dj);
        if (lo < 0 || lo > hi) return NULL;
        int n = rrm_fxtime_step(cur, d, lo, hi, 0);
        if (n == cur) { g_last_ms = rrm_now_ms(); return NULL; }
        CALL(set_fn, A_DJ_SETBFXTIME)(dj, n);
        int btn = CALL(gray_fn, MI_GRAYOUT2)(mi, n, d);
        int was = CALL(get_fn, A_DJ_GETBFXBTN)(dj);
        if (btn >= 0 && btn < 12 && btn != was) CALL(setbtn_fn, A_DJ_SETBFXBTN)(dj, btn, 0);
        CALL(set_fn, A_DJ_SETQ)(dj, 0);
        U32(mi, MI_BTN_HOLD) = MI_BTN_FREE;
        now = CALL(get_fn, A_DJ_GETBFXTIME)(dj);
        if (g_logged) g_btn_was = was;
        g_btn = CALL(get_fn, A_DJ_GETBFXBTN)(dj);
        g_q = (CALL(get_fn, A_DJ_ISBFXQ)(dj) & 0xff) != 0;
    }
    if (g_logged) { g_from = cur; g_steps = 0; g_logged = 0; }
    g_to = now; g_pct = pct; g_type = code; g_steps++;
    g_last_ms = rrm_now_ms();
    rrm_menu_readout(now, pct);
    return NULL;
}

/* key thread (KeyManager::onKey, before stock): 1 = held back from the player */
static int fxt_key(unsigned id, unsigned ch, unsigned op, const uint8_t *b)
{
    if (id == RRP_KEY_SHIFT) { rrp_shift_track(g_shift, ch, op); return 0; }
    if (id != RRP_KEY_LVDEPTH || !b) return 0;
    int raw = (int)(*(const int32_t *)(b + 12) & 0x3ff);
    int last = g_last_raw;
    g_last_raw = raw;
    if (!(g_shift[1] || g_shift[2])) return 0;
    g_held++;
    if (last < 0 || raw == last) return 1;
    __atomic_add_fetch(&g_acc, raw - last, __ATOMIC_ACQ_REL);
    g_events++;
    void *mm = *(void **)(uintptr_t)A_MM_INSTANCE;
    if (mm) CALL(callonmsg_fn, A_MM_CALLONMSG)(mm, msg_apply, NULL);
    return 1;                                    /* the level does not move with SHIFT */
}

/* poll thread: one line once the knob has rested 1 s */
static void fxt_poll(void)
{
    long t = g_last_ms;
    if (g_logged || !t || rrm_now_ms() - t < 1000) return;
    g_logged = 1;
    static const char *const T[8] = { "Delay", "Echo", "Spiral", "Reverb", "Trans", "Flanger", "Pitch", "Roll" };
    int ty = g_type; const char *tn = ty >= 0 && ty < 8 ? T[ty] : "?";
    if (g_pct)
        logmsg("FXTIME %s %d %% (was %d %%), %d changes; %u knob events kept from the player so far",
               tn, g_to, g_from, g_steps, g_held);
    else
        logmsg("FXTIME %s %d ms (was %d ms), %d changes; beat button %s (was %s), FX quantize %s; %u knob events kept from the player so far",
               tn, g_to, g_from, g_steps, btn_name(g_btn), btn_name(g_btn_was), g_q < 0 ? "?" : g_q ? "ON" : "OFF", g_held);
}

static int words_ok(uint32_t a, uint32_t w2, uint32_t w3)
{
    return *(const volatile uint32_t *)(uintptr_t)(a + 8) == w2 && *(const volatile uint32_t *)(uintptr_t)(a + 12) == w3;
}

static int fxt_init(void)
{
    if (!rrm_dj()) { logmsg("FXTIME_REFUSED no DjEngineIF"); return -1; }
    int ok = words_ok(A_DJ_SETBFXTIME, BFX_SET_W2, BFX_SET_W3) && words_ok(A_DJ_SETPCT, BFX_SET_W2, BFX_SET_W3) &&
             words_ok(A_DJ_SETQ, BFX_SET_W2, BFX_SET_W3) && words_ok(A_DJ_SETBFXBTN, BFX_SETBTN_W2, BFX_SETBTN_W3) &&
             words_ok(A_DJ_GETBFXTIME, BFX_GET_W2, BFX_GET_W3) && words_ok(A_DJ_GETBFXMAXT, BFX_GET_W2, BFX_GET_W3) &&
             words_ok(A_DJ_GETBFXMINT, BFX_GET_W2, BFX_GET_W3) && words_ok(A_DJ_GETBFXBTN, BFX_GET_W2, BFX_GET_W3) &&
             words_ok(A_DJ_GETPCT, BFX_GET_W2, BFX_GET_W3) && words_ok(A_DJ_GETBFXMAXP, BFX_GET_W2, BFX_GET_W3) &&
             words_ok(A_DJ_GETBFXMINP, BFX_GET_W2, BFX_GET_W3) && words_ok(A_DJ_ISBFXQ, BFX_GET_W2, BFX_GET_W3) &&
             words_ok(MI_GRAYOUT2, MI_GRAYOUT2_W2, MI_GRAYOUT2_W3);
    if (!ok) { logmsg("FXTIME_REFUSED engine calls not stock -- no free Beat FX time"); return -1; }
    if (!find_mi()) { logmsg("FXTIME_REFUSED MasterInnards not found -- no free Beat FX time"); return -1; }
    if (rrm_onkey_install() != 0) { logmsg("FXTIME_REFUSED KeyManager::onKey not stock -- no free Beat FX time"); return -1; }
    rrm_onkey_subscribe(fxt_key);
    g_on = 1;
    logmsg("FXTIME_READY SHIFT + LEVEL/DEPTH = Beat FX time (x16 over the knob's travel; Reverb / Pitch: %%); nearest beat button on the stock screen; ms readout %s",
           rrm_menu_readout_ok() ? "on the MODS menu plane" : "off (menu not running)");
    return 0;
}

const rrm_module rrm_mod_fxtime = { "fxtime", 1, fxt_init, fxt_poll, 0 };
