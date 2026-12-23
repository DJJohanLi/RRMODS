/* param.c -- PARAMETER module of XDJ-RR Mods: the AUX knob as the Color FX PARAMETER knob.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Setting:  parameter = on      (default off)
 *
 * Pioneer mixers and players with a PARAMETER knob (DJM-900NXS2, XDJ-XZ, DDJ-RZX)
 * use it to change each Color FX: Dub Echo feedback, Filter resonance, Noise volume,
 * Crush amount, Sweep gate / band. The RR has none; its AUX block (LINE / OFF /
 * PORTABLE switch and the AUX knob) sits where the XDJ-XZ has PARAMETER. While the
 * switch is OFF the aux input is muted (AuxChannel gain 0.0), so the knob is free:
 * then it is PARAMETER, one knob for all channels. LINE / PORTABLE: aux as stock,
 * PARAMETER neutral. Neutral too until the knob has been in its centre once
 * (src/core/pickup.h): where it rests at the start is not what the user asked for.
 *
 * Hooks: ui::MasterInnards vtable slots onEv_AuxGainSW and onEv_AuxLevel, stock
 * first and unchanged; we only keep the values. Both slots stock-checked,
 * all-or-nothing. OFF = AUX ATT 0 (the muted gain), read from the engine after
 * the stock handler.
 *
 * Where the value goes:
 *   - our Crush and Sweep read rrm_param_amount() (src/mods/colorfx);
 *   - the stock Color FX get it through their own, unused PARAMETER input:
 *     DjEngineIF::setSoundColorFxParameter(deck, 0.5 + 0.5 * amount) on the
 *     thread that runs the hooks (as the COLOR knob calls setSoundColorFxColor).
 *     Filter (resonance) and Dub Echo (feedback) use it with Pioneer's own
 *     curves; 0.5 is what every stock effect starts with, so neutral is stock.
 *     Sent only when the value changes.
 */
#include "../../core/rrm.h"
#include "../../core/pickup.h"
#include "param.h"
#define logmsg rrm_log

typedef int (*fn_auxsw)(void *mi, int sw);
typedef int (*fn_auxlvl)(void *mi, float v);
typedef int (*fn_getatt)(void *dj);
typedef float (*fn_getdtrim)(void *dj, int ch);
typedef void (*fn_setparam)(void *dj, int ch, float v);

static volatile float g_amount;                 /* what effects read            */
static volatile float g_knob = -1.0f;           /* last knob value, -1 unknown  */
static volatile int   g_sw = -1, g_att = -1;    /* last switch / ATT, -1 unknown */
static volatile unsigned g_nlvl, g_nsw, g_bad;  /* event counts (poll logs)     */
static rrm_pickup g_pick = RRM_PICKUP_INIT;     /* the centre value until the knob has been there */
static int g_on;
static float g_sent = CFX_PARAM_STOCK;          /* last value sent to the engine */
static volatile unsigned g_nsent;
static volatile int g_push_at_start;            /* init: send once from the message thread */

/* Hand the value to the stock Color FX of both decks (only on a change). */
static void push(void)
{
    float v = CFX_PARAM_STOCK + 0.5f * g_amount;      /* exactly 0.5 at neutral */
    if (v == g_sent) return;
    void *dj = rrm_dj();
    if (!dj) return;
    for (int ch = 0; ch < 2; ch++) CALL(fn_setparam, A_DJ_SETCFXPARAM)(dj, ch, v);
    g_sent = v;
    g_nsent++;
}
static void *msg_push(void *arg) { (void)arg; push(); return NULL; }

static void update(void)
{
    g_amount = g_att == 0 ? rrm_param_map(g_pick.val) : 0.0f;
}
static const char *state(void)
{
    return g_att != 0 ? "neutral (aux as stock)" : g_pick.live ? "ACTIVE" :
           g_pick.val == 0.5f ? "neutral (turn the AUX knob to its centre once)" : "held (until the AUX knob comes by there again)";
}

static int read_att(void)
{
    void *dj = rrm_dj();
    return dj ? CALL(fn_getatt, A_DJ_GETAUXATT)(dj) : -1;
}

/* ------------------------------- hooks ---------------------------------- */
static int h_auxsw(void *mi, int sw)
{
    int r = CALL(fn_auxsw, MSI_ORIG_AUXSW)(mi, sw);
    if (!mi || *(uint32_t *)mi != MSI_VPTR) { g_bad++; return r; }   /* not ours to read */
    g_sw = sw;
    g_att = read_att();
    update();
    push();
    g_nsw++;
    /* a switch move is rare: logged here, every one */
    logmsg("PARAM_SW sw=%d att=%d -> PARAMETER %s (switch events %u)", sw, g_att, state(), g_nsw);
    return r;
}

static int h_auxlvl(void *mi, float v)
{
    int r = CALL(fn_auxlvl, MSI_ORIG_AUXLVL)(mi, v);
    if (!mi || *(uint32_t *)mi != MSI_VPTR) { g_bad++; return r; }
    if (v >= 0.0f && v <= 1.0f) g_knob = v; else g_bad++;
    rrm_pickup_turn(&g_pick, v, g_att == 0);
    update();
    push();
    g_nlvl++;
    return r;
}

/* ------------------------------ interface -------------------------------- */
float rrm_param_amount(void) { return g_on ? g_amount : 0.0f; }

int rrm_param_info(float *knob, int *sw, int *att, int *active)
{
    *knob = g_knob; *sw = g_sw; *att = g_att; *active = g_on && g_att == 0 && g_pick.live;
    return g_on ? 0 : -1;
}
void rrm_param_away(void) { rrm_pickup_lost(&g_pick); }

/* -------------------------------- module -------------------------------- */
static int param_init(void)
{
    void *dj = rrm_dj();
    if (!dj) { logmsg("PARAM_REFUSED no DjEngineIF"); return -1; }
    rrm_patch p[2] = {
        { MSI_SLOT_AUXSW,  MSI_ORIG_AUXSW,  (void *)h_auxsw,  "MasterInnards::onEv_AuxGainSW" },
        { MSI_SLOT_AUXLVL, MSI_ORIG_AUXLVL, (void *)h_auxlvl, "MasterInnards::onEv_AuxLevel" },
    };
    if (rrm_patch_all(p, 2) != 0) { logmsg("PARAM_REFUSED vtable not stock -- aux as stock"); return -1; }
    /* start-up state from the engine: the switch's ATT and the knob's last trim (for the log) */
    g_att = read_att();
    float t = CALL(fn_getdtrim, A_DJ_GETDTRIM)(dj, DJ_CH_AUX);
    if (t >= 0.0f && t <= 1.0f) g_knob = t;
    update();
    g_on = 1;
    g_push_at_start = g_amount != 0.0f;               /* else the engine already has 0.5 */
    logmsg("PARAM_READY att=%d knob=%.3f -> PARAMETER %s amount=%+.3f (OFF = att 0: unconfirmed until the switch moves)",
           g_att, (double)g_knob, state(), (double)g_amount);
    return 0;
}

/* Poll (250 ms): the knob at most once a second while it moves, and once when it stops. */
static void param_poll(void)
{
    static unsigned last_n, seen_n, last_bad;
    static long last_ms;
    static float lo = 2.0f, hi = -1.0f;
    if (g_push_at_start) {                        /* same thread as the hooks */
        g_push_at_start = 0;
        void *mm = *(void **)(uintptr_t)A_MM_INSTANCE;
        if (mm) CALL(fn_callonmsg, A_MM_CALLONMSG)(mm, msg_push, NULL);
        logmsg("PARAM_START sent %.3f to the stock Color FX (decks 1, 2)", (double)g_sent);
    }
    float k = g_knob, a = g_amount;
    unsigned n = g_nlvl;
    if (n != last_n) {                            /* moved since the last line */
        if (k < lo) lo = k;
        if (k > hi) hi = k;
        long now = rrm_now_ms();
        int stopped = n == seen_n;                /* no event in the last 250 ms */
        seen_n = n;
        if (stopped || now - last_ms >= 1000) {
            logmsg("PARAM_KNOB knob=%.3f (min %.3f max %.3f) amount=%+.3f stock=%.3f events=%u sent=%u",
                   (double)k, (double)lo, (double)hi, (double)a, (double)g_sent, n - last_n, g_nsent);
            last_ms = now; last_n = n; lo = 2.0f; hi = -1.0f;
        }
    }
    if (g_bad != last_bad) { logmsg("PARAM_ODD events ignored=%u (object or value not as expected)", g_bad); last_bad = g_bad; }
}

const rrm_module rrm_mod_param = { "parameter", 0, param_init, param_poll, 0 };
