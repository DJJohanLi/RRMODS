/* host_stems_test.c -- XDJ-RR Mods: host test of the stems start-up and long press (src/mods/stems/stems.c, stemctl.c).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * A refused start leaves no hook and no thread; a long press that reaches the message thread late
 * does not apply to a newer press or another track. The bank, cache and mix files are stand-ins
 * that do nothing. See tests/host.h.
 */
#include "host.h"
#undef A_MM_INSTANCE
#undef A_MM_CALLONMSG
static void *t_mm = &t_mm;
static void *t_callonmsg(void *mm, void *(*fn)(void *), void *a);
#define A_MM_INSTANCE ((uintptr_t)&t_mm)
#define A_MM_CALLONMSG ((uintptr_t)t_callonmsg)
#include "host_core.h"

static void t_led(void *p, void *l) { (void)p; (void)l; }
static uintptr_t t_stream(void *s, uintptr_t p, float *o, uintptr_t n) { (void)s; (void)p; (void)o; return n; }
#undef UIP_SLOT_LED
#undef UIP_ORIG_LED
#undef PCMR_SLOT_STREAMAT
#undef PCMR_STREAMAT
#undef UIP_VTBL
#undef PI_VTBL
#define UIP_SLOT_LED ((uintptr_t)&t_slot[2])
#define UIP_ORIG_LED ((uintptr_t)t_led)
#define PCMR_SLOT_STREAMAT ((uintptr_t)&t_slot[3])
#define PCMR_STREAMAT ((uintptr_t)t_stream)
#define UIP_VTBL 0x11
#define PI_VTBL 0x22
static void stock(void) { t_stock_core(); t_slot[2] = UIP_ORIG_LED; t_slot[3] = PCMR_STREAMAT; g_onkey_on = 0; g_nonkeyfn = 0; t_mp_n = t_mp_fail = 0; }
static int is_stock(void) { return t_slot[2] == UIP_ORIG_LED && t_slot[3] == PCMR_STREAMAT; }

/* threads: count the live ones, refuse creation number t_th_fail */
static int t_th_n, t_th_fail, t_th_live;
typedef struct { void *(*f)(void *); void *a; } th_arg;
static void *t_th_run(void *p) { th_arg a = *(th_arg *)p; free(p); void *r = a.f(a.a); __atomic_sub_fetch(&t_th_live, 1, __ATOMIC_SEQ_CST); return r; }
static int t_create(pthread_t *t, const pthread_attr_t *at, void *(*f)(void *), void *a)
{
    if (++t_th_n == t_th_fail) return EAGAIN;
    th_arg *p = malloc(sizeof *p); p->f = f; p->a = a; __atomic_add_fetch(&t_th_live, 1, __ATOMIC_SEQ_CST);
    return pthread_create(t, at, t_th_run, p);
}
static int live_after(int ms, int want) { for (int i = 0; i < ms / 10 && __atomic_load_n(&t_th_live, __ATOMIC_SEQ_CST) != want; i++) usleep(10000); return __atomic_load_n(&t_th_live, __ATOMIC_SEQ_CST); }
#define pthread_create t_create
#include "../src/mods/stems/stemctl.c"
#undef led
#define g_go g_go_worker
#define rec stems_rec
#include "../src/mods/stems/stems.c"
#undef g_go
#undef pthread_create

/* the rest of the stems files and the platform: nothing loaded, nothing to do */
int rrm_thread_set_affinity(unsigned long m) { (void)m; return 0; }
unsigned long rrm_thread_affinity(void) { return 1; }
int rrp_peek(uint32_t a, void *o, size_t n) { (void)a; (void)o; (void)n; return -1; }
int rrp_deck_rec(int d, uint32_t *st, int *k, uint32_t *id) { (void)d; (void)st; (void)k; (void)id; return -1; }
int rrp_deck_path(int d, char *o, size_t n) { (void)d; (void)o; (void)n; return -1; }
int rrp_deck_slip(int d, int *s, int32_t *ms) { (void)d; (void)s; (void)ms; return -1; }
const char *rrp_media_root(void) { return "/nowhere"; }
int stm_bank_find(const char *r, int k, uint32_t i, const char *p, struct stm_bank *b, char *w, size_t n) { (void)r; (void)k; (void)i; (void)p; (void)b; (void)w; (void)n; return -1; }
void stm_bank_free(struct stm_bank *b) { (void)b; }
int stm_src_shift(const char *p, struct stm_src *s, char *w, size_t n) { (void)p; (void)s; (void)w; (void)n; return -1; }
int stc_attach(int d, const struct stm_bank *b, char *w, size_t n) { (void)d; (void)b; (void)w; (void)n; return -1; }
void stc_detach(int d, const char *w) { (void)d; (void)w; }
int stc_release(int d) { (void)d; return 0; }
int stc_work(void) { return 0; }
int stc_live(int d) { (void)d; return 0; }
void stc_roles(int d, unsigned m) { (void)d; (void)m; }
void stc_prio(int d, unsigned m) { (void)d; (void)m; }
void stc_set_cues(int d, const uint32_t *f) { (void)d; (void)f; }
void stc_hint_play(int d, uint32_t f, uint32_t n) { (void)d; (void)f; (void)n; }
int ssy_work(void) { return 0; }
void ssy_stop(int d) { (void)d; }
void ssy_arm(int d, int32_t s, uint32_t n) { (void)d; (void)s; (void)n; }
void ssy_feed(int d, uint32_t p, const float *o, uint32_t n) { (void)d; (void)p; (void)o; (void)n; }
void ssy_get_stats(int d, struct ssy_stats *s) { (void)d; memset(s, 0, sizeof *s); }
void smx_audible(int d, unsigned m) { (void)d; (void)m; }
unsigned smx_get_audible(int d) { (void)d; return SMX_ALL; }
void smx_mode(int m) { (void)m; }
int smx_get_mode(void) { return SMX_SUM; }
int smx_confirmed(int d) { (void)d; return 0; }
unsigned smx_roles_needed(int d) { (void)d; return 0; }
void smx_attach(int d, int32_t s, float h) { (void)d; (void)s; (void)h; }
void smx_clear_stats(int d) { (void)d; }
void smx_get_stats(int d, struct smx_stats *s) { (void)d; memset(s, 0, sizeof *s); }
void smx_get_slot_stats(int d, int j, struct smx_stats *s) { (void)d; (void)j; memset(s, 0, sizeof *s); }
int64_t smx_frame(int d, uint32_t p) { (void)d; return (int64_t)p; }
int smx_process_at(int d, int j, uint32_t p, float *o, uint32_t n) { (void)d; (void)j; (void)p; (void)o; (void)n; return 0; }

/* the message thread: runs the call at once, or after t_late has had its turn */
static void (*volatile t_late)(void); static int t_msgs;
static void *t_callonmsg(void *mm, void *(*fn)(void *), void *a) { (void)mm; void (*late)(void) = __atomic_load_n(&t_late, __ATOMIC_ACQUIRE); if (late) late(); void *r = fn(a); __atomic_add_fetch(&t_msgs, 1, __ATOMIC_SEQ_CST); return r; }

static char t_pl[2][0x200], t_inn[2][0x200];
static int key(unsigned id, unsigned ch, unsigned op)
{ uint8_t k[40] = { 0 }; k[8] = (uint8_t)id; k[9] = (uint8_t)(id >> 8); k[10] = (uint8_t)ch; k[11] = (uint8_t)op; return ((fn_onkey)t_slot[1])((void *)1, k); }
static void press_again(void) { key(RRP_KEY_BEATLOOP, 1, RRP_OP_UP); key(RRP_KEY_BEATLOOP, 1, RRP_OP_DOWN); key(RRP_KEY_BEATLOOP, 1, RRP_OP_UP); }
static void new_track(void) { sct_reset(0, "track load"); sct_bank(0, 1); }
static void released(void) { key(RRP_KEY_BEATLOOP, 1, RRP_OP_UP); }
static void other_key(void) { key(RRP_KEY_HOTCUE, 1, RRP_OP_DOWN); key(RRP_KEY_HOTCUE, 1, RRP_OP_UP); }
static void no_bank(void) { sct_bank(0, 0); }

static int two_kept(void)                            /* two pad-mode presses kept while stems mode is on */
{
    __atomic_store_n((int32_t *)(t_inn[0] + PI_PADMODE), 0, __ATOMIC_RELAXED);
    int a = key(RRP_KEY_HOTCUE, 1, RRP_OP_DOWN);      /* leaves stems mode, keeps its release */
    AST(g_dk[0].on, 1);                               /* a queued long press enters stems mode again */
    __atomic_store_n((int32_t *)(t_inn[0] + PI_PADMODE), 3, __ATOMIC_RELAXED);
    int b = key(RRP_KEY_SLIPLOOP, 1, RRP_OP_DOWN);    /* leaves it too; both releases must stay ours */
    int ar = key(RRP_KEY_HOTCUE, 1, RRP_OP_UP), br = key(RRP_KEY_SLIPLOOP, 1, RRP_OP_UP);
    return a == 1 && b == 1 && ar == 1 && br == 1;
}

static int hold(void (*late)(void))                 /* BEAT LOOP held on deck 1; 1 = stems mode came on */
{
    int m0 = __atomic_load_n(&t_msgs, __ATOMIC_SEQ_CST);
    AST(g_dk[0].on, 0); sct_bank(0, 1); __atomic_store_n(&t_late, late, __ATOMIC_RELEASE);
    __atomic_store_n((int32_t *)(t_inn[0] + PI_PADMODE), 0, __ATOMIC_RELAXED);
    __atomic_store_n(t_inn[0] + PI_PAGE_BEATLOOP, 0, __ATOMIC_RELAXED);
    key(RRP_KEY_BEATLOOP, 1, RRP_OP_DOWN);
    __atomic_store_n((int32_t *)(t_inn[0] + PI_PADMODE), 2, __ATOMIC_RELAXED); later(600);
    for (int i = 0; i < 100 && __atomic_load_n(&t_msgs, __ATOMIC_SEQ_CST) == m0; i++) usleep(10000);
    usleep(20000); __atomic_store_n(&t_late, NULL, __ATOMIC_RELEASE); key(RRP_KEY_BEATLOOP, 1, RRP_OP_UP);
    return ALD(g_dk[0].on);
}

int main(void)
{
    /* F18: each thing the start needs fails in turn */
    int base = 0, rc;
    for (int d = 0; d < 2; d++) {                              /* the player records, before any thread */
        U32(t_pl[d], 0) = UIP_VTBL; U32(t_pl[d], UIP_INNARDS) = (uintptr_t)t_inn[d]; U8(t_pl[d], UIP_CH) = (uint8_t)(d + 1);
        U32(t_inn[d], 0) = PI_VTBL; U8(t_inn[d], PI_DECK_BYTE) = (uint8_t)(d + 1); U32(t_inn[d], PI_PADLIST) = (uintptr_t)t_inn[d] + PI_PADLIST;
    }
    stock(); t_th_n = 0; t_th_fail = 1; rc = st_init(); t_th_fail = 0;
    CHECK(rc != 0 && is_stock() && live_after(500, base) == base, "F18 the first thread cannot be made: refused, no hook, no thread");
    base = live_after(0, base);
    stock(); t_slot[2] = 1; rc = st_init(); t_slot[2] = UIP_ORIG_LED;
    CHECK(rc != 0 && is_stock() && live_after(500, base) == base, "F18 the LED slot is not stock: refused, no stems hook, no thread left");
    base = live_after(0, base);
    stock(); t_slot[1] = 1; rc = st_init(); t_slot[1] = KM_ORIG_ONKEY;
    CHECK(rc != 0 && is_stock() && live_after(500, base) == base, "F18 the key slot is not stock: the same");
    base = live_after(0, base);
    stock(); t_th_n = 0; t_th_fail = 2; rc = st_init(); t_th_fail = 0;
    CHECK(rc != 0 && is_stock() && live_after(500, base) == base, "F18 the second thread cannot be made: the same");
    key(RRP_KEY_BEATLOOP, 1, RRP_OP_DOWN); CHECK(g_nonkeyfn == 0 && !sct_busy(0, RRP_KEY_BEATLOOP), "F18 after a refusal the keys have no stems handler");
    base = live_after(0, base);
    stock(); rc = st_init(); CHECK(rc == 0 && !is_stock() && g_nonkeyfn == 1 && live_after(100, base + 2) == base + 2, "F18 all stock: stems start, hooks in, two threads");

    /* F05: the long press */
    for (int d = 0; d < 2; d++) { AST(g_dk[d].inn, (uintptr_t)t_inn[d]); AST(g_dk[d].player, (uintptr_t)t_pl[d]); }
    CHECK(!g_dk[0].on && !g_dk[1].on, "F05 no key pressed: no deck enters stems mode on its own");
    CHECK(hold(NULL) == 1 && I32(t_inn[0], PI_PADMODE) == 0, "F05 a plain long press: stems mode, the pad mode put back");
    CHECK(hold(press_again) == 0 && I32(t_inn[0], PI_PADMODE) == 2, "F05 the key is pressed again before the message thread runs: not entered, the player's mode stays");
    CHECK(hold(released) == 0, "F05 released before the message thread runs: not entered");
    CHECK(hold(other_key) == 0, "F05 another pad-mode key before the message thread runs: not entered");
    CHECK(hold(new_track) == 0, "F05 another track comes in before the message thread runs: not entered");
    CHECK(hold(no_bank) == 0, "F05 the stems went before the message thread ran: not entered");
    CHECK(hold(NULL) == 1, "F05 the next long press works");
    CHECK(two_kept(), "F05 two kept pad-mode presses: both releases stay stems'");
    RESULT();
}
