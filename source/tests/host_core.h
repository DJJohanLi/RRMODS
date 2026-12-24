/* host_core.h -- XDJ-RR Mods: the real src/core/rrm_core.c inside a host test (after host.h).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Its log goes to host.h's, its start-up (constructor) is left out, and mprotect is a stand-in that
 * can refuse the call number t_mp_fail, as a full or odd kernel map would. The player's slots are
 * plain words (t_slot), all holding "stock" before a test patches them.
 */
static int t_mp_n, t_mp_fail;                       /* calls so far; fail at this one (0 = never) */
static int t_mprotect(void *a, size_t n, int prot) { (void)a; (void)n; (void)prot; return ++t_mp_n == t_mp_fail ? -1 : 0; }
static uintptr_t t_slot[32];
static int t_aec(void *m, const void *k, int *x) { (void)m; (void)k; (void)x; return 77; }
static int t_onkey(void *m, void *k) { (void)m; (void)k; return 78; }
static uintptr_t t_pm[2];                           /* power manager check: not stock, not called */
#undef MX_SLOT_AEC
#undef MX_ORIG_AEC
#undef KM_SLOT_ONKEY
#undef KM_ORIG_ONKEY
#undef A_PM_GET
#undef A_PM_ONKEY
#define MX_SLOT_AEC ((uintptr_t)&t_slot[0])
#define MX_ORIG_AEC ((uintptr_t)t_aec)
#define KM_SLOT_ONKEY ((uintptr_t)&t_slot[1])
#define KM_ORIG_ONKEY ((uintptr_t)t_onkey)
#define A_PM_GET ((uintptr_t)t_pm)
#define A_PM_ONKEY ((uintptr_t)t_pm)
static void t_stock_core(void) { t_slot[0] = MX_ORIG_AEC; t_slot[1] = KM_ORIG_ONKEY; }

const rrm_module *const rrm_modules[] = { NULL };
void rrm_thread_tag(const char *a, const char *b) { (void)a; (void)b; }
void rrm_cpu_tick(void) {}
void rrm_bfx_poll(void) {}
#define rrm_log core_log
#define rrm_now_ms core_now_ms
#define __attribute__(x)
#define mprotect t_mprotect
void core_log(const char *fmt, ...);
long core_now_ms(void);
#include "../src/core/rrm_core.c"
#undef rrm_log
#undef rrm_now_ms
#undef __attribute__
#undef mprotect
