/* prof.c -- XDJ-RR Mods: watch-only probe of the GUI frame and the audio output (d34).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Two questions it answers:
 *
 * 1. Is the sound clean? The player's audio thread (juce::ALSAThread::run, cpu1) writes every
 *    block with snd_pcm_writei from two call sites. Both are pointed at aw() (call-site hooks with
 *    a jump-only stub, so the arguments are untouched); aw() calls the PLT entry itself and counts:
 *    writes, frames, negative returns (-32 = EPIPE = an underrun, an audible dropout; others by
 *    value), and the gaps between writes (average and longest).
 *    It adds one clock read and a few counters to each write.
 *
 * 2. Where does a GUI frame's time go? (d31 run 1: ~29 ms of CPU in a 40-46 ms frame.)
 *    - the PLAY screen's Set (ui_PLAYMODE_Set): its pointer in the screen table (data word
 *      0x4c4388) points at w_set(), which times the stock function;
 *    - the screen update (DS_GR_UpdateScreen: the blits and the Flip that waits for the display's
 *      vertical sync): call-site hook in ui_com_draw;
 *    - the waveform columns: the 3-band hook (wave.c) times one column in 64, stock part and ours.
 *    The whole frame is timed by the screen module (SCREEN_STAT); the rest of the frame = other
 *    screens' work, the message queue and the event timers.
 *
 * Nothing the player does changes: every hook calls the stock code with the same arguments.
 * Guards: each call site and the table word hold their stock values (each part all or nothing,
 * logged). Setting prof = on (default off; test build); prof_stat_ms (bench). Log: PROF_READY, every 30 s PROF_AUDIO
 * and PROF_SCREEN (one line each), PROF_XRUN at most once per 5 s while underruns happen.
 */
#include "../../core/rrm.h"
#include "../wave/wave.h"

#define logmsg rrm_log

static long now_us(void) { struct { int32_t s, ns; } t = { 0, 0 }; syscall(263, 1, &t); return (long)t.s * 1000000L + t.ns / 1000; }

/* ------------------------------- audio ------------------------------------ */
typedef long (*fn_writei)(void *, const void *, unsigned long);
static volatile uint32_t a_calls, a_frames, a_epipe, a_err, a_last_err, a_maxgap_us;
static volatile uint64_t a_gap_sum_us;
static volatile long a_prev_us;
static volatile uint32_t a_xrun_total;

static long aw(void *pcm, const void *buf, unsigned long frames)
{
    long t = now_us();
    long prev = a_prev_us;
    a_prev_us = t;
    if (prev) {                               /* d35: no "late" count (the two outputs' writes alternate) */
        uint32_t g = (uint32_t)(t - prev);
        a_gap_sum_us += g;
        if (g > a_maxgap_us) a_maxgap_us = g;
    }
    long r = CALL(fn_writei, PROF_WR_PLT)(pcm, buf, frames);
    a_calls++;
    if (r > 0) a_frames += (uint32_t)r;
    else if (r == -32) { a_epipe++; a_xrun_total++; }
    else if (r < 0) { a_err++; a_last_err = (uint32_t)-r; }
    return r;
}

/* ------------------------------- screen ----------------------------------- */
typedef void (*fn4)(uint32_t, uint32_t, uint32_t, uint32_t);
static volatile uint32_t s_set_n, s_set_max, s_upd_n, s_upd_max;
static volatile uint64_t s_set_sum, s_upd_sum;

static void w_set(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    long t0 = now_us();
    CALL(fn4, PH_SET)(a, b, c, d);
    uint32_t e = (uint32_t)(now_us() - t0);
    s_set_n++; s_set_sum += e; if (e > s_set_max) s_set_max = e;
}
static void w_upd(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    long t0 = now_us();
    CALL(fn4, PROF_UPD_FN)(a, b, c, d);
    uint32_t e = (uint32_t)(now_us() - t0);
    s_upd_n++; s_upd_sum += e; if (e > s_upd_max) s_upd_max = e;
}

/* ------------------------------- module ----------------------------------- */
static int g_audio, g_set, g_upd, g_cols;
static long g_last_ms, g_xrun_log_ms, g_every = 30000;
static uint32_t g_xrun_logged;

static int prof_init(void)
{
    uint32_t want = 0;
    /* audio: both call sites or none */
    volatile uint32_t *w1 = (volatile uint32_t *)(uintptr_t)PROF_WR_SITE1, *w2 = (volatile uint32_t *)(uintptr_t)PROF_WR_SITE2;
    uint32_t s1 = *w1, s2 = *w2;
    if (rrm_call_hook_plain(PROF_WR_SITE1, PROF_WR_PLT, (void *)aw) == 0) {
        if (rrm_call_hook_plain(PROF_WR_SITE2, PROF_WR_PLT, (void *)aw) == 0) g_audio = 1;
        else {                                                    /* put the first one back */
            uintptr_t pg = PROF_WR_SITE1 & ~0xfffu;
            if (mprotect((void *)pg, 4096, PROT_READ | PROT_WRITE | PROT_EXEC) == 0) {
                __atomic_store_n(w1, s1, __ATOMIC_SEQ_CST); __builtin___clear_cache((char *)w1, (char *)(w1 + 1));
                mprotect((void *)pg, 4096, PROT_READ | PROT_EXEC);
            }
            logmsg("PROF_REFUSED audio: second write site 0x%x holds %08x -- no audio counts", PROF_WR_SITE2, s2);
        }
    } else logmsg("PROF_REFUSED audio: write site 0x%x holds %08x -- no audio counts", PROF_WR_SITE1, s1);
    /* the PLAY screen's Set: the table word and its neighbour must be stock */
    volatile uint32_t *slot = (volatile uint32_t *)(uintptr_t)PROF_PLAY_SET_SLOT;
    if (slot[0] == PH_SET && slot[1] == PROF_PLAY_CLR) {
        uintptr_t pg = PROF_PLAY_SET_SLOT & ~0xfffu;
        want = (uint32_t)(uintptr_t)w_set;
        if (mprotect((void *)pg, 4096, PROT_READ | PROT_WRITE) == 0) { __atomic_store_n(slot, want, __ATOMIC_SEQ_CST); g_set = 1; }
        else logmsg("PROF_REFUSED play screen: mprotect errno %d", errno);
    } else logmsg("PROF_REFUSED play screen: table 0x%x holds %08x %08x, expected %08x %08x", PROF_PLAY_SET_SLOT, slot[0], slot[1], PH_SET, PROF_PLAY_CLR);
    /* the screen update */
    if (rrm_call_hook_plain(PROF_UPD_SITE, PROF_UPD_FN, (void *)w_upd) == 0) g_upd = 1;
    else logmsg("PROF_REFUSED screen update: call site not stock -- not timed");
    rrm_wave_prof_enable(1);
    g_cols = 1;
    if (!g_audio && !g_set && !g_upd) { rrm_wave_prof_enable(0); logmsg("PROF_REFUSED nothing to watch"); return -1; }
    char v[16];
    if (rrm_cfg("prof_stat_ms", v, sizeof v)) {                   /* bench; parsed by hand (glibc 2.13) */
        long m = 0; for (const char *c = v; *c >= '0' && *c <= '9' && m < 1000000; c++) m = m * 10 + (*c - '0');
        if (m >= 500) g_every = m;
    }
    g_last_ms = rrm_now_ms();
    logmsg("PROF_READY watch only: audio writes %s, PLAY screen %s, screen update %s, waveform columns 1 in 64 (with wave)",
           g_audio ? "counted" : "refused", g_set ? "timed" : "refused", g_upd ? "timed" : "refused");
    return 0;
}

static void prof_poll(void)
{
    long now = rrm_now_ms();
    uint32_t xr = a_xrun_total;
    if (xr != g_xrun_logged && now - g_xrun_log_ms >= 5000) {     /* an underrun is worth a line soon */
        logmsg("PROF_XRUN audio underruns so far %u (+%u)", xr, xr - g_xrun_logged);
        g_xrun_logged = xr; g_xrun_log_ms = now;
    }
    if (now - g_last_ms < g_every) return;
    long span = now - g_last_ms; g_last_ms = now;
    if (g_audio) {
        uint32_t n = a_calls, f = a_frames, ep = a_epipe, er = a_err, le = a_last_err, mg = a_maxgap_us;
        uint64_t gs = a_gap_sum_us;
        a_calls = a_frames = a_epipe = a_err = a_maxgap_us = 0; a_gap_sum_us = 0;
        char last[24] = "";
        if (er) snprintf(last, sizeof last, " (last -%u)", le);
        logmsg("PROF_AUDIO %ld s: %u writes, %u frames/s, underruns %u, other errors %u%s, gap avg %u.%u ms max %u.%u ms",
               span / 1000, n, (unsigned)((uint64_t)f * 1000 / (uint64_t)span), ep, er, last,
               n ? (unsigned)(gs / n / 1000) : 0, n ? (unsigned)(gs / n / 100 % 10) : 0, mg / 1000, mg / 100 % 10);
    }
    uint32_t sn = s_set_n, sm = s_set_max, un = s_upd_n, um = s_upd_max;
    uint64_t ss = s_set_sum, us = s_upd_sum;
    s_set_n = s_set_max = s_upd_n = s_upd_max = 0; s_set_sum = s_upd_sum = 0;
    uint32_t cs = 0, cn = 0; uint64_t cst = 0, cbt = 0;
    int cols = g_cols && rrm_wave_prof(&cs, &cn, &cst, &cbt) == 0 && cs;
    /* per PLAY frame: columns seen / frames, each column's cost from the 1-in-64 sample */
    unsigned per = sn ? cn / sn : 0;
    unsigned st_us = cols ? (unsigned)(cst / cs) : 0, bd_us = cols ? (unsigned)(cbt / cs) : 0;
    logmsg("PROF_SCREEN %ld s: PLAY screen %u frames, avg %u.%u ms max %u.%u ms; update %u, avg %u.%u ms max %u.%u ms; "
           "columns %u per frame, stock %u us + 3-band %u us each = %u.%u + %u.%u ms per frame",
           span / 1000, sn, sn ? (unsigned)(ss / sn / 1000) : 0, sn ? (unsigned)(ss / sn / 100 % 10) : 0, sm / 1000, sm / 100 % 10,
           un, un ? (unsigned)(us / un / 1000) : 0, un ? (unsigned)(us / un / 100 % 10) : 0, um / 1000, um / 100 % 10,
           per, st_us, bd_us, per * st_us / 1000, per * st_us / 100 % 10, per * bd_us / 1000, per * bd_us / 100 % 10);
}

const rrm_module rrm_mod_prof = { "prof", 0, prof_init, prof_poll, 0 };
