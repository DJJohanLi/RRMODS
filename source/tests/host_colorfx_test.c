/* host_colorfx_test.c -- XDJ-RR Mods: host test of src/mods/colorfx/colorfx.c (clock calls on the audio thread, the CPU line).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * See tests/host.h. The stand-in clock moves on by 100 us at every call, so a timed block is 100 us long.
 */
#include "host.h"
#include "../src/mods/colorfx/colorfx.h"
#include "../src/mods/fxeq/fxeq.h"
#include "../src/mods/param/param.h"
static int t_calls; static long long t_ns = 5000000000LL;
static long t_clock(int id, int32_t *ts) { (void)id; t_calls++; t_ns += 100000; ts[0] = (int32_t)(t_ns / 1000000000LL); ts[1] = (int32_t)(t_ns % 1000000000LL); return 0; }
#undef syscall
#define syscall(nr, id, ts) t_clock(id, (int32_t *)(ts))
#undef _Static_assert
#define _Static_assert(...)                         /* the object layout is the unit's; only our own code touches it here */
static void *t_engine;                              /* no mixer engine: no channels */
#undef A_ME_SINGLETON
#define A_ME_SINGLETON ((uintptr_t)&t_engine)
#include "../src/mods/colorfx/colorfx.c"

int rrm_cfg(const char *k, char *o, size_t n) { (void)k; (void)o; (void)n; return 0; }
int rrm_cfg_on(const char *k, int d) { (void)k; return d; }
float rrp_deck_bpm(int c, unsigned *r, int *u) { (void)c; *r = 0; *u = 0; return 0.f; }
float rrm_param_amount(void) { return 0.f; }
int rrm_keys_install(void) { return -1; }
void rrm_key_subscribe(rrm_key_fn f) { (void)f; }
int rrm_leds_install(void) { return -1; }
void rrm_led_set(unsigned a, int b, int c, long d) { (void)a; (void)b; (void)c; (void)d; }
void rrm_fxeq_apply(void *o, const float *in, float *out, int n) { (void)o; (void)in; (void)out; (void)n; }

int main(void)
{
    enum { N = 64, BL = 3400 };                     /* 4.9 s at 44.1 kHz in the bench's 64-frame blocks */
    static cfx_obj o; static float in[2 * N], out[2 * N], ref[2 * N]; static cfx_crush rc;
    o.fs = 44100; o.nsamples = N; o.color = 0.9f; o.kind = CFXK_CRUSH; o.nmin = 1 << 30;
    cfx_m_initialize(&o); cfx_crush_init(&rc, 44100, 0.9f);
    int same = 1; t_calls = 0;
    for (int b = 0; b < BL; b++) {
        for (int i = 0; i < 2 * N; i++) in[i] = 0.5f * sinf((float)(b * N * 2 + i) * 0.031f);
        cfx_m_execute(&o, in, out, N); cfx_crush_set(&rc, 0.9f); cfx_crush_process(&rc, in, ref, N);
        if (memcmp(out, ref, sizeof out)) same = 0;
    }
    printf("     %d clock calls in %d blocks\n", t_calls, BL);
    CHECK(same, "P07 the sound is the effect's, bit for bit, timed block or not");
    CHECK(t_calls > 100 && t_calls <= 2 * BL / 16, "P07 the clock is asked in at most one block of 16");
    g_cfx.all[0] = &o; g_cfx.objs_used = 1; g_cfx.last_cpu_ms = rrm_now_ms() - 6000; cfx_poll();
    char want[160]; snprintf(want, sizeof want, "CFX_CPU CRUSH id=0 blocks=%d frames=%d ", BL, BL * N);
    for (int i = 0; i < h_nlog; i++) if (strstr(h_log[i], "CFX_CPU")) printf("     %s\n", h_log[i]);
    /* 100 us per block of 64 frames (1451 us of sound) = 6.89 % */
    CHECK(log_has(want) == 1 && log_has("avg=100.0us max=100us") == 1 && log_has("load=6.89%") == 1, "P07 the CPU line still gives time per block and load");
    RESULT();
}
