/* host_refuse_test.c -- XDJ-RR Mods: host test of the patch groups (src/core/rrm_core.c) and of the Beat FX select module
 * (src/mods/rrfx/rrfx.c): a module that refuses leaves the player stock; the physical switch ends a gesture.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * See tests/host.h.
 */
#include "host.h"
static uintptr_t t_djobj; static void *t_mm; static void *t_dj(void) { return &t_djobj; }
#undef A_MM_INSTANCE
#undef A_DJ_GETINSTANCE
#define A_MM_INSTANCE ((uintptr_t)&t_mm)
#define A_DJ_GETINSTANCE ((uintptr_t)t_dj)
#include "host_core.h"

/* the stand-in player for rrfx: a mixer, its MasterInnards, the engine calls counted */
static int t_undo, t_set;
static int t_type(void *m, int s) { (void)m; (void)s; return 1; }
static int t_enable(void *m, int s) { (void)m; (void)s; return 1; }
static int t_beat(void *m, int d) { (void)m; (void)d; t_undo++; return 1; }
static int t_upd(void *m, int b) { (void)m; (void)b; return 1; }
static void *t_getm(void *m) { return m; }
static void t_seti(void *d, int v) { (void)d; (void)v; t_set++; }
static int t_geti(void *d) { (void)d; return 1; }
static void t_setl(void *d, uintptr_t v) { (void)d; (void)v; }
static char t_mixer[256], t_mi[256], t_mgr[256], t_hold[0x140]; static uintptr_t t_vt[32];
#undef A_UIOBJMGR_HOLDER
#undef A_DJ_SETTYPE
#undef A_DJ_GETTYPE
#undef A_DJ_SWITCHMAXMIN
#undef A_DJ_QVALID
#undef A_DJ_SETQ
#undef A_DJ_SETLEVEL
#undef MSI_VPTR
#undef MSI_SLOT_TYPE
#undef MSI_SLOT_ENABLE
#undef MSI_SLOT_BEAT
#undef MSI_ORIG_TYPE
#undef MSI_ORIG_ENABLE
#undef MSI_ORIG_BEAT
#undef MX_SLOT_UPDMASTER
#undef MX_ORIG_UPDMASTER
#undef MX_SLOT_GETMASTER
#undef MX_ORIG_GETMASTER
#undef MX_SLOT_GETMTHUNK
#undef MX_ORIG_GETMTHUNK
#define A_UIOBJMGR_HOLDER ((uintptr_t)t_hold)
#define A_DJ_SETTYPE ((uintptr_t)t_seti)
#define A_DJ_GETTYPE ((uintptr_t)t_geti)
#define A_DJ_SWITCHMAXMIN ((uintptr_t)t_seti)
#define A_DJ_QVALID ((uintptr_t)t_geti)
#define A_DJ_SETQ ((uintptr_t)t_seti)
#define A_DJ_SETLEVEL ((uintptr_t)t_setl)
#define MSI_VPTR ((uintptr_t)t_vt)
#define MSI_SLOT_TYPE ((uintptr_t)&t_slot[2])
#define MSI_SLOT_ENABLE ((uintptr_t)&t_slot[3])
#define MSI_SLOT_BEAT ((uintptr_t)&t_slot[4])
#define MX_SLOT_UPDMASTER ((uintptr_t)&t_slot[5])
#define MX_SLOT_GETMASTER ((uintptr_t)&t_slot[6])
#define MX_SLOT_GETMTHUNK ((uintptr_t)&t_slot[7])
#define MSI_ORIG_TYPE ((uintptr_t)t_type)
#define MSI_ORIG_ENABLE ((uintptr_t)t_enable)
#define MSI_ORIG_BEAT ((uintptr_t)t_beat)
#define MX_ORIG_UPDMASTER ((uintptr_t)t_upd)
#define MX_ORIG_GETMASTER ((uintptr_t)t_getm)
#define MX_ORIG_GETMTHUNK ((uintptr_t)t_getm)
#include "../src/mods/rrfx/rrfx.c"

#define PUT(at, v) do { void *v_ = (void *)(v); memcpy((at), &v_, sizeof v_); } while (0)
static void stock(void)
{
    t_stock_core();
    t_slot[2] = MSI_ORIG_TYPE; t_slot[3] = MSI_ORIG_ENABLE; t_slot[4] = MSI_ORIG_BEAT;
    t_slot[5] = MX_ORIG_UPDMASTER; t_slot[6] = MX_ORIG_GETMASTER; t_slot[7] = MX_ORIG_GETMTHUNK;
    g_keys_on = 0; g_nkeyfn = 0; t_mp_n = t_mp_fail = 0;
}
static int is_stock(void)
{
    uintptr_t a[8]; memcpy(a, t_slot, sizeof a); int k = g_keys_on, n = g_nkeyfn, f = t_mp_fail; stock(); g_keys_on = k; g_nkeyfn = n; t_mp_fail = f;
    int same = !memcmp(a, t_slot, sizeof a); memcpy(t_slot, a, sizeof a); return same;
}
static int press(unsigned id, int up)               /* one key through the live key slot; the player's answer is 77 */
{
    uint8_t k[40] = { 0 }; int x = 0; k[8] = (uint8_t)id; k[9] = (uint8_t)(id >> 8); k[11] = up ? 2 : 0;
    return ((fn_aec)t_slot[0])(t_mixer, k, &x);
}

int main(void)
{
    PUT(t_hold + 0x110, t_mgr); PUT(t_mgr + 0xe4, t_mixer); PUT(t_mixer + 0xa0, t_mi); PUT(t_mi, t_vt);

    /* S07: the 3rd slot of a group cannot be written (each slot takes two mprotect calls) */
    stock(); rrm_patch g[4] = { { MSI_SLOT_TYPE, MSI_ORIG_TYPE, (void *)h_type, "one" }, rrm_key_patch(),
                                { MSI_SLOT_BEAT, MSI_ORIG_BEAT, (void *)h_beat, "three" }, { MSI_SLOT_ENABLE, MSI_ORIG_ENABLE, (void *)h_enable, "four" } };
    t_mp_fail = 5; int rc = rrm_patch_all(g, 4);
    CHECK(rc != 0 && is_stock(), "S07 a slot that cannot be written: the whole group is stock again");
    CHECK(rc == -1 && !g_keys_on, "S07 the module is told that nothing is patched, and the key hook counts as not installed");
    t_mp_fail = 0; CHECK(rrm_keys_install() == 0 && t_slot[0] == (uintptr_t)h_aec, "S07 another module can install the key hook afterwards");
    stock(); t_mp_fail = 4; t_slot[4] = 1; rc = rrm_patch_all(g, 4); t_slot[4] = MSI_ORIG_BEAT;
    CHECK(rc == -1 && t_mp_n == 0 && is_stock(), "S07 a slot that is not stock: nothing is touched at all (as before)");
    stock(); CHECK(rrm_patch_all(g, 4) == 0 && g_keys_on && t_slot[2] == (uintptr_t)h_type && t_slot[4] == (uintptr_t)h_beat, "S07 all slots writable: the group goes in");

    /* F06: rrfx refuses, then another module installs the key hook */
    stock(); t_slot[4] = 1; rc = rrfx_init(); t_slot[4] = MSI_ORIG_BEAT;
    CHECK(rc != 0 && is_stock(), "F06 rrfx refuses with one slot not stock, nothing patched");
    rrm_keys_install(); t_set = 0; t_undo = 0;
    int a = press(KEY_BEAT_LEFT, 0), b = press(KEY_BEAT_RIGHT, 0); later(1500); int c = press(KEY_BEAT_LEFT, 1), d = press(KEY_BEAT_RIGHT, 1), e = press(KEY_BEAT_LEFT, 0); press(KEY_BEAT_LEFT, 1);
    CHECK(a == 77 && b == 77 && c == 77 && d == 77 && e == 77 && !g_mode, "F06 the BEAT arrows stay the player's: holding both does nothing of ours");

    /* S07 + rrfx: one slot cannot be written */
    stock(); t_mp_fail = 9; rc = rrfx_init();
    CHECK(rc != 0 && is_stock() && g_nkeyfn == 0, "S07 rrfx with a slot that cannot be written: refused, all 7 slots stock, no key handler");

    /* F12: the switch is turned while both arrows are held */
    stock(); CHECK(rrfx_init() == 0, "F12 rrfx installed");
    I32(t_mi, OFF_CODE) = 1;
    press(KEY_BEAT_LEFT, 0); press(KEY_BEAT_RIGHT, 0); later(600); ((fn_mi_int)t_slot[2])(t_mi, 3); later(900);
    press(KEY_BEAT_LEFT, 1); press(KEY_BEAT_RIGHT, 1);
    CHECK(!g_mode, "F12 the physical switch during the hold: releasing the arrows does not open select mode");
    CHECK(press(KEY_BEAT_LEFT, 0) == 77, "F12 the next arrow press is the player's"); press(KEY_BEAT_LEFT, 1);
    press(KEY_BEAT_LEFT, 0); press(KEY_BEAT_RIGHT, 0); later(1300); press(KEY_BEAT_LEFT, 1); press(KEY_BEAT_RIGHT, 1);
    CHECK(g_mode == 1, "F12 a full hold without the switch still opens select mode");
    ((fn_mi_int)t_slot[2])(t_mi, 1); CHECK(!g_mode && press(KEY_BEAT_RIGHT, 0) == 77, "F12 the switch in select mode cancels it (as before)");
    RESULT();
}
