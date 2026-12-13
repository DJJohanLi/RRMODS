/* screen.c -- XDJ-RR Mods: PLAY screen playhead position (d31; refresh rate removed in d32).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Two PLAY screen options, our own RAM patches of the
 * stock code (no XZ code):
 *
 * 1. Playhead LEFT. The player draws both scrolling waveforms in ui_PLAYMODE_Set with the
 *    playhead at column 268 of the 536-column window (rr108.h, "screen"). The column ranges,
 *    the sample offset and the 2 px playhead line all come from immediates in 21 instruction
 *    words; each gets the value for column P instead (default P = 144, 27 % of the width).
 *    The beat marks, cue marks and our 3-band follow because they take their columns from
 *    the same loop. More of the track ahead shows (391 columns instead of 268) at the same
 *    zoom. CENTRE writes the stock words back.
 *
 * 2. (d31 only, removed in d32) A faster screen refresh: gui_task draws every screen with
 *    ui_com_draw, then sleeps 50 ms - draw time (20 frames/s). d31 run 1: with two decks
 *    playing a frame already takes 38-46 ms to draw, so 25/s and 30/s ran slower than stock
 *    (16.7-18.6/s). The frame loop is left stock; SCREEN_STAT still measures it.
 *
 * The playhead is applied on the GUI thread between two frames: the call from gui_task to
 * ui_com_draw is pointed at gt_draw (call-site patch, one aligned store at install). gt_draw
 * first applies any change that was asked for (menu, settings), then draws the frame. The
 * PLAY screen is drawn inside ui_com_draw (ui_PLAYMODE_Set through the screen table at
 * 0x4c4388), so no half-patched frame is ever drawn, *unconfirmed* that no other thread calls
 * it: the 3-band column hook counts the threads it runs on (SCREEN_STAT "columns on the GUI
 * thread"). The words are written in an order that is safe even if it did (the end column
 * never passes 536), except the line's start / end pairs, which only the GUI thread runs.
 *
 * Guards: the call site; each of the 21 playhead words and four neighbours (all or nothing).
 * A power-off returns to stock.
 *
 * Settings: screen = on | off (default off, test build); playhead = centre (default) | left;
 * playhead_column = 64..267 (default 144; values whose immediates don't encode are refused).
 * MODS menu: Playhead. Log: SCREEN_READY, SCREEN_SET, SCREEN_STAT (every 30 s; frames/s and
 * draw time of the whole GUI, the research figures for a faster screen).
 * Bench only: screen_stat_ms.
 */
#include "../../core/rrm.h"
#include "screen.h"

#define logmsg rrm_log

/* ---------------------------- ARM immediates ----------------------------- */
/* the 12-bit operand-2 field for v, or -1 if v has no 8-bit-rotated form */
static int arm_imm(uint32_t v)
{
    for (int r = 0; r < 16; r++) {
        uint32_t x = r ? (v << (2 * r)) | (v >> (32 - 2 * r)) : v;   /* v rotated left by 2r */
        if (x < 256) return (r << 8) | (int)x;
    }
    return -1;
}

/* ------------------------------ word table ------------------------------- */
enum { K_P, K_RANGE, K_END, K_L1S, K_L1E, K_L2S };   /* what the immediate is for column P */
static uint32_t kval(int k, uint32_t p)
{
    switch (k) {
    case K_P:     return p;                              /* stock 268 */
    case K_RANGE: return PH_W - p;                       /* 268: len - pos limit */
    case K_END:   return p - 4;                          /* 264 (+ 3 in the next word) = P - 1 */
    case K_L1S:   return 2 * p;                          /* 536: deck 1 line start */
    case K_L1E:   return 192 + 2 * p;                    /* 728: deck 1 line end (+ 0x22800) */
    case K_L2S:   return 384 + 2 * p;                    /* 920: deck 2 line start (+ 0x23800) */
    }
    return 0;
}
typedef struct { uint32_t addr, stock; uint8_t kind, order; } ph_word;
/* order: 0 = written first when going LEFT (last when going back), 1 = the range limits
 * (written last when going LEFT, first going back): the end column stays <= 536 between. */
static const ph_word PH[] = {
    { 0x1f7900, 0xe3530f43u, K_P, 0 },     /* deck 1: cmp r3, #268          */
    { 0x1f7904, 0x82436f43u, K_P, 0 },     /*         subhi r6, r3, #268    */
    { 0x1f7908, 0x92636f43u, K_P, 0 },     /*         rsbls r6, r3, #268    */
    { 0x1f7920, 0xe3530f43u, K_RANGE, 1 }, /*         cmp r3, #268 (len-pos) */
    { 0x1f7924, 0x3283bf42u, K_END, 0 },   /*         addcc fp, r3, #264    */
    { 0x1f7984, 0xe3530f43u, K_P, 0 },     /* deck 2: cmp r3, #268          */
    { 0x1f7988, 0x92637f43u, K_P, 0 },     /*         rsbls r7, r3, #268    */
    { 0x1f798c, 0x82438f43u, K_P, 0 },     /*         subhi r8, r3, #268    */
    { 0x1f799c, 0xe3530f43u, K_RANGE, 1 }, /*         cmp r3, #268 (len-pos) */
    { 0x1f79a0, 0x32839f42u, K_END, 0 },   /*         addcc r9, r3, #264    */
    { 0x1f7ae0, 0xe2866f43u, K_P, 0 },     /* mode 3, deck 1: add r6, r6, #268 */
    { 0x1f7af4, 0xe2877f43u, K_P, 0 },     /* mode 3, deck 2: add r7, r7, #268 */
    { 0x1f73d0, 0xe2803f86u, K_L1S, 0 },   /* line deck 1: add r3, r0, #536 */
    { 0x1f73d4, 0xe2811fb6u, K_L1E, 0 },   /*              add r1, r1, #728 */
    { 0x1f77ac, 0xe2803f86u, K_L1S, 0 },
    { 0x1f77b0, 0xe2811fb6u, K_L1E, 0 },
    { 0x1f77f4, 0xe2803f86u, K_L1S, 0 },
    { 0x1f77f8, 0xe2811fb6u, K_L1E, 0 },
    { 0x1f7400, 0xe2833fe6u, K_L2S, 0 },   /* line deck 2: add r3, r3, #920 */
    { 0x1f7714, 0x12833fe6u, K_L2S, 0 },
    { 0x1f7718, 0x02833fe6u, K_L2S, 0 },
};
#define NPH ((int)(sizeof PH / sizeof *PH))
/* the words next to them that we rely on but never change */
static const uint32_t PH_KEEP[][2] = {
    { 0x1f7928, 0x328bb003u },             /* addcc fp, fp, #3   */
    { 0x1f792c, 0x23a0bf86u },             /* movcs fp, #536     */
    { 0x1f79a4, 0x32899003u },             /* addcc r9, r9, #3   */
    { 0x1f79a8, 0x23a09f86u },             /* movcs r9, #536     */
};

static uint32_t ph_word_for(const ph_word *w, uint32_t p)
{
    if (p == PH_STOCK_COL) return w->stock;
    int e = arm_imm(kval(w->kind, p));
    return e < 0 ? 0 : (w->stock & ~0xfffu) | (uint32_t)e;
}
/* 1 if every word has an encoding for column p */
static int ph_column_ok(uint32_t p)
{
    if (p < 64 || p > PH_STOCK_COL) return 0;
    for (int i = 0; i < NPH; i++) if (!ph_word_for(&PH[i], p)) return 0;
    return 1;
}

/* ------------------------------ code writes ------------------------------ */
static int store_word(uint32_t addr, uint32_t w)
{
    volatile uint32_t *t = (volatile uint32_t *)(uintptr_t)addr;
    if (*t == w) return 0;
    uintptr_t pg = addr & ~0xfffu;
    if (mprotect((void *)pg, 4096, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) return -1;
    __atomic_store_n(t, w, __ATOMIC_SEQ_CST);
    __builtin___clear_cache((char *)t, (char *)(t + 1));
    mprotect((void *)pg, 4096, PROT_READ | PROT_EXEC);
    return 0;
}

/* ------------------------------ state ------------------------------------ */
static int g_ph_ok;                          /* playhead group installed (1) or refused (0) */
static uint32_t g_left_col = 144;
static volatile int g_ph_want, g_ph_have;     /* 0 centre, 1 left */
static volatile long g_gui_tid;

/* stats (GUI thread writes, poll thread reads and resets) */
static volatile unsigned g_frames, g_over, g_draw_us_sum, g_draw_us_max;
static volatile unsigned g_cols, g_cols_gui, g_cols_other;
static long g_stat_ms, g_stat_every = 30000;

static long now_us(void) { struct { int32_t sec, nsec; } t = { 0, 0 }; syscall(263, 1, &t); return (long)t.sec * 1000000L + t.nsec / 1000; }

static void ph_apply(int left)                /* GUI thread, between frames */
{
    uint32_t p = left ? g_left_col : PH_STOCK_COL;
    int bad = 0;
    for (int pass = 0; pass < 2; pass++) {
        int order = left ? pass : 1 - pass;   /* LEFT: ranges last; CENTRE: ranges first */
        for (int i = 0; i < NPH; i++)
            if (PH[i].order == order && store_word(PH[i].addr, ph_word_for(&PH[i], p)) != 0) bad++;
    }
    g_ph_have = left;
    logmsg("SCREEN_SET playhead %s (column %u)%s", left ? "LEFT" : "CENTRE", (unsigned)p, bad ? " -- a word could not be written" : "");
}
typedef void (*fn_draw)(uint32_t);
/* gui_task's call to ui_com_draw lands here (the stub keeps lr: we return to gui_task) */
static void gt_draw(uint32_t r0, uint32_t sp)
{
    (void)sp;
    if (!g_gui_tid) g_gui_tid = (long)syscall(SYS_gettid);
    if (g_ph_ok && g_ph_want != g_ph_have) ph_apply(g_ph_want);
    long t0 = now_us();
    CALL(fn_draw, GT_DRAW_FN)(r0);                /* r0 as gui_task left it */
    long d = now_us() - t0;
    if (d < 0) d = 0;
    g_frames++; g_draw_us_sum += (unsigned)d;
    if ((unsigned)d > g_draw_us_max) g_draw_us_max = (unsigned)d;
    if (d > 50000) g_over++;                  /* longer than the stock 50 ms frame */
}

void rrm_screen_column_seen(void)            /* 3-band column hook: every column */
{
    unsigned n = ++g_cols;
    if (n & 1023u) return;                    /* one sample in 1024 columns (~1 per frame) */
    long t = (long)syscall(SYS_gettid);
    if (t == g_gui_tid) g_cols_gui++; else g_cols_other++;
}

/* ------------------------------ interface -------------------------------- */
int rrm_screen_playhead_info(int *left) { if (left) *left = g_ph_want; return g_ph_ok ? 0 : -1; }
int rrm_screen_set_playhead(int left) { if (!g_ph_ok) return -1; g_ph_want = left ? 1 : 0; return 0; }

static unsigned dnum(const char *p, int *ok)
{
    unsigned v = 0; *ok = *p != 0;
    for (; *p; p++) { if (*p < '0' || *p > '9' || v > 100000) { *ok = 0; return 0; } v = v * 10 + (unsigned)(*p - '0'); }
    return v;
}

static int screen_init(void)
{
    char v[16]; int ok;
    /* playhead column */
    if (rrm_cfg("playhead_column", v, sizeof v)) {
        unsigned p = dnum(v, &ok);
        if (ok && ph_column_ok(p) && p != PH_STOCK_COL) g_left_col = p;
        else logmsg("SCREEN playhead_column = %s refused (64..267 with encodable immediates) -- %u", v, (unsigned)g_left_col);
    }
    /* the playhead words (all or nothing) */
    int ph = 1;
    for (int i = 0; i < NPH && ph; i++)
        if (*(volatile uint32_t *)(uintptr_t)PH[i].addr != PH[i].stock) {
            logmsg("SCREEN_REFUSED playhead: 0x%x holds %08x, expected %08x -- playhead stays stock",
                   PH[i].addr, *(volatile uint32_t *)(uintptr_t)PH[i].addr, PH[i].stock);
            ph = 0;
        }
    for (int i = 0; i < 4 && ph; i++)
        if (*(volatile uint32_t *)(uintptr_t)PH_KEEP[i][0] != PH_KEEP[i][1]) {
            logmsg("SCREEN_REFUSED playhead: 0x%x holds %08x, expected %08x -- playhead stays stock",
                   PH_KEEP[i][0], *(volatile uint32_t *)(uintptr_t)PH_KEEP[i][0], PH_KEEP[i][1]);
            ph = 0;
        }
    if (!ph) return -1;
    /* wanted values from the settings */
    if (rrm_cfg("playhead", v, sizeof v)) g_ph_want = !strcmp(v, "left");
    g_ph_ok = ph;                                 /* before the hook goes live */
    if (rrm_call_hook(GT_DRAW_SITE, GT_DRAW_FN, (void *)gt_draw) != 0) {
        g_ph_ok = 0;
        logmsg("SCREEN_REFUSED gui_task's call to ui_com_draw not stock -- nothing changed");
        return -1;
    }
    if (rrm_cfg("screen_stat_ms", v, sizeof v)) { unsigned m = dnum(v, &ok); if (ok && m >= 500) g_stat_every = m; }   /* bench */
    g_stat_ms = rrm_now_ms();
    logmsg("SCREEN_READY playhead ok (LEFT = column %u, now %s)", (unsigned)g_left_col, g_ph_want ? "LEFT" : "CENTRE");
    return 0;
}

static void screen_poll(void)
{
    long now = rrm_now_ms();
    if (now - g_stat_ms < g_stat_every) return;
    long span = now - g_stat_ms;
    unsigned f = g_frames, sum = g_draw_us_sum, mx = g_draw_us_max, over = g_over;
    unsigned cg = g_cols_gui, co = g_cols_other;
    g_frames = g_draw_us_sum = g_draw_us_max = g_over = 0;
    g_cols_gui = g_cols_other = 0;
    g_stat_ms = now;
    if (!f) { logmsg("SCREEN_STAT no frames in %ld s", span / 1000); return; }
    logmsg("SCREEN_STAT %ld s: %u frames = %u.%u/s, draw avg %u.%u ms max %u.%u ms, %u over 50 ms; playhead %s; columns on the GUI thread %u, other %u",
           span / 1000, f, (unsigned)(f * 1000UL / (unsigned long)span), (unsigned)(f * 10000UL / (unsigned long)span % 10),
           sum / f / 1000, sum / f / 100 % 10, mx / 1000, mx / 100 % 10, over,
           g_ph_have ? "LEFT" : "CENTRE", cg, co);
}

const rrm_module rrm_mod_screen = { "screen", 0, screen_init, screen_poll, 0 };
