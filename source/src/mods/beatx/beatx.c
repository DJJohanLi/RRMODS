/* beatx.c -- XDJ-RR Mods: extra Beat FX, Backspin and Rev Roll (d13).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Extra Beat FX types,
 * chosen in the MODS menu ("Beat FX extra"). While one is chosen it takes
 * over the sound of whatever Beat FX type is selected on the unit: the Beat FX
 * ON button, the beat buttons (length) and the LEVEL/DEPTH knob work it, the
 * screen keeps showing the stock type's name. Choosing OFF in the menu gives
 * the stock type back at once.
 *
 *   BACKSPIN  Beat FX ON: the track spins backwards like a pushed-back
 *             platter -- straight to 3x reverse, slowing down to a stop over
 *             the beat length (0.12 .. 8 s), then silence until Beat FX OFF.
 *   REV ROLL  Beat FX ON: the last beat length you just heard is played
 *             backwards and repeated (a Roll, reversed) until Beat FX OFF.
 *             A beat button change applies at the next repeat.
 *
 *   LEVEL/DEPTH = wet / dry mix (fully right: only the effect). Beat FX OFF
 *   fades back to the track in 8 ms.
 *
 * How: the core's Beat FX hook (rrm_bfx.c) asks active(self); while an extra
 * is chosen we write the whole sound for the current type's object (the
 * manager's buffer, see rrm_bfx.c). Engine object fields (rbp 1.08, see
 * BeatEffectManager::isBeatEffectOn 0x6ac2c, getBeatEffectLevelDepth 0x6ad48,
 * BeatEffect::calDisplayEffectTime 0x97b84): +24 level/depth (float 0..1),
 * +28 beat length in ms (u32, from BPM and beat button), +56 ON (u8).
 * History: a ring of the last ~22 s of the Beat FX channel's music, fed from
 * the core's operateBeatEffect hook every block while an extra is chosen.
 *
 * d13b (d13 hardware): the manager mixes music * G + our output (rrm_bfx.c).
 * After OFF on a type with a tail (Echo...) G -> 1 and the object is still
 * called -- d13 wrote the whole track there, so the track was added twice
 * (louder) until the extra was switched off. Now we write F - music * G
 * (F = the sound we want), and an ON after a pause is always a new start.
 *
 * v1.1.1: another extra chosen while one plays fades out (8 ms) and the new one
 * starts as at an ON press. The history starts again when an extra is chosen
 * from OFF, and an effect waits (track only) until the length it plays is there.
 *
 * Audio thread: no locks, no allocation, no log. Statistics go to the log
 * from the poll thread (BEATX_STAT).
 *
 * Settings: beatx = on (default: menu item available) | off | backspin | revroll
 *           (backspin / revroll: chosen at insert).
 */
#include "../../core/rrm.h"
#include "../beatx/beatx.h"
#include "../rrfx/rrfx.h"

#define RING     (1 << 20)                   /* frames: 21.8 s at 48 kHz, 8 MB */
#define MASK     (RING - 1)
#define MAX_LEN_S 8.0f                       /* longest spin / roll slice (d13b: was 4 s) */
#define MIN_SPIN_S 0.12f                     /* shortest backspin (1/16 was inaudible) */
#define VMAX     3.0f                        /* backspin top reverse speed */

static float g_ring[RING][2];
static volatile uint32_t g_w;                /* next write frame */
static volatile int g_x;                     /* 0 none, 1 backspin, 2 rev roll */
static volatile uint32_t g_epoch;            /* counts choices from OFF: the history before is not to be played */
static int g_avail;                          /* hook installed */

/* audio-thread state (one Beat FX unit) */
static void *g_self;
static int g_on_prev;                        /* the effect g_cur has started */
static int g_cur;                            /* the extra that plays; follows g_x once faded out */
static int g_flag_prev;
static uint32_t g_epoch_seen, g_hist;        /* frames of unbroken history in the ring */
static float g_mix;                          /* 0 = dry track .. 1 = effect path */
static float g_sr = 48000.f;
static uint32_t g_last_blk;
/* backspin */
static double g_pos;                         /* read position (frames, ring index, fractional) */
static float g_t, g_T;                       /* frames since ON, spin length */
/* rev roll */
static uint32_t g_anchor;                    /* newest frame at ON */
static uint32_t g_len, g_len_next, g_k;      /* slice length, pending length, frame in slice */
static uint32_t g_have;                      /* history there was at ON: a longer slice stops there */

/* stats for the poll thread */
static volatile uint32_t g_blocks, g_ons, g_ms_seen, g_on_flag, g_tailblk, g_gaps, g_tail_flag;
static volatile float g_depth_seen;

static int on_flag(void *self) { return U8(self, 56) != 0; }
static float depth(void *self)
{
    float d; uint32_t b = U32(self, 24); memcpy(&d, &b, 4);
    return d >= 0.f && d <= 1.f ? d : 1.f;
}
static uint32_t beat_ms(void *self)
{
    uint32_t ms = U32(self, 28);
    return ms >= 10 && ms <= 64000 ? ms : 500;
}
static uint32_t len_frames(uint32_t ms, float min_s)
{
    float f = (float)ms * g_sr / 1000.f, mx = MAX_LEN_S * g_sr, mn = min_s * g_sr;
    if (f > mx) f = mx;
    if (f < mn) f = mn;
    if (f < 64.f) f = 64.f;
    return (uint32_t)f;
}

static inline float rd(double pos, int ch)            /* linear interpolation in the ring */
{
    double fl = (double)(int64_t)pos; if (fl > pos) fl -= 1.0;
    float fr = (float)(pos - fl);
    uint32_t i = (uint32_t)(int64_t)fl & MASK;
    return g_ring[i][ch] + fr * (g_ring[(i + 1) & MASK][ch] - g_ring[i][ch]);
}

/* backspin speed after t frames of T: +1 -> -VMAX quickly, then slows to 0 */
static float spin_speed(float t, float T)
{
    float A = 0.08f * g_sr; if (A > 0.25f * T) A = 0.25f * T;
    if (t < A) return 1.f - (1.f + VMAX) * (t / A);
    if (t >= T) return 0.f;
    float u = 1.f - (t - A) / (T - A);
    return -VMAX * u * u;
}

/* the music of every Beat FX block (core hook on operateBeatEffect, d13b):
 * the history keeps running while the player doesn't call the effect (Beat
 * FX OFF on types without a tail), so Rev Roll never plays old audio */
static void bx_feed(const float *music, int n)
{
    if (!__atomic_load_n(&g_x, __ATOMIC_ACQUIRE)) return;
    uint32_t e = g_epoch;
    if (e != g_epoch_seen) { g_epoch_seen = e; g_hist = 0; g_on_prev = 0; g_mix = 0.f; }
    uint32_t w = g_w;
    for (int i = 0; i < n; i++) { g_ring[(w + i) & MASK][0] = music[2 * i]; g_ring[(w + i) & MASK][1] = music[2 * i + 1]; }
    g_w = w + (uint32_t)n;
    g_hist = g_hist + (uint32_t)n < RING ? g_hist + (uint32_t)n : RING;
}

static int bx_active(void *self) { (void)self; return g_x != 0; }

static void bx_exec(void *self, const float *in, float *out, int n)
{
    int x = g_x;
    if (n <= 0 || n > 1024) return;
    if (!x) x = g_cur;                                  /* switched off since bx_active: one last block as it was */
    if (self != g_self) {                               /* another type's object: start clean */
        g_self = self; g_on_prev = g_flag_prev = 0; g_mix = 0.f;
        uint32_t vt = *(uint32_t *)self;
        uint32_t srw = ((uint32_t (*)(void *))(uintptr_t)*(uint32_t *)(vt + 16))(self);   /* getSamplingRate */
        float sr; if (srw > 0x30000000u) memcpy(&sr, &srw, 4); else sr = (float)srw;
        g_sr = sr > 8000.f && sr < 200000.f ? sr : 48000.f;
    }
    uint32_t blk = rrm_bfx_block();
    if (blk) {
        if (blk != g_last_blk + 1) { g_on_prev = g_flag_prev = 0; g_mix = 0.f; g_gaps++; }   /* not called for a while: was OFF */
        g_last_blk = blk;
    } else bx_feed(in, n);                              /* no manager hook: history from here */
    uint32_t bs = g_w - (uint32_t)n;                    /* ring frame of in[0] */
    g_blocks++;
    int on = on_flag(self);
    float d = depth(self);
    uint32_t ms = beat_ms(self);
    g_on_flag = (uint32_t)on; g_depth_seen = d; g_ms_seen = ms; g_tail_flag = U8(self, 76);
    if (on && !g_flag_prev) g_ons++;
    g_flag_prev = on;
    if (x != g_cur && g_mix <= 0.f) { g_cur = x; g_on_prev = 0; }
    int run = on && x == g_cur;                         /* 0: fade to the track (OFF, or another extra was chosen) */
    uint32_t have = g_hist > (uint32_t)n ? g_hist - (uint32_t)n : 0;
    if (run && !g_on_prev && have < len_frames(ms, g_cur == 1 ? MIN_SPIN_S : 0.f) + 2) run = 0;   /* a spin runs back its own length */
    if (run && !g_on_prev) {                            /* start */
        g_have = have;
        g_t = 0.f; g_T = (float)len_frames(ms, MIN_SPIN_S);
        g_pos = (double)((bs - 1) & MASK) + (double)RING;   /* stays positive while it runs back */
        g_anchor = bs - 1; g_len = g_len_next = len_frames(ms, 0.f); g_k = 0;
    }
    if (run) g_on_prev = 1; else if (!on) g_on_prev = 0;
    if (on) { g_len_next = len_frames(ms, 0.f); if (g_len_next > g_have && g_have) g_len_next = g_have; }
    /* the manager adds music * G to what we write (rrm_bfx.c): write F - in*G */
    float G[1024];
    if (rrm_bfx_dry(G, n) != 0) { float g = !on && U8(self, 76) ? 1.f : 0.f; for (int i = 0; i < n; i++) G[i] = g; }
    if (G[0] > 0.5f) g_tailblk++;
    const float step = 1.f / (0.008f * g_sr);          /* 8 ms fades */
    for (int i = 0; i < n; i++) {
        float l = in[2 * i], r = in[2 * i + 1];
        if (run) { g_mix += step; if (g_mix > 1.f) g_mix = 1.f; }
        else     { g_mix -= step; if (g_mix < 0.f) g_mix = 0.f; }
        float el = 0.f, er = 0.f;
        if (g_mix > 0.f) {
            if (g_cur == 1) {                           /* BACKSPIN */
                if (g_t < g_T) {
                    float g = 1.f, rest = (g_T - g_t) / g_T;
                    if (rest < 0.15f) g = rest / 0.15f;  /* fade out as it stops */
                    el = g * rd(g_pos, 0); er = g * rd(g_pos, 1);
                    g_pos += spin_speed(g_t, g_T);
                    g_t += 1.f;
                }
            } else {                                    /* REV ROLL */
                if (g_k >= g_len) { g_k = 0; g_len = g_len_next; }
                uint32_t f = (g_anchor - g_k) & MASK;
                float g = 1.f, fade = 0.003f * g_sr;      /* 3 ms window at each repeat */
                if ((float)g_k < fade) g = (float)g_k / fade;
                else if ((float)(g_len - g_k) < fade) g = (float)(g_len - g_k) / fade;
                el = g * g_ring[f][0]; er = g * g_ring[f][1];
                g_k++;
            }
        }
        float wet = g_mix * d, dry = 1.f - wet - G[i];  /* what we must carry of the music */
        out[2 * i] = l * dry + el * wet;
        out[2 * i + 1] = r * dry + er * wet;
    }
}

/* ------------------------------- controls ---------------------------------- */
static const char *const NAME[3] = { "OFF", "BACKSPIN", "REV ROLL" };
const char *rrm_beatx_name(int x) { return x >= 0 && x <= 2 ? NAME[x] : "?"; }
int rrm_beatx_info(int *x) { *x = g_x; return g_avail ? 0 : -1; }
int rrm_beatx_set(int x)
{
    if (!g_avail || x < 0 || x > 2) return -1;
    if (!g_x && x) g_epoch++;
    __atomic_store_n(&g_x, x, __ATOMIC_RELEASE);
    rrm_log("BEATX extra Beat FX -> %s", NAME[x]);
    return 0;
}

static long g_stat_ms; static uint32_t g_pb, g_po;
static void beatx_poll(void)
{
    long now = rrm_now_ms();
    if (!g_avail || !g_x || now - g_stat_ms < 10000) return;
    g_stat_ms = now;
    uint32_t b = g_blocks - g_pb, o = g_ons - g_po; g_pb = g_blocks; g_po = g_ons;
    rrm_log("BEATX_STAT %s: blocks %u, ON presses %u, ON flag %u (Beat FX %d), beat length %u ms, depth %.2f, rate %.0f Hz, tail flag %u, tail blocks %u, restarts after a pause %u",
            NAME[g_x], b, o, g_on_flag, rrm_beatfx_on(), g_ms_seen, (double)g_depth_seen, (double)g_sr, g_tail_flag, g_tailblk, g_gaps);
}

static int beatx_init(void)
{
    char v[16] = "on";
    rrm_cfg("beatx", v, sizeof v);
    if (!strcmp(v, "off")) return 0;
    if (rrm_bfx_install() != 0) return -1;
    rrm_bfx_set_feed(bx_feed);
    rrm_bfx_set_extra(bx_active, bx_exec);
    g_avail = 1;
    g_x = !strcmp(v, "backspin") ? 1 : !strcmp(v, "revroll") ? 2 : 0;
    rrm_log("BEATX ready: extra Beat FX in the MODS menu (Backspin, Rev Roll), now %s", NAME[g_x]);
    return 0;
}

const rrm_module rrm_mod_beatx = { "beatx", 1, beatx_init, beatx_poll, 0 };
