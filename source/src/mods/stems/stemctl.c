/* stemctl.c -- XDJ-RR Mods: the stems controls (build d30 step 6; see stemctl.h).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Threads:
 *   key thread  (KeyManager::onKey, before stock): BEAT LOOP press snapshot, pads, exits;
 *   control thread (10 ms): the 500 ms timer; the mode / page restore runs on the message
 *               thread (callFunctionOnMessageThread), where the player's own key code changes them;
 *   LED thread  (ui::Player::checkLedStat, after stock): finds the two players and their innards
 *               (identity-checked), draws the pads and the pad-mode LEDs. Never logs.
 *   poll thread: one-off log lines.
 *
 * LedStat (uif::LedStat::setLedState 0x2695b4, CODE): +0 time, +4 u16 records used, +8 records
 * (44 bytes), +12 u16 ID rows, +14 u16 channels per ID, +16 u16 index table; the record of
 * (id, ch) = index[stride * id + (ch ? ch - 1 : 0)] (0 = none yet: stock appends one). Record:
 * +0 id, +4 channel, +8 / +12 sync, +16 state (0 off, 1 on, 2 blink), +20 brightness, +24 forced,
 * +28 blink period, +32 blink phase (the LedStat time), +36, +40..42 RGB. Room: 100 records
 * (LEDSTAT_MAX_RECS; UiObjectManager::init makes 59 rows x 2 channels and 4,400 bytes of
 * records). Stock writes the pads as colour records with RGB ff ff ff and brightness 0, the
 * pad-mode LEDs with RGB 0; it makes a pad-mode LED's record only while it is lit. The LedStat is rebuilt every refresh, so leaving
 * stems mode returns every LED to exactly stock on the next refresh.
 */
#include "stemctl.h"
#include "stemmix.h"
#include "../../platform/input.h"
#include <sys/resource.h>

typedef void (*fn_uiled)(void *player, void *ls);
typedef void *(*msg_fn)(void *);
typedef void *(*callonmsg_fn)(void *mm, msg_fn fn, void *arg);

static const char *ROLE[3] = { "vocal", "drums", "harmonics" };
static const unsigned PAD_ROLE[3] = { 0, 2, 1 };          /* pad 1 vocal, 2 harmonics, 3 drums */

static struct deck {
    volatile int on;                  /* stems mode */
    volatile unsigned muted;          /* bit = role muted */
    volatile int bypass;
    volatile long entered;            /* ms, for the entry animation */
    volatile int bank;                /* a live bank (worker) */
    /* BEAT LOOP press (key thread → control thread) */
    volatile int pending;
    volatile long down_at;
    volatile uint32_t press_seq;
    int snap_mode, snap_page, exp_mode, exp_page;
    volatile int own[4];              /* pad presses taken (press ownership) */
    volatile unsigned own_key;        /* step 8: the pad-mode key whose press we kept (its release is ours too) */
    /* found by the LED thread */
    volatile uint32_t player, inn;
    volatile int bad;                 /* identity check failed (logged by the poll) */
} g_dk[2];

static volatile int g_ready;          /* sct_init ran */

void sct_state(int d, int *on, unsigned *muted, int *bypass)
{
    *on = g_dk[d].on; *muted = g_dk[d].muted; *bypass = g_dk[d].bypass;
}

int sct_busy(int d, unsigned id)
{
    if (d < 0 || d > 1 || !g_ready) return 0;
    return g_dk[d].on || g_dk[d].own_key == id;
}

static const char *onoff(unsigned muted, int r) { return muted & (1u << r) ? "MUTED" : "on"; }

static void apply(int d, const char *why)
{
    struct deck *k = &g_dk[d];
    unsigned aud = k->bypass ? SMX_ALL : SMX_ALL & ~k->muted;
    smx_audible(d, aud);
    rrm_log("STEMS_MUTE deck %d: vocal %s, drums %s, harmonics %s%s (%s)", d + 1, onoff(k->muted, 0), onoff(k->muted, 1),
            onoff(k->muted, 2), k->bypass ? "; BYPASS on (full mix heard)" : "", why);
}

void sct_set_muted(int d, unsigned muted, const char *why)
{
    if (d < 0 || d > 1) return;
    g_dk[d].muted = muted & SMX_ALL;
    apply(d, why);
}

void sct_bank(int d, int live) { if (d >= 0 && d <= 1) g_dk[d].bank = live; }

void sct_reset(int d, const char *what)
{
    struct deck *k = &g_dk[d];
    if (k->on) rrm_log("STEMS_CTL deck %d stems mode off (%s)", d + 1, what);
    k->on = 0; k->pending = 0;
    int had = k->muted || k->bypass;
    k->muted = 0; k->bypass = 0;
    char why[48];
    snprintf(why, sizeof why, "%s: mutes reset", what);
    if (had) apply(d, why);
    else smx_audible(d, SMX_ALL);
}

void sct_load(int d) { sct_reset(d, "track load"); }

/* d30 run 2: BEAT LOOP while a stem is muted = a heartbeat (on, off, on, then a pause),
 * so it is not taken for the stock blink of the pad-mode LEDs on the second page. */
#define HB_PERIOD 1000
static int heartbeat(void)
{
    long t = rrm_now_ms() % HB_PERIOD;
    return t < 120 || (t >= 240 && t < 360);
}

/* --------------------------------- key thread --------------------------------- */

static int sct_key(unsigned id, unsigned ch, unsigned op, const uint8_t *b)
{
    (void)b;
    if (ch != 1 && ch != 2) return 0;
    int d = (int)ch - 1;
    struct deck *k = &g_dk[d];
    if (id >= RRP_KEY_PAD1 && id <= RRP_KEY_PAD4) {
        int p = (int)(id - RRP_KEY_PAD1);
        if (!rrp_press(&k->own[p], op, k->on)) return 0;    /* not ours: stock (incl. a release of a stock press) */
        if (op != RRP_OP_DOWN) return 1;
        if (p == 3) {
            k->bypass = !k->bypass;
            apply(d, k->bypass ? "pad 4: bypass on" : "pad 4: bypass off");
        } else {
            unsigned r = PAD_ROLE[p];
            k->muted ^= 1u << r;
            char why[40];
            snprintf(why, sizeof why, "pad %d: %s %s", p + 1, ROLE[r], k->muted & (1u << r) ? "muted" : "on");
            apply(d, why);
        }
        return 1;
    }
    if (id < RRP_KEY_HOTCUE || id > RRP_KEY_SLIPLOOP) return 0;
    if (k->own_key == id && op != RRP_OP_DOWN) {            /* the release of a press we kept */
        if (op == RRP_OP_UP || op == RRP_OP_CANCEL) k->own_key = 0;
        if (id == RRP_KEY_BEATLOOP) k->pending = 0;
        return 1;
    }
    if (id == RRP_KEY_BEATLOOP && (op == RRP_OP_UP || op == RRP_OP_CANCEL)) { k->pending = 0; return 0; }
    if (op != RRP_OP_DOWN) return 0;
    if (k->on) {                                            /* a pad-mode key leaves stems mode */
        k->on = 0; k->pending = 0;
        const char *nm = id == RRP_KEY_HOTCUE ? "HOT CUE" : id == RRP_KEY_BEATLOOP ? "BEAT LOOP" : id == RRP_KEY_BEATJUMP ? "BEAT JUMP" : "SLIP LOOP";
        /* d30 run 3: the key of the mode the deck is already in would flip its page in the
         * player (HOT CUE → page 2). That press only leaves stems mode; any other mode key is the
         * player's as before. Pad mode +0x74: 0/1 hot cue, 2 beat loop, 3 slip loop, 4 beat jump. */
        uint32_t inn = k->inn;
        int mode = inn ? I32(inn, PI_PADMODE) : -1;
        int same = (id == RRP_KEY_HOTCUE && (mode == 0 || mode == 1)) || (id == RRP_KEY_BEATLOOP && mode == 2) ||
                   (id == RRP_KEY_SLIPLOOP && mode == 3) || (id == RRP_KEY_BEATJUMP && mode == 4);
        if (same) {
            k->own_key = id;
            rrm_log("STEMS_CTL deck %d stems mode off (%s pressed; kept: the deck is in that mode already, page unchanged)", d + 1, nm);
            return 1;
        }
        rrm_log("STEMS_CTL deck %d stems mode off (%s pressed; passed to the player)", d + 1, nm);
        return 0;
    }
    if (id != RRP_KEY_BEATLOOP) return 0;
    uint32_t inn = k->inn;
    if (!inn) { k->pending = 0; return 0; }                 /* players not found (yet): stock only */
    /* what the player's press will do (onPhysicalKey 0x27ab30): mode 2 → page ^= 1; else mode = 2 if no pad is held */
    int mode = I32(inn, PI_PADMODE), page = U8(inn, PI_PAGE_BEATLOOP);
    int list_empty = U32(inn, PI_PADLIST) == inn + PI_PADLIST;
    k->snap_mode = mode; k->snap_page = page;
    if (mode == 2) { k->exp_mode = 2; k->exp_page = page ^ 1; }
    else if (list_empty) { k->exp_mode = 2; k->exp_page = page; }
    else { k->exp_mode = mode; k->exp_page = page; }
    k->down_at = rrm_now_ms();
    k->press_seq++;
    __sync_synchronize();
    k->pending = 1;
    return 0;
}

/* ------------------------------ message thread ------------------------------ */

static void *msg_enter(void *arg)
{
    int d = (int)(intptr_t)arg;
    struct deck *k = &g_dk[d];
    uint32_t inn = k->inn, pl = k->player;
    char how[120];
    if (!inn || !pl || U32(pl, 0) != UIP_VTBL || U32(pl, UIP_INNARDS) != inn || U32(inn, 0) != PI_VTBL || U8(inn, PI_DECK_BYTE) != d + 1) {
        rrm_log("STEMS_CTL deck %d long press: player check failed, stems mode not entered", d + 1);
        return NULL;
    }
    int mode = I32(inn, PI_PADMODE), page = U8(inn, PI_PAGE_BEATLOOP);
    if (mode == k->snap_mode && page == k->snap_page)
        snprintf(how, sizeof how, "pad mode %d page %d unchanged by the press", mode, page);
    else if (mode == k->exp_mode && page == k->exp_page) {
        I32(inn, PI_PADMODE) = k->snap_mode;
        U8(inn, PI_PAGE_BEATLOOP) = (uint8_t)k->snap_page;
        snprintf(how, sizeof how, "pad mode %d page %d put back (the press made it %d / %d)", k->snap_mode, k->snap_page, mode, page);
    } else
        snprintf(how, sizeof how, "pad mode %d page %d NOT put back (before %d / %d, expected %d / %d)", mode, page,
                 k->snap_mode, k->snap_page, k->exp_mode, k->exp_page);
    k->entered = rrm_now_ms();
    k->on = 1;
    rrm_log("STEMS_CTL deck %d stems mode on (BEAT LOOP held %d ms): %s", d + 1, SCT_HOLD_MS, how);
    return NULL;
}

/* ------------------------------ control thread ------------------------------ */

static void *ctl_thread(void *arg)
{
    (void)arg;
    rrm_thread_tag("stemctl", "rrm-stemctl");
    for (;;) {
        long now = rrm_now_ms();
        for (int d = 0; d < 2; d++) {
            struct deck *k = &g_dk[d];
            if (!k->pending || now - k->down_at < SCT_HOLD_MS) continue;
            uint32_t s = k->press_seq;
            k->pending = 0;
            if (!k->bank) {
                rrm_log("STEMS_CTL deck %d BEAT LOOP held: no stems for this track (stock)", d + 1);
                continue;
            }
            void *mm = *(void **)(uintptr_t)A_MM_INSTANCE;
            if (!mm) { rrm_log("STEMS_CTL deck %d: no MessageManager", d + 1); continue; }
            if (s != k->press_seq) continue;                 /* a newer press came in */
            CALL(callonmsg_fn, A_MM_CALLONMSG)(mm, msg_enter, (void *)(intptr_t)d);
        }
        usleep(10000);
    }
    return NULL;
}

/* -------------------------------- LED thread -------------------------------- */

static fn_uiled g_orig_led = (fn_uiled)(uintptr_t)UIP_ORIG_LED;

/* the record of (id, ch), made the way stock makes one when create and there is none */
static char *rec(void *ls, unsigned id, unsigned ch, int create)
{
    unsigned used = *(volatile uint16_t *)((char *)ls + 4), rows = *(volatile uint16_t *)((char *)ls + 12);
    unsigned stride = *(volatile uint16_t *)((char *)ls + 14);
    char *recs = (char *)(uintptr_t)U32(ls, 8), *tbl = (char *)(uintptr_t)U32(ls, 16);
    if (!recs || !tbl || !stride || id >= rows || ch - 1 >= stride) return NULL;
    volatile uint16_t *ix = (volatile uint16_t *)(tbl + 2u * (stride * id + ch - 1));
    unsigned i = *ix;
    if (i) return i <= used ? recs + 44u * (i - 1) : NULL;
    if (!create || used >= LEDSTAT_MAX_RECS) return NULL;
    char *r = recs + 44u * used;
    memset(r, 0, 44);
    U32(r, 0) = id; U32(r, 4) = ch;
    *(volatile uint16_t *)((char *)ls + 4) = (uint16_t)(used + 1);
    *ix = (uint16_t)(used + 1);
    return r;
}

/* state 0 off, 1 on, 2 blink (period ms); rgb: pads ff ff ff, the pad-mode LEDs 0 (as stock) */
void sct_led(void *ls, unsigned id, unsigned ch, int state, int period, int rgb);
static void led(void *ls, unsigned id, unsigned ch, int state, int period, int rgb)
{
    char *r = rec(ls, id, ch, state != 0);
    if (!r || U8(r, 24)) return;                            /* none (off anyway) / forced by rbp */
    I32(r, 8) = 0; I32(r, 12) = 0;
    I32(r, 16) = state; I32(r, 20) = 0;
    I32(r, 28) = state == 2 ? period : 0;
    U32(r, 32) = state == 2 ? U32(ls, 0) : 0;
    uint8_t c = rgb ? 0xff : 0;
    U8(r, 40) = c; U8(r, 41) = c; U8(r, 42) = c;
}

void sct_led(void *ls, unsigned id, unsigned ch, int state, int period, int rgb) { led(ls, id, ch, state, period, rgb); }

/* d36: one more LED user on this slot (the beat jump pages), called after stock, before ours */
static void (*volatile g_led_extra)(void *player, void *ls);
static volatile int g_led_patched;
int sct_led_chain(void (*fn)(void *player, void *ls))
{
    if (!g_led_patched || *(volatile uint32_t *)(uintptr_t)UIP_SLOT_LED == UIP_ORIG_LED) return -1;
    g_led_extra = fn;
    return 0;
}

static void h_uiled(void *player, void *ls)
{
    g_orig_led(player, ls);
    g_led_patched = 1;
    void (*x)(void *, void *) = g_led_extra;
    if (x && player && ls) x(player, ls);
    if (!player || !ls || !g_ready) return;
    unsigned ch = U8(player, UIP_CH);
    if (ch != 1 && ch != 2) return;
    struct deck *k = &g_dk[ch - 1];
    if (!k->player && !k->bad) {                            /* find this deck's player once, identity-checked */
        uint32_t inn = U32(player, UIP_INNARDS);
        if (U32(player, 0) == UIP_VTBL && inn && U32(inn, 0) == PI_VTBL && U8(inn, PI_DECK_BYTE) == ch) {
            k->inn = inn;
            __sync_synchronize();
            k->player = (uint32_t)(uintptr_t)player;
        } else k->bad = 1;
    }
    if (k->player != (uint32_t)(uintptr_t)player) return;
    int eff = k->muted && !k->bypass && k->bank && smx_confirmed(ch - 1);   /* a stem is really muted (step 12: and heard: timing confirmed) */
    if (k->on) {
        /* step 8: BEAT LOOP and BEAT JUMP lit together = stems mode (stock never lights two) */
        led(ls, LED_HOTCUE, ch, 0, 0, 0); led(ls, LED_SLIPLOOP, ch, 0, 0, 0); led(ls, LED_BEATJUMP, ch, 1, 0, 0);
        led(ls, LED_BEATLOOP, ch, eff ? heartbeat() : 1, 0, 0);
        long t = rrm_now_ms() - k->entered;
        for (int p = 0; p < 4; p++) {
            int s;
            if (t < 400) s = t / 100 == p;                                 /* chase 1-2-3-4 */
            else if (t < 800) s = (t - 400) / 100 % 2 == 0;                /* all blink twice */
            else s = p == 3 ? k->bypass && rrm_now_ms() / 250 % 2 == 0 : !(k->muted & (1u << PAD_ROLE[p]));   /* step 11: pad 4 blinks while bypass is on */
            led(ls, LED_PAD1 + (unsigned)p, ch, s, 0, 1);
        }
    } else if (eff)
        led(ls, LED_BEATLOOP, ch, heartbeat(), 0, 0);
}

rrm_patch sct_led_patch(void)
{
    rrm_patch p = { UIP_SLOT_LED, UIP_ORIG_LED, (void *)h_uiled, "ui::Player::checkLedStat" };
    return p;
}

/* -------------------------------- poll / init -------------------------------- */

void sct_poll(void)
{
    static int said[2];
    for (int d = 0; d < 2; d++) {
        if (said[d]) continue;
        if (g_dk[d].player) { said[d] = 1; rrm_log("STEMS_CTL deck %d player found (pad mode %d): hold BEAT LOOP for stems on the pads", d + 1, I32(g_dk[d].inn, PI_PADMODE)); }
        else if (g_dk[d].bad) { said[d] = 1; rrm_log("STEMS_CTL deck %d refused: ui::Player / PlayerInnards not as expected (controls stay off for this deck)", d + 1); }
    }
}

int sct_init(void)
{
    pthread_t t; pthread_attr_t a;
    pthread_attr_init(&a); pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED); pthread_attr_setstacksize(&a, 64 * 1024);
    int rc = pthread_create(&t, &a, ctl_thread, NULL);
    pthread_attr_destroy(&a);
    if (rc) { rrm_log("STEMS_CTL refused: control thread not started (%d)", rc); return -1; }
    rrm_onkey_subscribe(sct_key);
    g_ready = 1;
    return 0;
}
