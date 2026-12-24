/* host_jump_test.c -- XDJ-RR Mods: host test of src/mods/jump/jump.c (issue #4: page remembered, page LEDs, readout text).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Keys run through the module's own handler and then through a small copy of what the player's key
 * code does with the pad-mode keys (pages and modes only). See tests/host.h.
 */
#include "host.h"
#include "../src/mods/menu/menu.h"
#include "../src/mods/stems/stemctl.h"
#undef A_DJ_BEATJUMP
#undef UIP_VTBL
#undef UIP_SLOT_LED
static int t_bj(void *dj, int ch, int n);
static uintptr_t t_led_slot = UIP_ORIG_LED;
#define A_DJ_BEATJUMP ((uintptr_t)t_bj)
#define UIP_VTBL 0x11
#define UIP_SLOT_LED ((uintptr_t)&t_led_slot)
#define __asm__(...)
#include "../src/mods/jump/jump.c"
#undef __asm__
int jf_bj_thunk(void *p, int n) { (void)p; (void)n; return 0; }

static char t_inn[2][0x100]; static uintptr_t t_dj; static int t_last, t_calls; static char t_shown[16];
static int t_bj(void *dj, int ch, int n) { (void)dj; (void)ch; t_last = n; t_calls++; return 1; }
void *rrm_dj(void) { return &t_dj; }
int rrm_cfg_on(const char *k, int d) { (void)k; return d; }
int rrm_onkey_install(void) { return 0; }
void rrm_onkey_subscribe(rrm_onkey_fn f) { (void)f; }
int rrm_patch_all(const rrm_patch *p, int n) { (void)p; (void)n; return -1; }
void rrm_thread_tag(const char *a, const char *b) { (void)a; (void)b; }
void rrm_thread_background(const char *w) { (void)w; }
int rrm_thread_set_affinity(unsigned long m) { (void)m; return 0; }
unsigned long rrm_thread_affinity(void) { return 1; }
void rrm_menu_readout_text(const char *t) { snprintf(t_shown, sizeof t_shown, "%.8s", t); }      /* as menu.c's ro_draw cuts it */
int rrm_menu_readout_ok(void) { return 1; }
int rrp_peek(uint32_t a, void *o, size_t n)         /* a pointer is one word on the unit, two here */
{ if (a == (uintptr_t)t_inn[0] + PI_DJ || a == (uintptr_t)t_inn[1] + PI_DJ) n = sizeof(void *); memcpy(o, (void *)a, n); return 0; }
int rrp_deck_innards(int d, uint32_t *p, uint32_t *i) { *p = 1; *i = (uintptr_t)t_inn[d]; return 0; }
int rrp_deck_slip(int d, int *s, int32_t *ms) { (void)d; *s = 0; *ms = -1; return 0; }
static int t_stems, t_stems_key; static int t_led = -1, t_per;
static int t_rec_valid, t_rec_kind, t_rec_state; static uint32_t t_rec_id;
int rrp_deck_rec(int d, uint32_t *st, int *k, uint32_t *id)
{
    (void)d; if (!t_rec_valid) return -1;
    *st = (uint32_t)t_rec_state; *k = t_rec_kind; *id = t_rec_id; return 0;
}
int sct_busy(int d, unsigned id) { return d == 0 && (t_stems || t_stems_key == (int)id); }
void sct_state(int d, int *on, unsigned *m, int *b) { *on = d == 0 && t_stems; *m = 0; *b = 0; }
int sct_led_chain(void (*f)(void *, void *)) { (void)f; return -1; }
void sct_led(void *l, unsigned id, unsigned ch, int state, int per, int rgb) { (void)l; (void)ch; (void)rgb; if (id == LED_BEATJUMP) { t_led = state; t_per = per; } }

#define MODE(d) I32(t_inn[d], PI_PADMODE)
#define PAGE(d) U8(t_inn[d], PI_PAGE_BEATJUMP)
static int t_lazy;                                  /* the player sets the mode only after the key's release */
static void player(int d, unsigned id) { if (id == RRP_KEY_BEATJUMP) { if (MODE(d) == 4) PAGE(d) ^= 1; else MODE(d) = 4; } else if (id == RRP_KEY_HOTCUE) MODE(d) = 0; else if (id == RRP_KEY_BEATLOOP) MODE(d) = 2; else if (id == RRP_KEY_SLIPLOOP) MODE(d) = 3; }
static int tap(int d, unsigned id)                  /* press and release; 1 = kept from the player */
{
    int kept = jump_key(id, (unsigned)d + 1, RRP_OP_DOWN, 0);
    if (!kept && !t_stems_key && !t_lazy) player(d, id);
    jump_key(id, (unsigned)d + 1, RRP_OP_UP, 0); if (!kept && t_lazy) player(d, id);
    return kept;
}
static int pad1(int d) { int c = t_calls; return tap(d, RRP_KEY_PAD1) && t_calls == c + 1 ? t_last : 0; }     /* our jump, or 0: the player's pad */
static void page3(int d) { tap(d, RRP_KEY_LOAD); g_j[d].bank3 = 0; MODE(d) = 4; PAGE(d) = 1; tap(d, RRP_KEY_BEATJUMP); }
static const struct { uintptr_t vt; char pad[0x100]; } t_pl1 = { 0x11, { 0 } };

int main(void)
{
    static char pl[0x100]; memcpy(pl, &t_pl1, sizeof pl); U8(pl, UIP_CH) = 1; g_far = 2; g_on = 1; g_remember = 1;   /* jump_remember = on (J1-J10) */
    for (int d = 0; d < 2; d++) *(void **)(t_inn[d] + PI_DJ) = &t_dj;
    page3(0); CHECK(pad1(0) == -16, "J1 page 3: pad 1 jumps -16");
    static const unsigned AWAY[3] = { RRP_KEY_HOTCUE, RRP_KEY_BEATLOOP, RRP_KEY_SLIPLOOP }; int ok = 1;
    for (int i = 0; i < 3; i++) { page3(0); tap(0, AWAY[i]); ok &= pad1(0) == 0; t_shown[0] = 0; ok &= !tap(0, RRP_KEY_BEATJUMP) && !strcmp(t_shown, "PAGE 3") && pad1(0) == -16; }
    CHECK(ok, "J2 HOT CUE / BEAT LOOP / SLIP LOOP and back with BEAT JUMP: page 3 is still there, shown, the press reached the player");
    page3(0); tap(0, RRP_KEY_BEATJUMP); int p4 = g_j[0].bank3; tap(0, RRP_KEY_HOTCUE); tap(0, RRP_KEY_BEATJUMP);
    CHECK(p4 == 4 && g_j[0].bank3 == 4 && !strcmp(t_shown, "PAGE 4"), "J3 the same for page 4");
    tap(0, RRP_KEY_BEATJUMP); CHECK(g_j[0].bank3 == 0 && PAGE(0) == 0, "J3 and BEAT JUMP on page 4 goes to page 1 as before");
    page3(0); page3(1); tap(0, RRP_KEY_HOTCUE); CHECK(g_j[1].bank3 == 3 && pad1(1) == -16, "J4 the other deck keeps its own page");
    tap(0, RRP_KEY_LOAD); tap(0, RRP_KEY_BEATJUMP); CHECK(!g_j[0].bank3 && pad1(0) == 0, "J5 a load in between: the stock page");
    t_rec_valid = 1; t_rec_kind = 2; t_rec_id = 7; t_rec_state = 18; jump_poll();
    page3(0); t_rec_state = 7; jump_poll();                   /* the browser's load: no LOAD key press */
    CHECK(!g_j[0].bank3 && !g_j[0].ret && !g_j[0].back, "J5b a load seen by the poll (same track again) leaves page 3 too");
    t_rec_valid = 0;
    page3(0); tap(0, RRP_KEY_HOTCUE); PAGE(0) = 0; tap(0, RRP_KEY_BEATJUMP); CHECK(!g_j[0].bank3, "J6 the player is on its page 1: so are the pads");
    page3(0); tap(0, RRP_KEY_HOTCUE); t_lazy = 1; tap(0, RRP_KEY_BEATJUMP); t_lazy = 0; CHECK(pad1(0) == -16, "J7 the player sets the mode late: the page is back at the first pad");
    page3(0); tap(0, RRP_KEY_HOTCUE); tap(0, RRP_KEY_BEATJUMP); tap(0, RRP_KEY_HOTCUE); CHECK(pad1(0) == 0 && pad1(0) == 0, "J8 in HOT CUE the pads are the player's");
    page3(0); jump_key(RRP_KEY_SHIFT, 1, RRP_OP_DOWN, 0); int s = pad1(0); jump_key(RRP_KEY_SHIFT, 1, RRP_OP_UP, 0);
    CHECK(s == 0 && pad1(0) == 0, "J9 SHIFT + pad still leaves the page for good");
    /* stems: BEAT LOOP held (stems puts the mode back to 4), then BEAT JUMP ends stems and is kept by it */
    page3(0); tap(0, RRP_KEY_BEATLOOP); MODE(0) = 4; t_stems = 1; CHECK(pad1(0) == 0, "J10 in stems mode the pads are the stems'");
    jump_key(RRP_KEY_BEATJUMP, 1, RRP_OP_DOWN, 0); t_stems = 0; t_stems_key = RRP_KEY_BEATJUMP; jump_key(RRP_KEY_BEATJUMP, 1, RRP_OP_UP, 0); t_stems_key = 0;
    CHECK(pad1(0) == -16, "J10 BEAT JUMP out of stems mode: page 3 again");
    /* jump_remember = off: as v1.1.0 */
    g_remember = 0; ok = 1;
    for (int i = 0; i < 3; i++) { page3(0); tap(0, AWAY[i]); tap(0, RRP_KEY_BEATJUMP); ok &= !g_j[0].bank3 && !g_j[0].back && pad1(0) == 0; }
    CHECK(ok, "J11 jump_remember off: HOT CUE / BEAT LOOP / SLIP LOOP leave page 3 for good, BEAT JUMP is the player's");
    g_remember = 1;
    /* item 14, page 4 phase: the whole beats from the matched landings (landed_beats) only with a figure that confirms them.
     * L = 0.3 beat late as a fraction; 3 quick landings with no line; the hold figure says 2.35 beats late. */
    { double c1 = lag_beats(0.3, 2.3, 1, 2.35, 0, 3), c2 = lag_beats(0.3, 3.3, 1, 2.35, 0, 3), c3 = lag_beats(0.3, 2.3, 0, 0, 0, 3),
             c4 = lag_beats(0.3, 2.3, 1, 2.35, 1, 3), c5 = lag_beats(0.3, 2.3, 1, 2.35, 0, 1);
      CHECK(c1 > 2.29 && c1 < 2.31, "P1 landings with no line, the hold figure within a quarter beat of their whole beats: 2.3 beats (L + 1 = 1.3 would leave a beat)");
      CHECK(c2 > 1.29 && c2 < 1.31, "P2 a landing matched to the wrong press (3.3, a beat over the hold figure): not used, the choice nearest the figure (1.3)");
      CHECK(c3 > 0.29 && c3 < 0.31, "P3 no hold or line figure to confirm them: not used, the fraction alone (0.3)");
      CHECK(c4 > 1.29 && c4 < 1.31 && c5 > 1.29 && c5 < 1.31, "P4 with a line, or one landing: as before (nearest the figure, 1.3)"); }

    /* LEDs: one second of refreshes */
    page3(0); jump_led(pl, t_inn); CHECK(t_led == 2 && t_per == 500, "L1 page 3: the even 500 ms blink");
    tap(0, RRP_KEY_BEATJUMP); int lit = 0, rise = 0, was = 1, blink = 0, n = 0;
    for (; n < 200; n++) { jump_led(pl, t_inn); if (t_led == 2) blink++; if (t_led == 1) { lit++; if (!was) rise++; } was = t_led == 1; later(5); }
    printf("     page 4 over 1 s: lit %d of %d looks, %d flashes, %d looks asked for the player's own blink\n", lit, n, rise, blink);
    CHECK(!blink && lit > 30 && lit < 70 && rise >= 1 && rise <= 3, "L2 page 4: two short flashes a second, not a slower blink of the same kind");

    /* the readout has 8 characters */
    static const int B[8] = { -16, 16, -32, 32, -64, 64, -128, 128 }; ok = 1;
    for (int i = 0; i < 8; i++) { do_jump(0, (uintptr_t)&t_dj, B[i]); const char *q = strchr(t_shown, ' '); if (!q || atoi(q + 1) != B[i]) { ok = 0; printf("     a jump of %+d shows \"%s\"\n", B[i], t_shown); } }
    CHECK(ok, "R1 every jump's number is whole on the readout");
    RESULT();
}
