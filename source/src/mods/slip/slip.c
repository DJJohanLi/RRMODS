/* slip.c -- XDJ-RR Mods: slip reverse probe (d24 step 6).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * A probe, not a feature. The RR's own player engine has
 * slip mode, the background playhead and slip reverse (reverse with slip on:
 * normal play goes on underneath, and it ends by itself after 8 beats or when
 * reverse goes off, with Pioneer's crossfade back). The RR panel has no REV or
 * SLIP key code, so nothing calls them (CODE). This module
 * calls them from the MODS menu and logs what the engine reports back:
 *
 *   MODS menu "Slip probe": PUSH, TURN to one of four actions, PUSH to run it
 *   (the item stays in its chooser, so PUSH again repeats; BACK leaves):
 *     D1 SLIP / D2 SLIP  DjEngineIF::setSlipMode(ch, !isSlipModeOn(ch))
 *     D1 REV  / D2 REV   DjEngineIF::setReverse(ch, !getReverse(ch))
 *   Both run on the player's message thread (callFunctionOnMessageThread),
 *   like every other engine call from the menu.
 *
 *   Log, on change only (poll thread, 250 ms): SLIP_STATE per deck with slip
 *   mode, slipping and reverse; SLIP_REV_END when a reverse started here ends,
 *   with its length and what 8 beats are at the deck BPM (to 250 ms).
 *
 *   Control input, log only (no behaviour): SLIP_KEY lines for VINYL presses
 *   with that deck's SHIFT held, once as KeyManager::onKey sees them and once
 *   if they reach PlayerInnards::onKey_Vinyl (inline hook, calls stock, which
 *   still toggles vinyl mode: stock has no SHIFT check). Plain VINYL presses
 *   are counted in SLIP_STAT.
 *   d25: also, from the key stream, SHIFT
 *   down / up on each channel, and DELETE, MEMORY and VINYL press / release with
 *   that deck's SHIFT state (SLIP_KEY lines: human presses only, holds skipped);
 *   the AUX and LEVEL/DEPTH knobs are counted with the SHIFT state of both decks
 *   and summed in SLIP_KNOB at most once a second while they turn (none = the
 *   key stream does not see them). Nothing is held back: stock acts as before.
 *
 * d26: the slip CONTROLS, module `slip`, separate from the
 * probe (`slipprobe`); either can run without the other:
 *   SHIFT + MEMORY  = SLIP on / off for that deck (press).
 *   SHIFT + DELETE  = REV, as the XDJ-RX2's REV key: the press toggles reverse;
 *                     with SLIP on, letting go turns it off again (hold to
 *                     reverse, then the deck jumps to where the track would be;
 *                     the engine also ends it by itself after 8 beats).
 *   SHIFT + AUX     = vinyl brake / spin-up time for the deck(s) whose SHIFT is
 *                     held: DjEngineIF::setVinylSpeedAdjustValue(ch, v), v = AUX
 *                     (0..1023) >> 2 = 0..255 (as the RX2's TOUCH/RELEASE knob);
 *                     0 = instant (stock), 128 about 0.33 s, 255 about 5.5 s for a
 *                     full stop or start. Set at power-on
 *                     to 0 by the player; not saved.
 *                     d42: the time asked shows for 1.5 s on the MODS menu
 *                     readout plane ("BRAKE D1" over "330 ms"), as the Deck
 *                     settings page writes it; the log keeps the read-back value.
 * While SHIFT is held these keys and the AUX knob are held back from the player
 * (stock would delete / store a memory cue, and AUX would move the PARAMETER);
 * the release of a key whose press was taken is held back too. SHIFT + VINYL
 * stays stock. Engine calls run on the message thread, like the menu's.
 * RAM only: a power-off is stock (slip mode and reverse are not saved by the
 * player as far as the code shows, *unconfirmed*).
 *
 * d27, with `slip` on:
 *   SLIP back on after a load: the player turns slip mode off on every load
 *   (eventLoadFile -> setSlipMode, HW d24 / d26). The deck's wish is what SHIFT +
 *   MEMORY last left it at; while it is on and the deck loads (load record state 7),
 *   slip mode is set on again (setSlipMode(ch, 1), read back) 1 s after the player
 *   dropped it and once more when the load settles (state 18) if it was dropped
 *   again; at most 3 tries per load, then the deck's load is done. MODS menu "Deck
 *   settings" > "SLIP after load" ON / OFF (setting slipkeep, default on).
 *   Hidden UTILITY settings, "Deck settings":
 *   Brake mode (TOUCH & RELEASE / TOUCH / RELEASE, setVinylSpeedAdjustMode on both
 *   decks, like the RX2's UTILITY line), Brake D1 / D2 (the d26 value, shown as
 *   Pioneer's own ramp time from INV_TIME_TBL_), Needle Lock (LOCK / UNLOCK, setting
 *   needlelock, default on; stored for needle search, postponed in d28). Not saved.
 *   Probe label fix: a DELETE / MEMORY release after SHIFT went up, whose press the
 *   controls took, is labelled as theirs.
 *
 * Settings: slipprobe = on | off (default off; test packages only);
 *           slip = on | off (d26, default off; on in the settings template);
 *           slipkeep = on | off (d27, default on); needlelock = on | off (d27, default on).
 */
#include "../../core/rrm.h"
#include "../../platform/input.h"
#include "../../platform/decks.h"
#include "slip.h"
#include "../menu/menu.h"
#include "../param/param.h"

#define logmsg rrm_log

typedef void (*dj_set_fn)(void *dj, int ch, int on);
typedef int (*dj_get_fn)(void *dj, int ch);
typedef void *(*msg_fn)(void *arg);
typedef void *(*callonmsg_fn)(void *mm, msg_fn fn, void *arg);
typedef int (*vinyl_fn)(void *pi, const void *key);

static int g_on;                              /* module installed */
static volatile int g_st[2][3];               /* per deck: slip mode, slipping, reverse (poll thread) */
static int g_last[2][3] = { { -1, -1, -1 }, { -1, -1, -1 } };
static volatile long g_rev_start[2];          /* ms when a reverse started from the menu (0 none) */
static volatile int g_rev_slip[2];            /* slip mode was on at that moment */
static volatile int g_shift[3];               /* SHIFT per key channel 1 / 2 (key thread) */
static volatile unsigned g_vinyl_plain, g_vinyl_shift, g_vinyl_reach, g_vinyl_reach_shift;
/* d25: knob events seen by KeyManager::onKey: [0] AUX, [1] LEVEL/DEPTH; all / with deck 1 / deck 2 SHIFT held */
static volatile unsigned g_knob[2][3];
static volatile int g_knob_v[2];
static vinyl_fn g_vinyl_orig;
static int g_vinyl_hooked;
static int g_ctl;                             /* d26: module `slip` (the controls) installed */

/* ------------------------------ engine calls ------------------------------ */
static int words_ok(uint32_t a, uint32_t w2, uint32_t w3)
{
    return *(const volatile uint32_t *)(uintptr_t)(a + 8) == w2 && *(const volatile uint32_t *)(uintptr_t)(a + 12) == w3;
}
static int get(uint32_t fn, int ch)
{
    void *dj = rrm_dj();
    return dj ? (CALL(dj_get_fn, fn)(dj, ch) & 0xff) != 0 : -1;
}

/* message thread: one action (0 D1 SLIP, 1 D1 REV, 2 D2 SLIP, 3 D2 REV) */
static void *msg_action(void *arg)
{
    int a = (int)(intptr_t)arg, ch = a >> 1, rev = a & 1;
    void *dj = rrm_dj();
    if (!dj) return NULL;
    if (!rev) {
        int was = (CALL(dj_get_fn, A_DJ_ISSLIPMODEON)(dj, ch) & 0xff) != 0;
        CALL(dj_set_fn, A_DJ_SETSLIPMODE)(dj, ch, !was);
        int now = (CALL(dj_get_fn, A_DJ_ISSLIPMODEON)(dj, ch) & 0xff) != 0;
        logmsg("SLIP_SET deck %d slip mode %s -> %s (read back)", ch + 1, was ? "ON" : "OFF", now ? "ON" : "OFF");
    } else {
        int was = (CALL(dj_get_fn, A_DJ_GETREVERSE)(dj, ch) & 0xff) != 0;
        int slip = (CALL(dj_get_fn, A_DJ_ISSLIPMODEON)(dj, ch) & 0xff) != 0;
        if (!was) { g_rev_slip[ch] = slip; g_rev_start[ch] = rrm_now_ms(); }
        CALL(dj_set_fn, A_DJ_SETREVERSE)(dj, ch, !was);
        int now = (CALL(dj_get_fn, A_DJ_GETREVERSE)(dj, ch) & 0xff) != 0;
        int sl = (CALL(dj_get_fn, A_DJ_ISSLIPPING)(dj, ch) & 0xff) != 0;
        logmsg("SLIP_SET deck %d reverse %s -> %s (read back), slip mode %s, slipping %d",
               ch + 1, was ? "ON" : "OFF", now ? "ON" : "OFF", slip ? "ON" : "OFF", sl);
    }
    return NULL;
}

/* ------------------------------ menu interface ---------------------------- */
int rrm_slip_info(int st[2][3])
{
    if (!g_on) return -1;
    for (int d = 0; d < 2; d++) for (int k = 0; k < 3; k++) st[d][k] = g_st[d][k];
    return 0;
}
const char *rrm_slip_name(int a)
{
    static const char *const N[4] = { "D1 SLIP", "D1 REV", "D2 SLIP", "D2 REV" };
    return a >= 0 && a < 4 ? N[a] : "?";
}
int rrm_slip_action(int a)
{
    if (!g_on || a < 0 || a > 3) return -1;
    void *mm = *(void **)(uintptr_t)A_MM_INSTANCE;
    if (!mm) { logmsg("SLIP_REFUSED no MessageManager"); return -1; }
    logmsg("SLIP_MENU %s", rrm_slip_name(a));
    CALL(callonmsg_fn, A_MM_CALLONMSG)(mm, msg_action, (void *)(intptr_t)a);
    return 0;
}

/* ------------------------------ control input ----------------------------- */
/* key thread (KeyManager::onKey, before stock); never holds a key */
static int slip_key(unsigned id, unsigned ch, unsigned op, const uint8_t *b)
{
    if (id == RRP_KEY_SHIFT) {
        int was = ch < 3 && g_shift[ch];
        rrp_shift_track(g_shift, ch, op);
        int now = ch < 3 && g_shift[ch];
        if (was != now) logmsg("SLIP_KEY SHIFT ch=%u %s (op %u)", ch, now ? "down" : "up", op);
        return 0;
    }
    if (id == RRP_KEY_AUXLV || id == RRP_KEY_LVDEPTH) {           /* counted, summed by the poll */
        int k = id == RRP_KEY_LVDEPTH;
        g_knob[k][0]++;
        if (g_shift[1]) g_knob[k][1]++;
        if (g_shift[2]) g_knob[k][2]++;
        g_knob_v[k] = b ? *(const int32_t *)(b + 12) : -1;
        return 0;
    }
    if (id != RRP_KEY_VINYL && id != RRP_KEY_CUEDELETE && id != RRP_KEY_CUEMEMORY) return 0;
    if (op == RRP_OP_HOLD) return 0;
    int sh = ch < 3 && g_shift[ch];
    if (id == RRP_KEY_VINYL) {
        if (op == RRP_OP_DOWN) { if (sh) g_vinyl_shift++; else g_vinyl_plain++; }
        if (sh) { logmsg("SLIP_KEY VINYL ch=%u op=%u with SHIFT (KeyManager::onKey; passed on to stock)", ch, op); return 0; }
    }
    /* d26: with the controls on, SHIFT + DELETE / MEMORY are theirs (SLIP_CTL lines), not stock's.
     * d27: so is the release of a press they took, even after SHIFT went up (label fix). */
    static volatile int taken[3][2];
    int k = id == RRP_KEY_CUEMEMORY, theirs = 0;
    if (id != RRP_KEY_VINYL && ch < 3) {
        if (op == RRP_OP_DOWN) taken[ch][k] = theirs = g_ctl && sh;
        else { theirs = taken[ch][k]; if (op == 2 || op == 3) taken[ch][k] = 0; }
    }
    logmsg("SLIP_KEY %s ch=%u op=%u %s (KeyManager::onKey%s)",
           id == RRP_KEY_VINYL ? "VINYL" : id == RRP_KEY_CUEDELETE ? "DELETE" : "MEMORY", ch, op, sh ? "with SHIFT" : "no SHIFT",
           theirs ? (op == RRP_OP_DOWN || sh ? "; the slip controls take it" : "; the slip controls take it (their press, SHIFT already up)")
                  : "; passed on to stock");
    return 0;
}
/* PlayerInnards::onKey_Vinyl: log, then stock (which toggles vinyl mode on a press) */
static int h_vinyl(void *pi, const void *key)
{
    int deck = pi && ((const uint8_t *)pi)[PI_DECK_BYTE] == 2 ? 2 : 1;
    unsigned op = key ? ((const uint8_t *)key)[11] & 0x0f : 99;
    int sh = g_shift[deck];
    g_vinyl_reach++;
    if (sh) {
        g_vinyl_reach_shift++;
        logmsg("SLIP_KEY onKey_Vinyl deck %d op=%u with SHIFT -> stock (toggles vinyl mode on a press)", deck, op);
    }
    return g_vinyl_orig(pi, key);
}

/* ------------------------------ controls (d26) ---------------------------- */
static volatile int g_cshift[3];              /* SHIFT per key channel (the controls' own copy) */
static volatile int g_own[3][2];              /* per channel: [0] DELETE, [1] MEMORY press taken with SHIFT */
static volatile int g_vsa_req[2] = { -1, -1 }, g_vsa_set[2] = { -1, -1 };
static volatile unsigned g_ctl_n[4];          /* SLIP, REV press, REV release, brake calls */
enum { C_SLIP, C_REV_DOWN, C_REV_UP, C_VSA, C_KEEP, C_MODE };
/* d27 */
static volatile int g_wish[2];                /* slip mode as SHIFT + MEMORY last left it */
static volatile int g_keep = 1;               /* SLIP back on after a load */
static volatile int g_needlelock = 1;
static volatile int g_mode_req = -1, g_mode_rb = -1;   /* brake mode asked / read back */
static volatile int g_vsa_rb[2] = { -1, -1 }; /* brake value read back (poll) */
static int g_tbl_ok;                          /* INV_TIME_TBL_ is the stock table */

/* message thread: arg = deck << 4 | action */
static void *msg_ctl(void *arg)
{
    int a = (int)(intptr_t)arg, d = a >> 4, k = a & 15;
    void *dj = rrm_dj();
    if (!dj || d < 0 || d > 1) return NULL;
    int slip = (CALL(dj_get_fn, A_DJ_ISSLIPMODEON)(dj, d) & 0xff) != 0;
    int rev = (CALL(dj_get_fn, A_DJ_GETREVERSE)(dj, d) & 0xff) != 0;
    if (k == C_SLIP) {
        CALL(dj_set_fn, A_DJ_SETSLIPMODE)(dj, d, !slip);
        int now = (CALL(dj_get_fn, A_DJ_ISSLIPMODEON)(dj, d) & 0xff) != 0;
        g_ctl_n[0]++;
        g_wish[d] = now;
        logmsg("SLIP_CTL deck %d SHIFT + MEMORY: slip mode %s -> %s (read back)", d + 1, slip ? "ON" : "OFF", now ? "ON" : "OFF");
    } else if (k == C_REV_DOWN) {
        if (!rev) { g_rev_slip[d] = slip; g_rev_start[d] = rrm_now_ms(); }
        CALL(dj_set_fn, A_DJ_SETREVERSE)(dj, d, !rev);
        int now = (CALL(dj_get_fn, A_DJ_GETREVERSE)(dj, d) & 0xff) != 0;
        g_ctl_n[1]++;
        logmsg("SLIP_CTL deck %d SHIFT + DELETE: reverse %s -> %s (read back), slip mode %s", d + 1,
               rev ? "ON" : "OFF", now ? "ON" : "OFF", slip ? "ON" : "OFF");
    } else if (k == C_REV_UP) {
        if (slip && rev) {                                        /* RX2: with SLIP on, REV is hold-to-reverse */
            CALL(dj_set_fn, A_DJ_SETREVERSE)(dj, d, 0);
            int now = (CALL(dj_get_fn, A_DJ_GETREVERSE)(dj, d) & 0xff) != 0;
            g_ctl_n[2]++;
            logmsg("SLIP_CTL deck %d DELETE let go with slip on: reverse ON -> %s (read back)", d + 1, now ? "ON" : "OFF");
        }
    } else if (k == C_KEEP) {                                     /* d27: after a load */
        if (g_keep && g_wish[d] && !slip) {
            CALL(dj_set_fn, A_DJ_SETSLIPMODE)(dj, d, 1);
            int now = (CALL(dj_get_fn, A_DJ_ISSLIPMODEON)(dj, d) & 0xff) != 0;
            logmsg("SLIP_KEEP deck %d slip mode back on after the load: OFF -> %s (read back)", d + 1, now ? "ON" : "OFF");
        }
    } else if (k == C_MODE) {                                     /* d27: brake mode, both decks */
        static const uint8_t T[3][2] = { { 1, 1 }, { 1, 0 }, { 0, 1 } };
        int m = g_mode_req;
        if (m >= 0 && m <= 2) {
            typedef void (*mode_fn)(void *, int, int, int);
            for (int ch = 0; ch < 2; ch++) CALL(mode_fn, A_DJ_SETVSAMODE)(dj, ch, T[m][0], T[m][1]);
            int rb[2];
            for (int ch = 0; ch < 2; ch++) {
                int t = (CALL(dj_get_fn, A_DJ_GETVSATOUCH)(dj, ch) & 0xff) != 0, r = (CALL(dj_get_fn, A_DJ_GETVSARELEASE)(dj, ch) & 0xff) != 0;
                rb[ch] = t && r ? 0 : t ? 1 : r ? 2 : -1;
            }
            g_mode_rb = rb[0] == rb[1] ? rb[0] : -1;
            logmsg("SLIP_BRAKE_MODE %s on both decks: read back deck 1 %s, deck 2 %s", rrm_brake_mode_name(m),
                   rrm_brake_mode_name(rb[0]), rrm_brake_mode_name(rb[1]));
        }
    } else if (k == C_VSA) {
        int v = g_vsa_req[d];
        if (v >= 0 && v <= 255 && v != g_vsa_set[d]) {
            CALL(dj_set_fn, A_DJ_SETVSAVALUE)(dj, d, v);
            g_vsa_set[d] = CALL(dj_get_fn, A_DJ_GETVSAVALUE)(dj, d);  /* logged by the poll, at most twice a second */
            g_ctl_n[3]++;
        }
    }
    return NULL;
}
static void ctl_post(int d, int k)
{
    void *mm = *(void **)(uintptr_t)A_MM_INSTANCE;
    if (!mm) { logmsg("SLIP_CTL_REFUSED no MessageManager"); return; }
    CALL(callonmsg_fn, A_MM_CALLONMSG)(mm, msg_ctl, (void *)(intptr_t)(d << 4 | k));
}
/* key thread (KeyManager::onKey, before stock): 1 = held back from the player */
static int ctl_key(unsigned id, unsigned ch, unsigned op, const uint8_t *b)
{
    if (id == RRP_KEY_SHIFT) { rrp_shift_track(g_cshift, ch, op); return 0; }
    if (id == RRP_KEY_AUXLV) {
        if (!(g_cshift[1] || g_cshift[2]) || !b) return 0;
        int32_t raw = *(const int32_t *)(b + 12);
        int v = (int)((raw >> 2) & 0xff);
        for (int d = 0; d < 2; d++)
            if (g_cshift[d + 1] && v != g_vsa_req[d]) { g_vsa_req[d] = v; ctl_post(d, C_VSA); }
        rrm_menu_readout_brake((g_cshift[1] ? 1 : 0) | (g_cshift[2] ? 2 : 0), v);   /* d42: the time asked, on the menu plane, on every move */
        rrm_param_away();
        return 1;                                                 /* AUX stays with SHIFT: PARAMETER does not move */
    }
    if ((id != RRP_KEY_CUEDELETE && id != RRP_KEY_CUEMEMORY) || (ch != 1 && ch != 2)) return 0;
    int k = id == RRP_KEY_CUEMEMORY;
    if (op == RRP_OP_DOWN) {
        if (!g_cshift[ch]) return 0;
        g_own[ch][k] = 1;
        ctl_post((int)ch - 1, k ? C_SLIP : C_REV_DOWN);
        return 1;
    }
    if (!g_own[ch][k]) return 0;                                  /* stock's own press: stock's release */
    if (op == 2 || op == 3) {                                     /* release / cancel */
        g_own[ch][k] = 0;
        if (!k) ctl_post((int)ch - 1, C_REV_UP);
    }
    return 1;
}
/* d27: SLIP back on after a load (poll thread, 250 ms) */
static void keep_poll(long now)
{
    static struct { uint32_t st; int loading, tries, slip_was; long drop, at18, last_try; } k[2];
    void *dj = rrm_dj();
    for (int d = 0; d < 2; d++) {
        uint32_t st; int kind; uint32_t id;
        if (!dj || rrp_deck_rec(d, &st, &kind, &id)) continue;
        int slip = (CALL(dj_get_fn, A_DJ_ISSLIPMODEON)(dj, d) & 0xff) != 0;
        if (st == 7 && k[d].st != 7) {
            k[d].loading = g_keep && g_wish[d]; k[d].tries = 0; k[d].drop = 0; k[d].at18 = 0;
            if (k[d].loading) logmsg("SLIP_KEEP deck %d load started with SLIP wanted on", d + 1);
        }
        if (k[d].loading) {
            if (!slip && k[d].slip_was) k[d].drop = now;        /* the player dropped it (again) */
            if (!slip && !k[d].drop) k[d].drop = now;
            if (st == 18 && !k[d].at18) k[d].at18 = now;
            int due = !slip && (now - k[d].drop >= 1000 || (st == 18 && now - k[d].at18 >= 250));
            if (!g_keep || !g_wish[d]) k[d].loading = 0;
            else if (due && k[d].tries < 3 && now - k[d].last_try >= 750) {
                k[d].tries++; k[d].last_try = now;
                ctl_post(d, C_KEEP);
            } else if (st == 18 && k[d].at18 && now - k[d].at18 >= 3000) {
                logmsg("SLIP_KEEP deck %d load done: slip mode %s after %d tries", d + 1, slip ? "ON" : "OFF", k[d].tries);
                k[d].loading = 0;
            } else if (k[d].tries >= 3 && !slip && now - k[d].last_try >= 3000) {
                logmsg("SLIP_KEEP deck %d gave up: slip mode still OFF after 3 tries (load record state %u)", d + 1, st);
                k[d].loading = 0;
            }
        }
        k[d].st = st; k[d].slip_was = slip;
    }
}
static void ctl_poll(void)
{
    static int lv[2] = { -1, -1 };
    static long last;
    long now = rrm_now_ms();
    keep_poll(now);
    {
        void *dj = rrm_dj();
        if (dj) for (int d = 0; d < 2; d++) g_vsa_rb[d] = CALL(dj_get_fn, A_DJ_GETVSAVALUE)(dj, d);
        if (dj && g_mode_rb < 0 && g_mode_req < 0) {                 /* the RR's stored mode, once */
            int t = (CALL(dj_get_fn, A_DJ_GETVSATOUCH)(dj, 0) & 0xff) != 0, r = (CALL(dj_get_fn, A_DJ_GETVSARELEASE)(dj, 0) & 0xff) != 0;
            g_mode_rb = t && r ? 0 : t ? 1 : r ? 2 : -1;
            if (g_mode_rb >= 0) logmsg("SLIP_BRAKE_MODE the player's own setting: %s", rrm_brake_mode_name(g_mode_rb));
            else g_mode_req = 99;                                    /* neither flag: log once, show unknown */
        }
    }
    if (now - last < 500) return;
    for (int d = 0; d < 2; d++) {
        int v = g_vsa_set[d];
        if (v == lv[d]) continue;
        lv[d] = v; last = now;
        logmsg("SLIP_BRAKE deck %d vinyl speed adjust value %d (read back; 0 = instant, 128 about 0.33 s, 255 about 5.5 s)", d + 1, v);
    }
}
static int ctl_init(void)
{
    if (!rrm_dj()) { logmsg("SLIP_CTL_REFUSED no DjEngineIF"); return -1; }
    int ok = words_ok(A_DJ_SETSLIPMODE, DJ_SET_W2, DJ_SET_W3) && words_ok(A_DJ_SETREVERSE, DJ_SET_W2, DJ_SET_W3) &&
             words_ok(A_DJ_SETVSAVALUE, DJ_SET_W2, DJ_SET_W3) && words_ok(A_DJ_GETVSAVALUE, DJ_GET_W2, DJ_GET_W3) &&
             words_ok(A_DJ_ISSLIPMODEON, DJ_GET_W2, DJ_GET_W3) && words_ok(A_DJ_GETREVERSE, DJ_GET_W2, DJ_GET_W3) &&
             words_ok(A_DJ_SETVSAMODE, DJ_SETVSAMODE_W2, DJ_SETVSAMODE_W3) &&
             words_ok(A_DJ_GETVSATOUCH, DJ_GET_W2, DJ_GET_W3) && words_ok(A_DJ_GETVSARELEASE, DJ_GET_W2, DJ_GET_W3);
    g_keep = rrm_cfg_on("slipkeep", 1);
    g_needlelock = rrm_cfg_on("needlelock", 1);
    const volatile uint32_t *tbl = (const volatile uint32_t *)(uintptr_t)VSA_INV_TIME_TBL;
    g_tbl_ok = tbl[0] == 0 && tbl[128] == VSA_INV_128 && tbl[255] == VSA_INV_255;
    if (!ok) { logmsg("SLIP_CTL_REFUSED engine calls not stock -- controls off"); return -1; }
    if (rrm_onkey_install() != 0) { logmsg("SLIP_CTL_REFUSED KeyManager::onKey not stock -- controls off"); return -1; }
    rrm_onkey_subscribe(ctl_key);
    g_ctl = 1;
    logmsg("SLIP_CTL_READY SHIFT + MEMORY = SLIP, SHIFT + DELETE = REV (hold with SLIP on), SHIFT + AUX = brake / spin-up time; SHIFT + VINYL stock");
    logmsg("SLIP_DECK_READY SLIP after load %s, Needle Lock %s (stored; needle search later), brake times %s (MODS menu > Deck settings)",
           g_keep ? "ON" : "OFF", g_needlelock ? "LOCK" : "UNLOCK", g_tbl_ok ? "from the player's table" : "table not stock: values only");
    return 0;
}
int rrm_slip_ctl_on(void) { return g_ctl; }

/* ------------------------------ d27: deck settings ------------------------ */
const char *rrm_brake_mode_name(int m)
{
    static const char *const N[3] = { "TOUCH & RELEASE", "TOUCH", "RELEASE" };
    return m >= 0 && m < 3 ? N[m] : "?";
}
int rrm_vsa_ms(int v)
{
    if (!g_tbl_ok || v < 0 || v > 255) return -1;
    float f = ((const volatile float *)(uintptr_t)VSA_INV_TIME_TBL)[v];
    return f > 0.0f ? (int)(1.0f / f + 0.5f) : 0;
}
int rrm_deck_info(rrm_deckset *o)
{
    if (!g_ctl) return -1;
    o->keep = g_keep; o->needlelock = g_needlelock;
    o->mode = g_mode_rb; o->vsa[0] = g_vsa_rb[0]; o->vsa[1] = g_vsa_rb[1];
    return 0;
}
int rrm_deck_set_keep(int on)
{
    if (!g_ctl) return -1;
    g_keep = !!on;
    logmsg("SLIP_KEEP SLIP after load %s (MODS menu)", on ? "ON" : "OFF");
    return 0;
}
int rrm_deck_set_needlelock(int on)
{
    if (!g_ctl) return -1;
    g_needlelock = !!on;
    logmsg("SLIP_NEEDLELOCK %s (MODS menu; stored for needle search, postponed)", on ? "LOCK" : "UNLOCK");
    return 0;
}
int rrm_deck_set_mode(int m)
{
    if (!g_ctl || m < 0 || m > 2) return -1;
    g_mode_req = m;
    ctl_post(0, C_MODE);
    return 0;
}
int rrm_deck_set_vsa(int d, int v)
{
    if (!g_ctl || d < 0 || d > 1 || v < 0 || v > 255) return -1;
    g_vsa_req[d] = v;
    ctl_post(d, C_VSA);
    return 0;
}

const rrm_module rrm_mod_slipctl = { "slip", 0, ctl_init, ctl_poll, 0 };

/* ---------------------------------- poll ---------------------------------- */
static void slip_poll(void)
{
    static unsigned lp, ls, lr, lrs;
    static long last_stat;
    long now = rrm_now_ms();
    for (int d = 0; d < 2; d++) {
        int s[3] = { get(A_DJ_ISSLIPMODEON, d), get(A_DJ_ISSLIPPING, d), get(A_DJ_GETREVERSE, d) };
        for (int k = 0; k < 3; k++) g_st[d][k] = s[k];
        if (memcmp(s, g_last[d], sizeof s)) {
            long t0 = g_rev_start[d];
            logmsg("SLIP_STATE deck %d: slip mode %d, slipping %d, reverse %d", d + 1, s[0], s[1], s[2]);
            if (t0 && g_last[d][2] == 1 && s[2] == 0) {           /* a reverse we started has ended */
                unsigned raw; int unit; float bpm = rrp_deck_bpm(d, &raw, &unit);
                long ms = now - t0;
                if (bpm > 0.0f)
                    logmsg("SLIP_REV_END deck %d: reverse on %ld ms (+-250), slip mode was %s; 8 beats at %.2f BPM = %.0f ms",
                           d + 1, ms, g_rev_slip[d] ? "ON" : "OFF", (double)bpm, 8.0 * 60000.0 / bpm);
                else
                    logmsg("SLIP_REV_END deck %d: reverse on %ld ms (+-250), slip mode was %s; no deck BPM (raw 0x%x)",
                           d + 1, ms, g_rev_slip[d] ? "ON" : "OFF", raw);
                g_rev_start[d] = 0;
            }
            memcpy(g_last[d], s, sizeof s);
        }
    }
    static unsigned lk[2][3];
    static long last_knob;
    if (now - last_knob >= 1000) {                                 /* d25: knobs, at most once a second while they turn */
        for (int k = 0; k < 2; k++) {
            unsigned c0 = g_knob[k][0], c1 = g_knob[k][1], c2 = g_knob[k][2];
            if (c0 == lk[k][0]) continue;
            logmsg("SLIP_KNOB %s: %u events (%u with deck 1 SHIFT held, %u with deck 2 SHIFT held), value %d; %u in all",
                   k ? "LEVEL/DEPTH 0x448e" : "AUX 0x4408", c0 - lk[k][0], c1 - lk[k][1], c2 - lk[k][2], g_knob_v[k], c0);
            lk[k][0] = c0; lk[k][1] = c1; lk[k][2] = c2;
            last_knob = now;
        }
    }
    if ((g_vinyl_plain != lp || g_vinyl_shift != ls || g_vinyl_reach != lr || g_vinyl_reach_shift != lrs) && now - last_stat >= 5000) {
        lp = g_vinyl_plain; ls = g_vinyl_shift; lr = g_vinyl_reach; lrs = g_vinyl_reach_shift; last_stat = now;
        logmsg("SLIP_STAT VINYL presses %u plain, %u with SHIFT; onKey_Vinyl calls %u (%u with SHIFT)", lp, ls, lr, lrs);
    }
}

/* ---------------------------------- init ---------------------------------- */
static int slip_init(void)
{
    if (!rrm_dj()) { logmsg("SLIP_REFUSED no DjEngineIF"); return -1; }
    int ok = words_ok(A_DJ_SETSLIPMODE, DJ_SET_W2, DJ_SET_W3) && words_ok(A_DJ_SETREVERSE, DJ_SET_W2, DJ_SET_W3) &&
             words_ok(A_DJ_ISSLIPMODEON, DJ_GET_W2, DJ_GET_W3) && words_ok(A_DJ_ISSLIPPING, DJ_GET_W2, DJ_GET_W3) &&
             words_ok(A_DJ_GETREVERSE, DJ_GET_W2, DJ_GET_W3);
    if (!ok) { logmsg("SLIP_REFUSED engine calls not stock -- probe off"); return -1; }
    if (rrm_onkey_install() != 0) { logmsg("SLIP_REFUSED KeyManager::onKey not stock -- probe off"); return -1; }
    rrm_onkey_subscribe(slip_key);
    g_vinyl_hooked = rrm_inline_hook(PI_ONKEY_VINYL, PI_VINYL_W0, PI_VINYL_W1, (void *)h_vinyl, (void **)&g_vinyl_orig) == 0;
    g_on = 1;
    logmsg("SLIP_READY probe: MODS menu 'Slip probe' (D1/D2 SLIP, D1/D2 REV); SHIFT, VINYL, DELETE, MEMORY and the AUX / LEVEL/DEPTH knobs logged%s",
           g_vinyl_hooked ? ", onKey_Vinyl hooked (log only)" : "; onKey_Vinyl not stock -- not hooked");
    return 0;
}

const rrm_module rrm_mod_slip = { "slipprobe", 0, slip_init, slip_poll, 0 };
