/* rrm_leds.c -- XDJ-RR Mods core: mixer button LED overrides.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * How rbp 1.08 drives the panel LEDs:
 *   uif::LedManager::refStates() clears a scratch uif::LedStat every refresh,
 *   stores the time (ms) at LedStat+0 and asks every server to fill it in.
 *   ui::Mixer is asked through MixerSkeleton::onLedStatAsked, which calls the
 *   virtual ui::Mixer::checkLedStat(LedStat&) (vtable slot 0x46d3d4). That
 *   sets each mixer LED record with uif::Led::setState: 1 = on, 2 = blink
 *   (period at +28, phase at +32 = LedStat time), 0 = off. The panel encoder
 *   (EupMiconTx/SubMiconTx::formatMixer) turns each record into ONE bit, so
 *   mixer LEDs have no brightness levels.
 *
 * LedStat layout: +0 time, +4 u16 record count, +8 records (44 bytes each),
 *   +14 u16 stride, +16 u16 index table; record for (id, channel 0) =
 *   records + (index[stride * id] - 1) * 44, index 0 = no record.
 * Record: +8/+12 sync source (0), +16 state, +24 u8 forced (leave alone),
 *   +28 blink period, +32 blink phase.
 *
 * We call the stock checkLedStat first and only then change records of the
 * LEDs that have an active override. The scratch LedStat is rebuilt every
 * refresh, so when an override ends the LED is exactly stock again.
 */
#include "rrm.h"

typedef void (*fn_ledstat)(void *mixer, void *ls);

#define NLED 64
static volatile int  g_mode[NLED];
static volatile int  g_period[NLED];
static volatile long g_until[NLED];              /* 0 = no end */
static volatile int  g_any;
static volatile int  g_installed;

#define RRM_MAXTICK 4
static rrm_led_tick_fn g_tick[RRM_MAXTICK];
static int g_ntick;

void rrm_led_tick_subscribe(rrm_led_tick_fn fn) { if (g_ntick < RRM_MAXTICK) g_tick[g_ntick++] = fn; }

void rrm_led_set(unsigned id, int mode, int period_ms, long for_ms)
{
    if (id >= NLED) return;
    g_mode[id] = RRM_LED_STOCK;                   /* hook ignores it while we edit */
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    g_period[id] = period_ms > 0 ? period_ms : 250;
    g_until[id] = for_ms > 0 ? rrm_now_ms() + for_ms : 0;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    g_mode[id] = mode;
    if (mode != RRM_LED_STOCK) g_any = 1;
}

/* record of (id, channel 0) or NULL */
static char *led_rec(void *ls, unsigned id)
{
    unsigned stride = *(volatile uint16_t *)((char *)ls + 14);
    unsigned count  = *(volatile uint16_t *)((char *)ls + 4);
    char *tbl  = (char *)(uintptr_t)U32(ls, 16);
    char *recs = (char *)(uintptr_t)U32(ls, 8);
    if (!tbl || !recs || !stride) return NULL;
    unsigned idx = *(volatile uint16_t *)(tbl + 2u * stride * id);
    if (idx == 0 || idx > count) return NULL;
    return recs + (idx - 1) * 44u;
}

/* Diagnostics, logged once from the poll side (see rrm_leds_report). */
static volatile long g_calls;
static volatile int  g_seen_state[4] = { -1, -1, -1, -1 }, g_seen_period[4];
static const unsigned SEEN_ID[4] = { LED_CFX_DUBECHO, LED_CFX_PITCH, LED_CFX_NOISE, LED_CFX_FILTER };

static void h_led(void *mixer, void *ls)
{
    CALL(fn_ledstat, MX_ORIG_LED)(mixer, ls);
    g_calls++;
    if (!ls) return;
    long now = rrm_now_ms();
    for (int i = 0; i < g_ntick; i++) g_tick[i](now);
    if (g_seen_state[0] < 0)
        for (int i = 0; i < 4; i++) {
            char *r = led_rec(ls, SEEN_ID[i]);
            g_seen_period[i] = r ? I32(r, 28) : 0;
            g_seen_state[i] = r ? I32(r, 16) : 99;
        }
    if (!g_any) return;
    int left = 0;
    uint32_t t = U32(ls, 0);
    for (unsigned id = 0; id < NLED; id++) {
        int m = g_mode[id];
        if (m == RRM_LED_STOCK) continue;
        long until = g_until[id];
        if (until && now >= until) { g_mode[id] = RRM_LED_STOCK; continue; }
        left = 1;
        char *r = led_rec(ls, id);
        if (!r || U8(r, 24)) continue;            /* no record / forced by rbp */
        I32(r, 8) = 0; I32(r, 12) = 0;
        if (m == RRM_LED_DARK || m == RRM_LED_ON) {
            I32(r, 16) = m == RRM_LED_ON; I32(r, 28) = 0; I32(r, 32) = 0;
        }
        else { I32(r, 16) = 2; I32(r, 28) = g_period[id]; U32(r, 32) = t; }
    }
    if (!left) g_any = 0;
}

int rrm_leds_install(void)
{
    if (g_installed) return 0;
    rrm_patch p = { MX_SLOT_LED, MX_ORIG_LED, (void *)h_led, "Mixer::checkLedStat" };
    int rc = rrm_patch_all(&p, 1);
    if (rc == 0) g_installed = 1;
    return rc;
}

/* Called from a module's poll: log the refresh rate and the stock records once. */
void rrm_leds_report(void)
{
    static long t0, c0;
    static int done_rate, done_seen;
    if (!g_installed) return;
    long now = rrm_now_ms();
    if (!t0) { t0 = now; c0 = g_calls; return; }
    if (!done_rate && now - t0 >= 5000) {
        done_rate = 1;
        rrm_log("LED_HOOK refreshes=%ld in %ld ms (%.1f per second)", g_calls - c0, now - t0,
                (double)(g_calls - c0) * 1000.0 / (double)(now - t0));
    }
    if (!done_seen && g_seen_state[3] >= 0) {
        done_seen = 1;
        rrm_log("LED_STOCK D.ECHO(41) state=%d period=%d  PITCH(42) state=%d period=%d  "
                "NOISE(43) state=%d period=%d  FILTER(38) state=%d period=%d  (99 = no record)",
                g_seen_state[0], g_seen_period[0], g_seen_state[1], g_seen_period[1],
                g_seen_state[2], g_seen_period[2], g_seen_state[3], g_seen_period[3]);
    }
}
