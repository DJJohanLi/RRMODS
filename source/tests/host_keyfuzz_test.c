/* host_keyfuzz_test.c -- XDJ-RR Mods: random key sequences through Beat Jump and the stems controls together.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * The real core key dispatch (rrm_core.c), src/mods/jump/jump.c and src/mods/stems/stemctl.c, in the
 * order the modules subscribe (jump, then stems). A small player stand-in changes the pad mode and the
 * pages as stock does, sometimes only at the key's release; tracks load by the LOAD key or the browser
 * (seen by the poll); the stems control thread runs one 10 ms step at a time in lockstep with the test,
 * and its message-thread call waits in a queue until a random later event delivers it. Fixed seeds.
 * After every event a set of rules is checked (see fail_if below); the first break prints the seed and
 * the last events. See tests/host.h.
 */
#include "host.h"
#undef A_MM_INSTANCE
#undef A_MM_CALLONMSG
static void *t_mm = &t_mm;
static void *t_callonmsg(void *mm, void *(*fn)(void *), void *a);
#define A_MM_INSTANCE ((uintptr_t)&t_mm)
#define A_MM_CALLONMSG ((uintptr_t)t_callonmsg)
static uintptr_t t_dj;
static void *t_getinst(void) { return &t_dj; }
#undef A_DJ_GETINSTANCE
#define A_DJ_GETINSTANCE ((uintptr_t)t_getinst)
#include "host_core.h"

static void t_led(void *p, void *l) { (void)p; (void)l; }
#undef UIP_SLOT_LED
#undef UIP_ORIG_LED
#undef UIP_VTBL
#undef PI_VTBL
#undef A_DJ_BEATJUMP
#define UIP_SLOT_LED ((uintptr_t)&t_slot[2])
#define UIP_ORIG_LED ((uintptr_t)t_led)
#define UIP_VTBL 0x11
#define PI_VTBL 0x22
static int t_bj(void *dj, int ch, int n) { (void)dj; (void)ch; (void)n; return 1; }
#define A_DJ_BEATJUMP ((uintptr_t)t_bj)

/* virtual clock for both modules; the control thread's 10 ms sleep is one lockstep turn */
static long t_ms = 1000000;
static long t_now(void) { return __atomic_load_n(&t_ms, __ATOMIC_ACQUIRE); }
static pthread_mutex_t t_L = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t t_C = PTHREAD_COND_INITIALIZER;
static int t_want, t_ran, t_parked;
static int t_usleep(unsigned u)
{
    (void)u; pthread_mutex_lock(&t_L);
    t_parked = 1; pthread_cond_broadcast(&t_C);
    while (t_ran == t_want) pthread_cond_wait(&t_C, &t_L);
    t_ran = t_want; t_parked = 0; pthread_mutex_unlock(&t_L); return 0;
}
static void tick(void)                              /* one turn of the control thread's loop */
{
    pthread_mutex_lock(&t_L); t_want++; pthread_cond_broadcast(&t_C);
    while (!(t_parked && t_ran == t_want)) pthread_cond_wait(&t_C, &t_L);
    pthread_mutex_unlock(&t_L);
}
#define rrm_now_ms() t_now()
#define usleep t_usleep
#include "../src/mods/stems/stemctl.c"
#undef usleep
#define __asm__(...)
#include "../src/mods/jump/jump.c"
#undef __asm__
#undef rrm_now_ms
int jf_bj_thunk(void *p, int n) { (void)p; (void)n; return 0; }

/* stand-ins for the rest of the player and the other modules */
static char t_pl[2][0x200], t_inn[2][0x200];
void rrm_thread_background(const char *w) { (void)w; }
int rrm_thread_set_affinity(unsigned long m) { (void)m; return 0; }
unsigned long rrm_thread_affinity(void) { return 1; }
void rrm_menu_readout_text(const char *t) { (void)t; }
int rrm_menu_readout_ok(void) { return 1; }
void smx_audible(int d, unsigned m) { (void)d; (void)m; }
int smx_confirmed(int d) { (void)d; return 0; }
int rrp_deck_innards(int d, uint32_t *p, uint32_t *i) { *p = (uintptr_t)t_pl[d]; *i = (uintptr_t)t_inn[d]; return 0; }
int rrp_deck_slip(int d, int *s, int32_t *ms) { (void)d; *s = 0; *ms = -1; return 0; }
int rrp_peek(uint32_t a, void *o, size_t n)         /* only the two innards; a pointer is one word on the unit, two here */
{
    for (int d = 0; d < 2; d++) {
        uintptr_t b = (uintptr_t)t_inn[d];
        if (a < b || a + n > b + sizeof t_inn[d]) continue;
        if (a == b + PI_DJ) n = sizeof(void *);
        memcpy(o, (void *)a, n); return 0;
    }
    return -1;                                       /* the engine and the rest: not there, so far jumps are refused */
}
static uint32_t t_rec_id[2]; static int t_rec_state[2];
int rrp_deck_rec(int d, uint32_t *st, int *k, uint32_t *id) { *st = (uint32_t)t_rec_state[d]; *k = 2; *id = t_rec_id[d]; return 0; }

/* the message thread: a queue that a later event delivers; each entry remembers the press it was for */
#define QN 64
static struct { void *(*fn)(void *); void *a; int id, valid; long down; } t_q[QN]; static int t_qn;
static int sp_id[2], sp_valid[2]; static long sp_down[2];   /* the test's own view of the BEAT LOOP press */
static void *t_callonmsg(void *mm, void *(*fn)(void *), void *a)
{
    (void)mm; int d = (int)((uintptr_t)a & 1);
    if (t_qn < QN) { t_q[t_qn].fn = fn; t_q[t_qn].a = a; t_q[t_qn].id = sp_id[d]; t_q[t_qn].valid = sp_valid[d]; t_q[t_qn].down = sp_down[d]; t_qn++; }
    return NULL;
}

/* keys */
enum { K_HOTCUE, K_BEATLOOP, K_BEATJUMP, K_SLIPLOOP, K_PAD1, K_PAD4 = K_PAD1 + 3, K_SHIFT, K_LOAD, NK };
static const unsigned KID[NK] = { RRP_KEY_HOTCUE, RRP_KEY_BEATLOOP, RRP_KEY_BEATJUMP, RRP_KEY_SLIPLOOP, RRP_KEY_PAD1,
                                  RRP_KEY_PAD1 + 1, RRP_KEY_PAD1 + 2, RRP_KEY_PAD4, RRP_KEY_SHIFT, RRP_KEY_LOAD };
static const char *KNM[NK] = { "HOTCUE", "BEATLOOP", "BEATJUMP", "SLIPLOOP", "PAD1", "PAD2", "PAD3", "PAD4", "SHIFT", "LOAD" };
static int held[2][NK], kept[2][NK], lazy[2][NK], bank_live[2], fresh[2], player_pads[2], seen_rec[2];
static int dispatch(int d, int k, unsigned op)      /* through the core's onKey hook: 1 = kept from the player */
{
    uint8_t b[40] = { 0 }; b[8] = (uint8_t)KID[k]; b[9] = (uint8_t)(KID[k] >> 8); b[10] = (uint8_t)(d + 1); b[11] = (uint8_t)op;
    return ((fn_onkey)t_slot[1])((void *)1, b) != 78;
}
#define MODE(d) I32(t_inn[d], PI_PADMODE)
#define BJPAGE(d) U8(t_inn[d], PI_PAGE_BEATJUMP)
static void player(int d, int k)                    /* what stock does with a pad-mode key it sees */
{
    int m = MODE(d);
    if (k == K_HOTCUE) MODE(d) = m == 0 ? 1 : 0;
    else if (k == K_BEATLOOP) { if (m == 2) U8(t_inn[d], PI_PAGE_BEATLOOP) ^= 1; else if (!player_pads[d]) MODE(d) = 2; }
    else if (k == K_SLIPLOOP) MODE(d) = 3;
    else if (k == K_BEATJUMP) { if (m == 4) BJPAGE(d) ^= 1; else MODE(d) = 4; }
}
static void pads_list(int d) { U32(t_inn[d], PI_PADLIST) = player_pads[d] ? 1 : (uintptr_t)t_inn[d] + PI_PADLIST; }
static void load(int d) { t_rec_id[d]++; t_rec_state[d] = 7; }

/* the rules */
static unsigned seed_now, ev_now; static char trace[48][96]; static int ntrace; static int broke;
static void T(const char *f, ...) { va_list a; va_start(a, f); vsnprintf(trace[ntrace++ % 48], sizeof trace[0], f, a); va_end(a); }
static void fail_if(int bad, const char *rule)
{
    if (!bad || broke) return;
    broke = 1;
    printf("     BROKEN: %s\n     seed %u, event %u; the last events:\n", rule, seed_now, ev_now);
    for (int i = ntrace > 48 ? ntrace - 48 : 0; i < ntrace; i++) printf("       %s\n", trace[i % 48]);
}
struct snap { int bank3, own[4], own_key, back, ret, on, pending; unsigned muted, sown_keys; int sown[4]; };
static struct snap take(int d)
{
    struct snap s; memset(&s, 0, sizeof s);
    s.bank3 = g_j[d].bank3; s.own_key = g_j[d].own_key; s.back = g_j[d].back; s.ret = g_j[d].ret;
    s.on = ALD(g_dk[d].on); s.pending = ALD(g_dk[d].pending); s.muted = ALD(g_dk[d].muted); s.sown_keys = ALD(g_dk[d].own_keys);
    for (int p = 0; p < 4; p++) { s.own[p] = g_j[d].own[p]; s.sown[p] = g_dk[d].own[p]; }
    return s;
}
static void rules_always(void)
{
    for (int d = 0; d < 2; d++) {
        int b = g_j[d].bank3;
        fail_if(b != 0 && b != 3 && b != 4, "R1 the jump page is 0, 3 or 4");
        fail_if(b == 4 && !g_far, "R1 no page 4 without the far jump");
        for (int p = 0; p < 4; p++)
            fail_if(!held[d][K_PAD1 + p] && (g_j[d].own[p] || g_dk[d].own[p]), "R2 a pad that is up is owned by nobody");
        fail_if(!held[d][K_BEATJUMP] && g_j[d].own_key, "R2 BEAT JUMP is up: jump does not own it");
        unsigned ok = ALD(g_dk[d].own_keys);
        fail_if(ok & ~0xFu, "R2 stems owns only pad-mode keys");
        for (int k = 0; k < 4; k++) fail_if((ok & (1u << k)) && !held[d][K_HOTCUE + k], "R2 a pad-mode key stems owns is still down");
    }
}

static unsigned rs;
static unsigned rnd(unsigned n) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs % n; }
static int on_after_load, entered, stems_entries, page_returns, loads_seen;

static void key_event(int d)
{
    /* weights: the pad-mode keys most, LOAD least, so pages and long presses happen often */
    static const int W[NK] = { 6, 6, 10, 3, 2, 2, 2, 2, 2, 1 };
    int k = 0, o = 1 - d, w = (int)rnd(36);
    while (w >= W[k]) w -= W[k++];
    struct snap before = take(d), other = take(o);
    int on0 = before.on, b0 = before.bank3, m0 = MODE(d), pg0 = BJPAGE(d), shift = held[d][K_SHIFT];
    unsigned op;
    if (!held[d][k]) op = RRP_OP_DOWN;
    else op = !kept[d][k] && rnd(5) == 0 ? RRP_OP_HOLD : rnd(8) == 0 ? RRP_OP_CANCEL : RRP_OP_UP;
    int r = dispatch(d, k, op);
    T("t=%ld deck %d %s %s -> %s (mode %d page %d, jump %d, stems %d)", t_now(), d + 1, KNM[k],
      op == RRP_OP_DOWN ? "DOWN" : op == RRP_OP_UP ? "UP" : op == RRP_OP_HOLD ? "HOLD" : "CANCEL", r ? "kept" : "player", m0, pg0, g_j[d].bank3, ALD(g_dk[d].on));
    if (op == RRP_OP_DOWN) {
        held[d][k] = 1; kept[d][k] = r;
        if (k == K_BEATLOOP) { sp_id[d]++; sp_valid[d] = !on0; sp_down[d] = t_now(); }
        if (k == K_HOTCUE || k == K_BEATJUMP || k == K_SLIPLOOP) sp_valid[d] = 0;
        if (!r) {
            if (k >= K_PAD1 && k <= K_PAD4) { player_pads[d]++; pads_list(d); }
            else if (k == K_LOAD) load(d);
            else if (k <= K_SLIPLOOP) { lazy[d][k] = rnd(4) == 0; if (!lazy[d][k]) player(d, k); }
        }
        if (k == K_LOAD) { fail_if(g_j[d].bank3 || g_j[d].back || g_j[d].ret, "R3 LOAD leaves page 3 / 4 and forgets the page"); fresh[d] = 1; }
        if (k >= K_PAD1 && k <= K_PAD4 && shift && b0) { fail_if(g_j[d].bank3 != 0, "R4 SHIFT + pad leaves the page"); fresh[d] = 1; }
    } else if (op != RRP_OP_HOLD) {
        fail_if(r != kept[d][k], "R5 the release of a press goes where its press went");
        held[d][k] = 0;
        if (k == K_BEATLOOP) sp_valid[d] = 0;
        if (!kept[d][k] && k >= K_PAD1 && k <= K_PAD4) { player_pads[d]--; pads_list(d); }
        if (!kept[d][k] && k <= K_SLIPLOOP && lazy[d][k]) { lazy[d][k] = 0; player(d, k); }
    } else fail_if(r, "R5 a HOLD of a press the player saw is the player's");
    /* a page comes back only from the BEAT JUMP press that starts it, while the deck has no page to remember */
    if (!b0 && g_j[d].bank3) {
        if (fresh[d]) fail_if(!(k == K_BEATJUMP && op == RRP_OP_DOWN && m0 == 4 && pg0 == 1 && g_j[d].bank3 == 3),
                              "R6 after a load or SHIFT + pad the page never comes back by itself");
        if (!g_remember) fail_if(!(k == K_BEATJUMP && op == RRP_OP_DOWN && m0 == 4 && pg0 == 1 && g_j[d].bank3 == 3),
                                 "R10 jump_remember off: a page only starts from BEAT JUMP on the player's page 2");
        if (!(k == K_BEATJUMP && op == RRP_OP_DOWN)) page_returns++;
        if (k == K_BEATJUMP && op == RRP_OP_DOWN && m0 == 4 && pg0 == 1) fresh[d] = 0;
    }
    fail_if(!on0 && ALD(g_dk[d].on), "R7 stems mode starts only on the message thread");
    struct snap now = take(o);
    fail_if(memcmp(&now, &other, sizeof now) != 0, "R8 a key on one deck leaves the other deck alone");
}

static void deliver(void)
{
    int d = (int)((uintptr_t)t_q[0].a & 1), o = 1 - d;
    struct snap other = take(o);
    int on0 = ALD(g_dk[d].on), id = t_q[0].id, valid = t_q[0].valid; long down = t_q[0].down;
    void *(*fn)(void *) = t_q[0].fn; void *a = t_q[0].a;
    memmove(&t_q[0], &t_q[1], sizeof t_q[0] * (size_t)--t_qn);
    fn(a);
    int on1 = ALD(g_dk[d].on);
    T("t=%ld deck %d message delivered (press %d of %d, %s) -> stems %d", t_now(), d + 1, id, sp_id[d], valid && sp_valid[d] ? "still held" : "no longer held", on1);
    if (!on0 && on1) {
        stems_entries++;
        fail_if(!valid || id != sp_id[d] || !sp_valid[d], "R9 stems mode only for the press still held: not released, replaced, cancelled or another track");
        fail_if(t_now() - down < SCT_HOLD_MS, "R9 stems mode only after the long press time");
        fail_if(!bank_live[d], "R9 stems mode only with stems for the track");
    }
    struct snap now = take(o);
    fail_if(memcmp(&now, &other, sizeof now) != 0, "R8 a message for one deck leaves the other deck alone");
}

static void poll_event(void)                        /* the stems module's poll and jump's own poll */
{
    for (int d = 0; d < 2; d++) {
        if (t_rec_state[d] == 7) t_rec_state[d] = rnd(2) ? 18 : 7;
        unsigned key = t_rec_id[d] * 32u + (unsigned)t_rec_state[d];
        if ((unsigned)seen_rec[d] != key) { seen_rec[d] = (int)key; sct_load(d); sp_valid[d] = 0; bank_live[d] = 0; sct_bank(d, 0); }
    }
    uint32_t id0 = t_rec_id[0], id1 = t_rec_id[1]; int s0 = t_rec_state[0], s1 = t_rec_state[1];
    static uint32_t jid[2]; static int js[2];
    jump_poll();
    for (int d = 0; d < 2; d++) {
        uint32_t id = d ? id1 : id0; int st = d ? s1 : s0;
        if (id != jid[d] || st != js[d]) {
            loads_seen++;
            fail_if(g_j[d].bank3 || g_j[d].back || g_j[d].ret, "R3 a load seen by the poll leaves page 3 / 4 and forgets the page");
            fresh[d] = 1; jid[d] = id; js[d] = st;
        }
    }
    T("t=%ld poll (records %u/%d %u/%d)", t_now(), id0, s0, id1, s1);
}

static void run_seed(unsigned seed, int events)
{
    seed_now = seed; rs = seed * 2654435761u + 1; ntrace = 0; g_far = (int)(seed % 3); g_remember = seed % 4 != 0;   /* jump_remember on in 3 seeds of 4 */
    for (int i = 0; i < events && !broke; i++) {
        ev_now = (unsigned)i;
        unsigned e = rnd(100);
        if (e < 55) key_event((int)rnd(2));
        else if (e < 70) { static const long STEP[6] = { 5, 50, 200, 400, 600, 1200 }; long s = STEP[rnd(6)]; __atomic_add_fetch(&t_ms, s, __ATOMIC_RELEASE); tick(); T("t=%ld time +%ld, control step", t_now(), s); }
        else if (e < 80) { tick(); T("t=%ld control step", t_now()); }
        else if (e < 88) { if (t_qn) deliver(); }
        else if (e < 93) poll_event();
        else if (e < 94) { int d = (int)rnd(2); load(d); T("t=%ld deck %d browser load", t_now(), d + 1); }
        else if (e < 98) { int d = (int)rnd(2), live = (int)rnd(2); bank_live[d] = live; sct_bank(d, live); if (!live) sp_valid[d] = 0; T("t=%ld deck %d stems bank %s", t_now(), d + 1, live ? "live" : "gone"); }
        else { int d = (int)rnd(2); MODE(d) = (int)rnd(5); BJPAGE(d) = (uint8_t)rnd(2); T("t=%ld deck %d the player sets mode %d page %d", t_now(), d + 1, MODE(d), BJPAGE(d)); }
        rules_always();
    }
    /* every key up: nothing may stay owned */
    for (int d = 0; d < 2; d++)
        for (int k = 0; k < NK; k++) if (held[d][k] && !broke) {
            int r = dispatch(d, k, RRP_OP_UP);
            T("deck %d %s UP at the end -> %s", d + 1, KNM[k], r ? "kept" : "player");
            fail_if(r != kept[d][k], "R5 the release of a press goes where its press went");
            held[d][k] = 0;
        }
    rules_always();
    /* next seed from a clean player: drop the queue, every deck stock */
    t_qn = 0;
    for (int d = 0; d < 2; d++) {
        sct_reset(d, "next seed"); sct_bank(d, 0); bank_live[d] = 0; sp_valid[d] = 0; fresh[d] = 0; player_pads[d] = 0; pads_list(d);
        memset((void *)&g_j[d], 0, sizeof g_j[d]); memset((void *)g_dk[d].own, 0, sizeof g_dk[d].own); g_dk[d].own_keys = 0;
        MODE(d) = 0; BJPAGE(d) = 0; memset(lazy[d], 0, sizeof lazy[d]);
    }
    g_shift[1] = g_shift[2] = 0;
}

int main(int argc, char **argv)
{
    int seeds = argc > 1 ? atoi(argv[1]) : 50, events = argc > 2 ? atoi(argv[2]) : 2000;
    for (int d = 0; d < 2; d++) {
        U32(t_pl[d], 0) = UIP_VTBL; U32(t_pl[d], UIP_INNARDS) = (uintptr_t)t_inn[d]; U8(t_pl[d], UIP_CH) = (uint8_t)(d + 1);
        U32(t_inn[d], 0) = PI_VTBL; U8(t_inn[d], PI_DECK_BYTE) = (uint8_t)(d + 1); pads_list(d);
        *(void **)(t_inn[d] + PI_DJ) = &t_dj; t_rec_state[d] = 18; t_rec_id[d] = 100 + (unsigned)d;
    }
    t_stock_core();
    CHECK(rrm_onkey_install() == 0, "Z0 the core's key hook is in");
    rrm_onkey_subscribe(jump_key); g_on = 1; g_led = -1;          /* module order: jump before stems */
    CHECK(sct_init() == 0, "Z0 the stems control thread is made");
    sct_start(1);
    for (int d = 0; d < 2; d++) { AST(g_dk[d].inn, (uintptr_t)t_inn[d]); AST(g_dk[d].player, (uintptr_t)t_pl[d]); }
    pthread_mutex_lock(&t_L); while (!t_parked) pthread_cond_wait(&t_C, &t_L); pthread_mutex_unlock(&t_L);
    poll_event();                                                 /* jump's poll sees the first records */
    for (unsigned s = 1; s <= (unsigned)seeds && !broke; s++) run_seed(s, events);
    printf("     %d seeds x %d events: stems mode entered %d times, a page came back %d times, %d loads seen by the poll\n",
           seeds, events, stems_entries, page_returns, loads_seen);
    (void)on_after_load; (void)entered;
    CHECK(!broke, "Z1 every rule held after every event (R1-R9: pages, ownership, releases, loads, SHIFT + pad, stems entry, decks apart)");
    CHECK(stems_entries > 50 && page_returns > 50, "Z2 the random runs reached stems mode and remembered pages often enough to mean something");
    RESULT();
}
