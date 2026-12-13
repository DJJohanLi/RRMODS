/* ledtest.c -- XDJ-RR Mods test module: Color FX button LEDs (d02).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Purpose: find out on real hardware which LED looks are possible for the
 * Color FX bank indicator, and preview "hold a Color FX button = bank".
 * Nothing about sound changes; Color FX buttons keep working as stock.
 *
 * ledtest = on (RRMODS.txt), off by default. After loading:
 *   Part 1, the LED cycle, 3 rounds (about 1.5 minutes). Each round:
 *     step 1  all four Color FX LEDs DARK              4 s
 *     step 2  all four BLINK 25 ms  (very fast)        4 s
 *     step 3  all four BLINK 50 ms                     4 s
 *     step 4  all four BLINK 100 ms                    4 s
 *     step 5  chase: D.ECHO, PITCH, NOISE, FILTER dark one after another, 1 s each
 *     (1 s of normal LEDs between steps, 4 s of normal LEDs between rounds)
 *   Part 2, the hold preview (until power-off):
 *     hold one Color FX button 1 s -> its LED goes dark for 1.5 s, as the
 *     bank indicator would (bank 1 = D.ECHO, 2 = PITCH, 3 = NOISE, 4 = FILTER).
 *     No bank is changed; the press still does what stock does.
 * Every step and every press/release is logged.
 */
#include "../../core/rrm.h"

#define KEY_DUBECHO 0x50a5u
#define KEY_PITCH   0x50a4u
#define KEY_NOISE   0x50a6u
#define KEY_FILTER  0x50a3u

static const unsigned KEYS[4] = { KEY_DUBECHO, KEY_PITCH, KEY_NOISE, KEY_FILTER };
static const unsigned LEDS[4] = { LED_CFX_DUBECHO, LED_CFX_PITCH, LED_CFX_NOISE, LED_CFX_FILTER };
static const char *const NAMES[4] = { "D.ECHO", "PITCH", "NOISE", "FILTER" };

#define HOLD_MS     1000
#define SHOW_MS     1500
#define ROUNDS      3

static long g_t0;
static volatile int  g_hold_mode;
static volatile long g_down_ms[4];               /* 0 = not held */
static volatile int  g_fired[4];

static int key_index(unsigned id)
{
    for (int i = 0; i < 4; i++) if (KEYS[i] == id) return i;
    return -1;
}

static int lt_key(void *mixer, unsigned id, const uint8_t *key, int r, int *handled)
{
    int k = key_index(id);
    if (k < 0 || key[10] != 0x01) return r;
    long now = rrm_now_ms();
    if ((key[11] & 0x0f) == 0) {                 /* press */
        if (!g_down_ms[k]) {
            g_fired[k] = 0;
            g_down_ms[k] = now;
            rrm_log("LEDTEST key %s press -> ev=0x%x", NAMES[k], r);
        }
    } else {
        long d = g_down_ms[k];
        g_down_ms[k] = 0;
        rrm_log("LEDTEST key %s release held=%ldms%s", NAMES[k], d ? now - d : -1,
                g_fired[k] ? " (bank preview was shown)" : "");
    }
    return r;
}

static void all(int mode, int period, long ms)
{
    for (int k = 0; k < 4; k++) rrm_led_set(LEDS[k], mode, period, ms);
}

/* The cycle as a timeline in ms from the start of a round (real speed). */
enum { S_DARK = 1, S_B25, S_B50, S_B100, S_CHASE };
typedef struct { long at; int what, arg; } lt_step;
static const lt_step STEPS[] = {
    { 4000, S_DARK, 0 }, { 9000, S_B25, 0 }, { 14000, S_B50, 0 }, { 19000, S_B100, 0 },
    { 24000, S_CHASE, 0 }, { 25000, S_CHASE, 1 }, { 26000, S_CHASE, 2 }, { 27000, S_CHASE, 3 },
};
#define NSTEPS  (int)(sizeof STEPS / sizeof *STEPS)
#define ROUND_MS 29000

/* "ledtest_speed = 10" runs every time 10x faster (bench only). */
static int g_scale = 1;
static long D(long ms) { return ms / g_scale; }

/* LED thread, every refresh: the cycle (part 1) and the hold preview (part 2).
 * Everything here is short; the log calls are rare (one per step/event). */
static void lt_tick(long now)
{
    if (!g_t0) return;
    if (g_hold_mode) {
        for (int k = 0; k < 4; k++) {
            long d = g_down_ms[k];
            if (d && !g_fired[k] && now - d >= D(HOLD_MS)) {
                g_fired[k] = 1;
                rrm_led_set(LEDS[k], RRM_LED_DARK, 0, D(SHOW_MS));
                rrm_log("LEDTEST hold %s >= %d ms -> bank %d preview: %s LED dark for %d ms",
                        NAMES[k], HOLD_MS, k + 1, NAMES[k], SHOW_MS);
            }
        }
        return;
    }
    long t = (now - g_t0) * g_scale;
    int round = (int)(t / ROUND_MS);
    if (round >= ROUNDS) {
        all(RRM_LED_STOCK, 0, 0);
        g_hold_mode = 1;
        rrm_log("LEDTEST part 2: hold preview -- hold a Color FX button 1 s");
        return;
    }
    long in = t % ROUND_MS;
    int cur = -1;
    for (int i = 0; i < NSTEPS; i++) if (in >= STEPS[i].at) cur = i;
    static int last = -1;
    int key = round * 32 + cur;
    if (cur < 0 || key == last) return;
    last = key;
    int r = round + 1;
    switch (STEPS[cur].what) {
    case S_DARK: all(RRM_LED_DARK, 0, D(4000));    rrm_log("LEDTEST round %d step 1: all DARK", r); break;
    case S_B25:  all(RRM_LED_BLINK, 25, D(4000));  rrm_log("LEDTEST round %d step 2: all BLINK 25 ms", r); break;
    case S_B50:  all(RRM_LED_BLINK, 50, D(4000));  rrm_log("LEDTEST round %d step 3: all BLINK 50 ms", r); break;
    case S_B100: all(RRM_LED_BLINK, 100, D(4000)); rrm_log("LEDTEST round %d step 4: all BLINK 100 ms", r); break;
    case S_CHASE: {
        int k = STEPS[cur].arg;
        rrm_led_set(LEDS[k], RRM_LED_DARK, 0, D(1000));
        rrm_log("LEDTEST round %d step 5.%d: chase, %s dark", r, k + 1, NAMES[k]);
        break; }
    }
}

static void lt_poll(void) { rrm_leds_report(); }

static int lt_init(void)
{
    if (rrm_keys_install() != 0) return -1;
    if (rrm_leds_install() != 0) return -1;
    rrm_key_subscribe(lt_key);
    char v[16];
    if (rrm_cfg("ledtest_speed", v, sizeof v) && !strcmp(v, "10")) g_scale = 10;
    rrm_led_tick_subscribe(lt_tick);
    g_t0 = rrm_now_ms();
    rrm_log("LEDTEST part 1: LED cycle, %d rounds of %d s, starts in 4 s%s", ROUNDS, ROUND_MS / 1000,
            g_scale > 1 ? " (FAST x10, bench only)" : "");
    return 0;
}

const rrm_module rrm_mod_ledtest = { "ledtest", 0, lt_init, lt_poll, 0 };
