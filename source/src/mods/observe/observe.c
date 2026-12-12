/* observe.c -- XDJ-RR Mods test module: watch only (d04).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Changes nothing about how the player behaves. It only logs, to prepare the
 * on-screen MODS menu:
 *   1. every key the player receives, from all sections (decks, browse knob,
 *      BACK, SHIFT, mixer, ...): uif::IKeyManager::onKey(IKeyInput&) is the
 *      central entry (ui::KeyManager vtable slot 0x4771d4), called after
 *      KeyMsgHandler -> sendKey. We call stock first and log afterwards.
 *      Rate-limited per key + action (150 ms) so jog/knob turns don't flood.
 *   2. what the screen is made of: rbp's DS display layer globals
 *      (g_surfaceInfo, g_LayersInfo, s_dfb, layer count/index), the
 *      ui::DirectFbIf globals, framebuffer sysfs info and the display
 *      libraries' mappings. Pointers are only followed when /proc/self/maps
 *      says they are readable.
 * d05 adds: the mic knobs/switch (ui::MicInnards onEv_Trim/EqHi/EqLow/Enable,
 * logged after stock). d06: keys come from the core's shared onKey hook
 * (before stock; observe never holds a key back), the d05 fb1 test box moved
 * into the MODS menu module, mic logging is rate-limited (150 ms per knob).
 * Setting: observe = on (off by default).
 */
#include "../../core/rrm.h"
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>

/* DS display layer (rbp .bss) */
/* ui::DirectFbIf statics */

typedef void (*fn_micf)(void *mi, uint32_t fbits);
/* ui::MicInnards vtable slots */

/* ------------------------------- keys ------------------------------------ */
#define KL_N 128
static uint16_t g_id[KL_N];
static uint8_t  g_op[KL_N], g_ch[KL_N];
static long     g_ms[KL_N];
static unsigned g_skipped[KL_N];
static uint32_t g_vptrs[16];
static int      g_nvptr;

static int obs_key(unsigned id_, unsigned ch_, unsigned op_, const uint8_t *b)
{
    uint16_t id = (uint16_t)id_;
    uint8_t ch = (uint8_t)ch_, op = b[11];
    long now = rrm_now_ms();
    unsigned i = ((id * 2654435761u) ^ (op * 40503u) ^ ch) % KL_N;
    if (g_id[i] == id && g_op[i] == op && g_ch[i] == ch && now - g_ms[i] < 150) { g_skipped[i]++; return 0; }
    unsigned skipped = (g_id[i] == id && g_op[i] == op && g_ch[i] == ch) ? g_skipped[i] : 0;
    g_id[i] = id; g_op[i] = op; g_ch[i] = ch; g_ms[i] = now; g_skipped[i] = 0;
    uint32_t vp = *(const uint32_t *)b;
    int known = 0;
    for (int k = 0; k < g_nvptr; k++) if (g_vptrs[k] == vp) known = 1;
    if (!known && g_nvptr < 16) { g_vptrs[g_nvptr++] = vp; rrm_log("OBS_KEYCLASS vptr=0x%x", vp); }
    float f; memcpy(&f, b + 32, 4);
    rrm_log("OBS_KEY id=0x%04x ch=%u op=%u v12=%d v16=%d v20=%d v24=%d v28=%d v32=%d f32=%.3f%s",
            id, ch, op, *(const int32_t *)(b + 12), *(const int32_t *)(b + 16), *(const int32_t *)(b + 20),
            *(const int32_t *)(b + 24), *(const int32_t *)(b + 28), *(const int32_t *)(b + 32), (double)f,
            skipped ? " (+repeats)" : "");
    if (skipped) rrm_log("OBS_KEY_REPEATS id=0x%04x ch=%u op=%u count=%u in the last burst", id, ch, op, skipped);
    (void)op_;
    return 0;                                   /* watch only: never hold a key back */
}

/* ------------------------------- mic ------------------------------------- */
static float fb2f(uint32_t b) { float f; memcpy(&f, &b, 4); return f; }
/* Turning a mic knob calls these every ~2 ms: log at most every 150 ms per
 * knob, plus the value it settles on (the next call after a quiet gap). */
static long g_mic_ms[4];
static unsigned g_mic_skip[4];
static void mic_log(int k, const char *what, double v)
{
    long now = rrm_now_ms();
    if (now - g_mic_ms[k] < 150) { g_mic_skip[k]++; return; }
    g_mic_ms[k] = now;
    if (g_mic_skip[k]) rrm_log("OBS_MIC %s=%.3f (+%u not logged)", what, v, g_mic_skip[k]);
    else rrm_log("OBS_MIC %s=%.3f", what, v);
    g_mic_skip[k] = 0;
}
static void h_trim(void *mi, uint32_t v)
{ CALL(fn_micf, MIC_ORIG_TRIM)(mi, v); mic_log(0, "trim(level)", (double)fb2f(v)); }
static void h_eqhi(void *mi, uint32_t v)
{ CALL(fn_micf, MIC_ORIG_EQHI)(mi, v); mic_log(1, "eq_hi", (double)fb2f(v)); }
static void h_eqlow(void *mi, uint32_t v)
{ CALL(fn_micf, MIC_ORIG_EQLOW)(mi, v); mic_log(2, "eq_low", (double)fb2f(v)); }
static void h_micsw(void *mi, uint32_t mode)
{ CALL(fn_micf, MIC_ORIG_ENABLE)(mi, mode); rrm_log("OBS_MIC switch mode=%u", mode); }

/* ------------------------------- screen ---------------------------------- */
static unsigned long hexnum(const char *p, const char **end)
{
    unsigned long v = 0;
    for (;; p++) {
        int c = *p, d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (d < 0) break;
        v = v * 16 + (unsigned)d;
    }
    *end = p;
    return v;
}

/* readable(addr, len): inside a readable mapping of this process */
static int readable(uint32_t a, uint32_t len)
{
    if (a < 0x1000) return 0;
    FILE *f = fopen("/proc/self/maps", "r");
    if (!f) return 0;
    char line[256]; int ok = 0;
    while (fgets(line, sizeof line, f)) {
        const char *e1, *e2;                 /* "lo-hi perms ..." (own parser: device glibc 2.13) */
        unsigned long lo = hexnum(line, &e1);
        if (*e1 != '-') continue;
        unsigned long hi = hexnum(e1 + 1, &e2);
        if (*e2 != ' ') continue;
        if (a >= lo && a + len <= hi && e2[1] == 'r') { ok = 1; break; }
    }
    fclose(f);
    return ok;
}

static void dump(const char *tag, uint32_t a, uint32_t len)
{
    if (!readable(a, len)) { rrm_log("%s @0x%08x: not readable", tag, a); return; }
    for (uint32_t o = 0; o < len; o += 32) {
        char hex[8 * 9 + 1]; int n = 0;
        for (uint32_t w = 0; w < 32 && o + w < len; w += 4)
            n += snprintf(hex + n, sizeof hex - n, "%08x ", *(volatile uint32_t *)(uintptr_t)(a + o + w));
        rrm_log("%s +%03x: %s", tag, o, hex);
    }
}

static void cat(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[160];
    if (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        rrm_log("OBS_SYS %s = %s", path, line);
    }
    fclose(f);
}

static void screen_report(const char *when)
{
    rrm_log("OBS_SCREEN ---- %s ----", when);
    rrm_log("OBS_SCREEN ui::DirectFbIf s_dfb=0x%x s_primary=0x%x w=%d h=%d",
            U32(0, UI_DFB), U32(0, UI_PRIMARY), (int)U32(0, UI_SCR_W), (int)U32(0, UI_SCR_H));
    rrm_log("OBS_SCREEN DS s_dfb=0x%x layers=%d s_layer=0x%x layer_idx=%d",
            U32(0, DS_S_DFB), (int)U32(0, DS_LAYER_COUNT), U32(0, DS_S_LAYER), (int)U32(0, DS_LAYER_IDX));
    dump("OBS_LAYERS", DS_LAYERS_INFO, 160);
    for (int i = 0; i < 55; i++) {
        uint32_t a = DS_SURFACE_INFO + 36u * i, any = 0;
        for (int w = 0; w < 9; w++) any |= U32(0, a + 4u * w);
        if (!any) continue;
        char nm[24]; snprintf(nm, sizeof nm, "OBS_SURF[%02d]", i);
        dump(nm, a, 36);
    }
    /* interfaces: the first word of an interface struct is its private data;
     * the rest are method pointers into libdirectfb (mapped below). */
    uint32_t ifs[4] = { U32(0, DS_S_DFB), U32(0, DS_S_LAYER), U32(0, DS_LAYERS_INFO), U32(0, UI_PRIMARY) };
    const char *nm[4] = { "OBS_IF_DS_DFB", "OBS_IF_DS_LAYER", "OBS_IF_LAYER0_W0", "OBS_IF_UI_PRIMARY" };
    for (int k = 0; k < 4; k++) if (ifs[k]) dump(nm[k], ifs[k], 256);
}

static void maps_report(void)
{
    FILE *f = fopen("/proc/self/maps", "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        if (!strstr(line, "directfb") && !strstr(line, "fusion") && !strstr(line, "libdirect") &&
            !strstr(line, "g2d") && !strstr(line, "/dev/fb") && !strstr(line, "galcore") &&
            !strstr(line, "/dev/") ) continue;
        line[strcspn(line, "\n")] = 0;
        rrm_log("OBS_MAP %s", line);
    }
    fclose(f);
    const char *sys[] = {
        "/sys/class/graphics/fb0/name", "/sys/class/graphics/fb0/virtual_size", "/sys/class/graphics/fb0/bits_per_pixel",
        "/sys/class/graphics/fb0/stride", "/sys/class/graphics/fb0/modes",
        "/sys/class/graphics/fb1/name", "/sys/class/graphics/fb1/virtual_size", "/sys/class/graphics/fb1/bits_per_pixel",
        "/sys/class/graphics/fb2/name", "/sys/class/graphics/fb2/virtual_size", "/sys/class/graphics/fb2/bits_per_pixel",
    };
    for (unsigned i = 0; i < sizeof sys / sizeof *sys; i++) cat(sys[i]);
}

static long g_t0;
static int  g_done[3];

static void obs_poll(void)
{
    long t = rrm_now_ms() - g_t0;
    if (!g_done[0]) { g_done[0] = 1; maps_report(); screen_report("at load"); }
    if (!g_done[1] && t > 20000) { g_done[1] = 1; screen_report("after 20 s"); }
    if (!g_done[2] && t > 120000) { g_done[2] = 1; screen_report("after 2 min"); }
}

static int obs_init(void)
{
    static const rrm_patch p[] = {
        { MIC_SLOT_TRIM,   MIC_ORIG_TRIM,   (void *)h_trim,  "MicInnards::onEv_Trim" },
        { MIC_SLOT_EQHI,   MIC_ORIG_EQHI,   (void *)h_eqhi,  "MicInnards::onEv_EqHi" },
        { MIC_SLOT_EQLOW,  MIC_ORIG_EQLOW,  (void *)h_eqlow, "MicInnards::onEv_EqLow" },
        { MIC_SLOT_ENABLE, MIC_ORIG_ENABLE, (void *)h_micsw, "MicInnards::onEv_Enable" },
    };
    if (rrm_onkey_install() != 0) return -1;
    if (rrm_patch_all(p, 4) != 0) return -1;
    rrm_onkey_subscribe(obs_key);
    g_t0 = rrm_now_ms();
    rrm_log("OBS watch-only (d06): keys, mic knobs/switch (rate-limited), screen setup");
    return 0;
}

const rrm_module rrm_mod_observe = { "observe", 0, obs_init, obs_poll, 0 };
