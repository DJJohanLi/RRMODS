/* pmwatch.c -- XDJ-RR Mods: read-only standby diagnostic (d42).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Seen on the unit: no screen saver and no auto standby in two 20-minute waits.
 * This module logs who says no. Every second (poll thread) it asks each permitter the player
 * registered with its screen-saver manager and its power manager, by calling that permitter's
 * own stock function (a pure read, each identity-checked: vtable slot value, first words of the
 * thunk and the function; anything else is named "unknown" and not called). It also notes when
 * each manager's timer is (re)started and counts the keys that reach the key stream by kind
 * (press / rotate / analog), since the player restarts the screen-saver timer on those.
 * Mechanism and addresses: src/abi/rr108.h "pmwatch" (CODE, read 2026-12-02).
 *
 * Nothing is written to the player: no patch of its own (it subscribes to the shared key hook,
 * installed by the core if no other module has), no call that stores. Keys are only counted
 * (the key subscriber returns 0). The permitter lists can grow at runtime (demo / test mode add
 * an Illuminator; regPermitter stores the count before the element and frees the old array on a
 * grow): the count is capped by the capacity, empty slots are skipped, and a look in which the
 * array or the count changed is dropped. A pointer into a just-freed array is still a risk in that
 * window (the old block stays mapped in glibc's heap, *unconfirmed* for every case). Setting pmwatch = on (default off; test only); pmwatch_ms
 * (bench) sets the summary period (default 60000).
 *
 * Log (light): PMWATCH_READY once; PMWATCH on a change, looked at every 15 s; PMWATCH_SUM every
 * 60 s (how often each timer was started, seen as a new start time in 1 s looks; keys by kind; last key). A 6-minute wait gives about 6 SUM lines.
 */
#include "../../core/rrm.h"

#define logmsg rrm_log

/* ------------------------------ permitters -------------------------------- */
enum { K_UNKNOWN, K_PLAYER, K_MIXER, K_PCC, K_TEST, K_WIFI, K_USB, K_ILLUM };
static const char *const KNAME[] = { "unknown", "Player", "Mixer", "PcController", "TestMode", "Wifi", "UsbStorage", "Illuminator" };

typedef struct { uint32_t thk, thk_w0, fn, w0, w1; int kind; uint32_t adj; } pw_t;
static const pw_t SS[] = {
    { SS_PLAYER_THK, SS_PLAYER_THK_W0, SS_PLAYER_FN, SS_PLAYER_W0, SS_PLAYER_W1, K_PLAYER, 0xc8 },
    { SS_MIXER_THK,  SS_MIXER_THK_W0,  SS_MIXER_FN,  SS_MIXER_W0,  SS_MIXER_W1,  K_MIXER,  0x80 },
    { SS_PCC_THK,    SS_PCC_THK_W0,    SS_PCC_FN,    SS_PCC_W0,    SS_PCC_W1,    K_PCC,    0x4c },
    { SS_TEST_THK,   SS_TEST_THK_W0,   SS_TEST_FN,   SS_TEST_W0,   SS_TEST_W1,   K_TEST,   0x6c },
};
static const pw_t AS[] = {
    { AS_PLAYER_THK, AS_PLAYER_THK_W0, AS_PLAYER_FN, AS_PLAYER_W0, AS_PLAYER_W1, K_PLAYER, 0xc0 },
    { AS_MIXER_THK,  AS_MIXER_THK_W0,  AS_MIXER_FN,  AS_MIXER_W0,  AS_MIXER_W1,  K_MIXER,  0x78 },
    { AS_WIFI_THK,   AS_WIFI_THK_W0,   AS_WIFI_FN,   AS_WIFI_W0,   AS_WIFI_W1,   K_WIFI,   0x40 },
    { AS_USB_THK,    AS_USB_THK_W0,    AS_USB_FN,    AS_USB_W0,    AS_USB_W1,    K_USB,    0x4c },
    { AS_PCC_THK,    AS_PCC_THK_W0,    AS_PCC_FN,    AS_PCC_W0,    AS_PCC_W1,    K_PCC,    0x44 },
    { AS_TEST_THK,   AS_TEST_THK_W0,   AS_TEST_FN,   AS_TEST_W0,   AS_TEST_W1,   K_TEST,   0x64 },
    { AS_ILLUM_THK,  AS_ILLUM_THK_W0,  AS_ILLUM_FN,  AS_ILLUM_W0,  AS_ILLUM_W1,  K_ILLUM,  0x8c },
};
#define NSS ((int)(sizeof SS / sizeof SS[0]))
#define NAS ((int)(sizeof AS / sizeof AS[0]))
static int g_ss_ok[NSS], g_as_ok[NAS];          /* code words stock (checked once at init) */

static uint32_t w32(uint32_t a) { return *(const volatile uint32_t *)(uintptr_t)a; }

/* Which known permitter a vtable slot value is; the object it works on (after the thunk). -1 = unknown. */
static int pw_find(const pw_t *t, const int *ok, int n, uint32_t f, uintptr_t p, uintptr_t *obj)
{
    for (int i = 0; i < n; i++) {
        if (!ok[i]) continue;
        if (f == t[i].thk) { *obj = p - t[i].adj; return i; }
        if (f == t[i].fn) { *obj = p; return i; }
    }
    return -1;
}

/* A pointer we may read: inside the player's heap / data, word aligned. */
static int ptr_ok(uintptr_t p) { return p >= 0x10000u && p < 0xbf000000u && !(p & 3); }

typedef int (*ss_fn)(void *, uint8_t *);
typedef int (*as_fn)(const void *);

#define MAXP 12
typedef struct { int kind, idx; int ans, flag; uintptr_t obj; uint32_t f; } pans_t;
typedef struct {
    int ok;                                     /* manager found and its vptr stock */
    int n; pans_t p[MAXP];
    int cached;                                 /* SSM: +0x5c */
    uint32_t start, period;                     /* its timer */
} mgr_t;

static void *mgr_get(uint32_t getter)
{
    const uint32_t *g = (const uint32_t *)(uintptr_t)getter;
    if (g[0] != PMG_W0 || g[1] != PMG_W1) return NULL;
    return CALL(fn_getinst, getter)();
}

/* player mode as the permitters ask it: getMode on +0x1cc, identity-checked. -1 = not readable */
static int player_mode(uintptr_t pl, int *b5)
{
    *b5 = -1;
    if (!ptr_ok(pl)) return -1;
    uintptr_t st = pl + PL_STAT;
    uint32_t vt = *(const volatile uint32_t *)st;
    if (!ptr_ok(vt) || ((const volatile uint32_t *)(uintptr_t)vt)[2] != PL_STAT_GETMODE) return -1;
    *b5 = (*(const volatile uint8_t *)(pl + PL_SS_BITS) >> 5) & 1;
    return (*(const volatile uint8_t *)(st + PL_STAT_FLAGS) & 8) ? 1 : (int)*(const volatile uint32_t *)(st + PL_STAT_MODE);
}
static int g_player_ok;                         /* getMode's words stock */

static void read_mgr(mgr_t *m, int ss)
{
    memset(m, 0, sizeof *m);
    void *o = mgr_get(ss ? A_SSM_GET : A_PM_GET);
    if (!o || !ptr_ok((uintptr_t)o) || *(const volatile uint32_t *)o != (ss ? SSM_VPTR : PM_VPTR)) return;
    m->ok = 1;
    int n = I32(o, ss ? SSM_NPERM : PM_NPERM), cap = I32(o, ss ? SSM_CAP : PM_CAP);
    uint32_t arr = U32(o, ss ? SSM_PERM : PM_PERM);
    if (n > cap) n = cap;
    m->start = U32(o, ss ? SSM_T_START : PM_T_START);
    m->period = U32(o, ss ? SSM_T_PERIOD : PM_T_PERIOD);
    m->cached = ss ? U8(o, SSM_CACHED) : -1;
    if (n < 0 || n > MAXP || (n && !ptr_ok(arr))) { m->n = -1; return; }
    m->n = n;
    int seen[8] = { 0 };
    for (int i = 0; i < n; i++) {
        pans_t *a = &m->p[i];
        uintptr_t p = ((const volatile uint32_t *)(uintptr_t)arr)[i];
        a->ans = a->flag = -1; a->kind = K_UNKNOWN;
        if (!p || U32(o, ss ? SSM_PERM : PM_PERM) != arr) { m->n = -2; return; }   /* slot not written yet / array moved: drop this look */
        if (!ptr_ok(p)) continue;
        uint32_t vt = *(const volatile uint32_t *)p;
        if (!ptr_ok(vt)) continue;
        uint32_t f = ((const volatile uint32_t *)(uintptr_t)vt)[2];
        a->f = f;
        uintptr_t obj = 0;
        int k = ss ? pw_find(SS, g_ss_ok, NSS, f, p, &obj) : pw_find(AS, g_as_ok, NAS, f, p, &obj);
        if (k < 0) continue;
        a->kind = ss ? SS[k].kind : AS[k].kind;
        a->idx = ++seen[a->kind];
        a->obj = obj;
        if (a->kind == K_PLAYER) {                /* its own call asks getMode: only when that is stock */
            int b5;
            if (!g_player_ok || player_mode(obj, &b5) < 0) { a->kind = K_UNKNOWN; continue; }
        }
        if (ss) { uint8_t b = 0; a->ans = CALL(ss_fn, f)((void *)p, &b) & 0xff ? 1 : 0; a->flag = b ? 1 : 0; }
        else a->ans = CALL(as_fn, f)((const void *)p) & 0xff ? 1 : 0;
    }
    if (U32(o, ss ? SSM_PERM : PM_PERM) != arr || I32(o, ss ? SSM_NPERM : PM_NPERM) != n) m->n = -2;   /* changed meanwhile */
}

/* "Player1 yes, Mixer NO (flag), ..." */
static void ans_str(const mgr_t *m, char *o, size_t n)
{
    size_t k = 0; o[0] = 0;
    if (!m->ok) { snprintf(o, n, "manager not found"); return; }
    if (m->n < 0) { snprintf(o, n, "permitter list not readable"); return; }   /* -2 (changing) never reaches here */
    for (int i = 0; i < m->n && k + 40 < n; i++) {
        const pans_t *a = &m->p[i];
        char nm[24];
        if (a->kind == K_UNKNOWN) snprintf(nm, sizeof nm, "unknown(0x%x)", a->f);
        else if (a->kind == K_PLAYER) snprintf(nm, sizeof nm, "Player%d", a->idx);
        else snprintf(nm, sizeof nm, "%s", KNAME[a->kind]);
        k += (size_t)snprintf(o + k, n - k, "%s%s %s%s", i ? ", " : "", nm,
                              a->ans < 0 ? "not asked" : a->ans ? "yes" : "NO", a->flag == 1 ? " (long time)" : "");
    }
}
static int all_yes(const mgr_t *m)                 /* 0 if a known one says NO, -1 if one wasn't asked */
{
    if (!m->ok || m->n < 0) return -1;
    int r = 1;
    for (int i = 0; i < m->n; i++) { if (!m->p[i].ans) return 0; if (m->p[i].ans < 0) r = -1; }
    return r;
}

/* --------------------------------- keys ----------------------------------- */
static volatile unsigned g_k_press, g_k_rot, g_k_an, g_k_other, g_k_last_id, g_k_last_ch, g_k_last_op;
static volatile long g_k_last_ms;
static int g_keys;
static int pw_key(unsigned id, unsigned ch, unsigned op, const uint8_t *b)
{
    (void)b;
    volatile unsigned *c = op == 0 ? &g_k_press : op == 4 ? &g_k_rot : op == 5 ? &g_k_an : &g_k_other;
    __atomic_add_fetch(c, 1, __ATOMIC_RELAXED);
    g_k_last_id = id; g_k_last_ch = ch; g_k_last_op = op; g_k_last_ms = rrm_now_ms();
    return 0;                                   /* never held back */
}

/* --------------------------------- module --------------------------------- */
static long g_every = 60000, g_last_sum, g_last_chk;
static char g_last_line[640];
static uint32_t g_ss_start, g_as_start;
static long g_ss_since, g_as_since;            /* our clock: when the start word last changed */
static unsigned g_ss_restarts, g_as_restarts;
static unsigned g_pm_base, g_dropped;

static int pw_words(const pw_t *t)
{
    return w32(t->thk) == t->thk_w0 && w32(t->thk + 4) == PW_THUNK_W1 && w32(t->fn) == t->w0 && w32(t->fn + 4) == t->w1;
}

static int pmwatch_init(void)
{
    int nok = 0;
    for (int i = 0; i < NSS; i++) nok += g_ss_ok[i] = pw_words(&SS[i]);
    for (int i = 0; i < NAS; i++) nok += g_as_ok[i] = pw_words(&AS[i]);
    g_player_ok = w32(PL_STAT_GETMODE) == PL_STAT_GM_W0 && w32(PL_STAT_GETMODE + 4) == PL_STAT_GM_W1;
    const uint32_t *g = (const uint32_t *)(uintptr_t)A_SSM_GET;
    if (g[0] != PMG_W0 || g[1] != PMG_W1 || nok == 0) {
        logmsg("PMWATCH_REFUSED getScreenSaverManager or the permitter calls not stock -- nothing watched");
        return -1;
    }
    char v[16];
    if (rrm_cfg("pmwatch_ms", v, sizeof v)) {     /* bench; parsed by hand (glibc 2.13) */
        long m = 0; for (const char *c = v; *c >= '0' && *c <= '9' && m < 10000000; c++) m = m * 10 + (*c - '0');
        if (m >= 1000) g_every = m;
    }
    g_keys = rrm_onkey_install() == 0;
    if (g_keys) rrm_onkey_subscribe(pw_key);
    g_last_sum = g_last_chk = rrm_now_ms();
    g_pm_base = rrm_pm_passed();
    logmsg("PMWATCH_READY read only: %d of %d permitter calls stock, Player mode read %s; keys %s; on change (looked at every %ld s), summary every %ld s",
           nok, NSS + NAS, g_player_ok ? "stock" : "NOT stock (Player not asked)", g_keys ? "counted" : "not counted (key stream not stock)",
           g_every / 4000, g_every / 1000);
    return 0;
}

static void change_line(const mgr_t *ss, const mgr_t *as)
{
    /* the decks as the Player permitters see them (registration order; which deck is which: *unconfirmed*) */
    char pl[96] = ""; size_t k = 0;
    for (int i = 0; i < ss->n && ss->ok && k + 32 < sizeof pl; i++)
        if (ss->p[i].kind == K_PLAYER) {
            int b5, md = player_mode(ss->p[i].obj, &b5);
            k += (size_t)snprintf(pl + k, sizeof pl - k, "%sPlayer%d mode %d bit5 %d", k ? ", " : "", ss->p[i].idx, md, b5);
        }
    char mx[64] = "";
    for (int i = 0; i < ss->n && ss->ok; i++)
        if (ss->p[i].kind == K_MIXER) {
            uintptr_t m = ss->p[i].obj;
            snprintf(mx, sizeof mx, "Mixer meters dark %u, flags+0xc0 bit1 %u", U8(m, MX_SS_OK), (U8(m, MX_AS_FLAGS) >> 1) & 1);
        }
    char sa[240], aa[240];
    ans_str(ss, sa, sizeof sa);
    ans_str(as, aa, sizeof aa);
    int sy = all_yes(ss), ay = all_yes(as);
    char line[640];
    snprintf(line, sizeof line, "screen saver %s [%s], cached %d, timer %s %u ms | auto standby %s [%s], timer %s %u ms | %s | %s",
             sy < 0 ? "?" : sy ? "allowed" : "BLOCKED", sa, ss->cached, ss->ok && (int32_t)ss->period > 0 ? "on" : "off", ss->period,
             ay < 0 ? "?" : ay ? "allowed" : "BLOCKED", aa, as->ok && (int32_t)as->period > 0 ? "on" : "off", as->period, pl[0] ? pl : "no Player", mx[0] ? mx : "no Mixer");
    if (strcmp(line, g_last_line)) { logmsg("PMWATCH %s", line); snprintf(g_last_line, sizeof g_last_line, "%s", line); }
}

static void pmwatch_poll(void)
{
    static long last_s;
    long now = rrm_now_ms();
    if (now - last_s < 1000) return;              /* one look a second */
    last_s = now;
    mgr_t ss, as;
    read_mgr(&ss, 1);
    read_mgr(&as, 0);
    if (ss.n == -2 || as.n == -2) { g_dropped++; goto sum; }   /* a permitter list changed under us: no line from this look */
    if (ss.ok && ss.start != g_ss_start) { if (g_ss_since) g_ss_restarts++; g_ss_start = ss.start; g_ss_since = now; }
    if (as.ok && as.start != g_as_start) { if (g_as_since) g_as_restarts++; g_as_start = as.start; g_as_since = now; }
    if (now - g_last_chk >= g_every / 4) {        /* change check every 15 s */
        g_last_chk = now;
        change_line(&ss, &as);
    }
sum:
    if (now - g_last_sum < g_every) return;
    long span = now - g_last_sum; g_last_sum = now;
    unsigned kp = __atomic_exchange_n(&g_k_press, 0, __ATOMIC_RELAXED), kr = __atomic_exchange_n(&g_k_rot, 0, __ATOMIC_RELAXED);
    unsigned ka = __atomic_exchange_n(&g_k_an, 0, __ATOMIC_RELAXED), ko = __atomic_exchange_n(&g_k_other, 0, __ATOMIC_RELAXED);
    unsigned pmp = rrm_pm_passed();
    char last[64] = "none";
    if (g_k_last_ms) snprintf(last, sizeof last, "id 0x%04x ch %u op %u, %ld s ago", g_k_last_id, g_k_last_ch, g_k_last_op, (now - g_k_last_ms) / 1000);
    logmsg("PMWATCH_SUM %ld s: screen saver timer started %u times (start unchanged %ld s), auto standby timer started %u times (start unchanged %ld s), 1 s looks; "
           "keys press %u rotate %u analog %u other %u%s, last key %s; kept keys passed to the power manager %u%s",
           span / 1000, g_ss_restarts, g_ss_since ? (now - g_ss_since) / 1000 : -1, g_as_restarts, g_as_since ? (now - g_as_since) / 1000 : -1,
           kp, kr, ka, ko, g_keys ? "" : " (not counted)", last, pmp - g_pm_base, g_dropped ? "; a permitter list changed during a look" : "");
    g_dropped = 0;
    g_ss_restarts = g_as_restarts = 0;
    g_pm_base = pmp;
}

const rrm_module rrm_mod_pmwatch = { "pmwatch", 0, pmwatch_init, pmwatch_poll, 0 };
