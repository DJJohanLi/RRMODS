/* stems.c -- XDJ-RR Mods: stems playback (build d30, in steps).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Setting `stems = on` (default off until the feature is finished).
 *
 * Step 2: at each track load, find and check the track's OverCue stems bank (stembank.c) in a
 * worker thread and log one line per load (STEMS_BANK).
 * Step 3: the same worker keeps each found bank's page cache filled around the play position
 * (stemcache.c; STEMS_CACHE lines).
 * Step 4: PcmReader::getStreamAt is hooked (vtable slot 0x3a7cd0, as d29's stemprobe). The stock
 * call runs first. On the audio thread, for a deck with a live bank: the play position goes to
 * the cache (stc_hint), and while any stem is muted the block is replaced by the mix of the
 * audible stems (stemmix.c). All stems audible = the stock block untouched. The source's shift
 * (RR position − stems frame) is predicted at load from the file kind (stemsrc.c); the bank's
 * headroom comes from its manifest. Mutes reset at every load. Until the controls exist (a later
 * step), the test setting `stems_mute` (vocal / drums / harmonics, or none) sets them.
 * Step 5: the timing check (stemsync.c): after each load the stock output is captured on the
 * audio thread and correlated with the bank's full mix in the worker. No muted stem is heard
 * until it confirms; the measured shift replaces the predicted one and the full mix is dropped
 * from the cache. Three loud captures that do not match = stock until the next load.
 * Step 6: the controls (stemctl.c): hold BEAT LOOP 500 ms = the deck's pads become stems switches
 * (1 vocal, 2 harmonics, 3 drums, 4 bypass); the pad LEDs and the BEAT LOOP LED show the state.
 * The test setting `stems_mute` still works (it sets the same mutes).
 * Step 7 (d30 run 2): the cache keeps pages at the player's buffered cues (read here from the
 * deck's PcmReader every 200 ms, STEMS_CUES when they change) and follows the play direction; an
 * unload (e.g. the music stick pulled) leaves stems mode and clears the mutes as a load does;
 * STEMS_MIX's summary splits the mixed calls by playing thread.
 * Step 9 (d30 run 4): the worker runs on cpu1 at SCHED_IDLE (it gets cpu1's idle time and never
 * holds up a player thread; cpu0 was 92-99 % busy); STEMS_READ says when a deck's reads change
 * pace (a deck without Master Tempo is read by JuceALSA at ~45,000 calls/s); STEMS_POS also gives
 * frames per call and repeated reads; the stems cache memory goes back to the system while a deck
 * has no stems track.
 * stemprobe (d29) hooks the same slot: `stems` refuses while `stemprobe = on`.
 */
#include "../../core/rrm.h"
#include "../../platform/decks.h"
#include "../../platform/media.h"
#include "stembank.h"
#include "stemcache.h"
#include "stemmix.h"
#include "stemsrc.h"
#include "stemsync.h"
#include "stemctl.h"
#include "../../platform/peek.h"
#include <sys/resource.h>
#include <sys/syscall.h>
#include <fcntl.h>

static char g_root[160] = "";             /* bench: stems_media; else the platform's /media */

/* load requests: poll thread → worker (one slot per deck; a newer load replaces an older one) */
static struct req {
    volatile uint32_t seq;                /* bumped by the poll thread after the fields are set */
    uint32_t id; int kind; int unload; char path[512];
} g_req[2];
static uint32_t g_done[2];                /* worker: last seq handled */

/* worker-owned results (later steps read them through a published pointer) */
static struct stm_bank g_bank[2];

/* poll thread: load records */
static struct { uint32_t state, id; } g_seen[2];

static int g_attached[2];                 /* worker: a bank is attached (for the summary) */
static uint32_t g_gen[2];                 /* worker (step 9): bumped at each attach */
#define KEEP_MS 2000
static long g_keep[2][3];                 /* worker (step 10): when the stem was last muted (diff mode) */

#define NPLAY 4
static volatile uint32_t g_play_calls[2][NPLAY];  /* audio side: calls that reached the mix, per playing slot */
static char g_play_name[NPLAY][20];               /* poll thread: the slot's thread name when learned */
static uint32_t g_play_base[2][NPLAY];            /* worker: counts at attach */
static volatile uint32_t g_play_last[2][NPLAY];   /* audio side: the last position each reader asked for (STEMS_POS) */
static volatile uint32_t g_play_frames[2][NPLAY]; /* audio side (step 9): frames asked for, per reader */
static volatile uint32_t g_play_rep[2][NPLAY];    /* audio side (step 9): calls at the same position as the reader's last */
_Static_assert(NPLAY == SMX_SLOTS, "one mix fade state per playing reader");

/* worker: one summary line per track that had a bank (light log) */
static void mix_summary(int d, const char *why)
{
    if (!g_attached[d]) return;
    g_attached[d] = 0;
    struct smx_stats m; smx_get_stats(d, &m);
    struct ssy_stats y; ssy_get_stats(d, &y);
    char sy[80];
    if (y.confirmed) snprintf(sy, sizeof sy, "timing confirmed (shift %d)", (int)y.shift);
    else snprintf(sy, sizeof sy, "timing %s after %u captures", y.refused ? "refused" : "not confirmed", y.captures);
    char th[300]; int tn = 0; th[0] = 0;
    for (int j = 0; j < NPLAY; j++) {
        uint32_t c = g_play_calls[d][j] - g_play_base[d][j];
        struct smx_stats js; smx_get_slot_stats(d, j, &js);
        if (c && tn < (int)sizeof th - 60) tn += snprintf(th + tn, sizeof th - (size_t)tn, "%s'%s' %u (%u mixed, %u not ready)", tn ? ", " : "", g_play_name[j], c, js.mixed, js.notready);
    }
    rrm_log("STEMS_MIX deck %d done (%s): %u calls mixed (%u.%u s read), %u calls stock while a page was not ready, %u while the timing was not confirmed; %s; calls by thread: %s",
            d + 1, why, m.mixed, m.frames / 44100, (m.frames % 44100) / 4410, m.notready, m.waiting, sy, tn ? th : "none");
}

static const char *fmt_name(int f) { return f == STM_FMT_FLAC ? "FLAC" : f == STM_FMT_WAV ? "WAV" : "?"; }

static void handle(int d)
{
    struct req r;
    uint32_t s1;
    do {                                  /* copy the request without a lock: retry if it moved */
        s1 = g_req[d].seq;
        __sync_synchronize();
        r.id = g_req[d].id; r.kind = g_req[d].kind; r.unload = g_req[d].unload; memcpy(r.path, g_req[d].path, sizeof r.path);
        __sync_synchronize();
    } while (s1 != g_req[d].seq);
    g_done[d] = s1;
    r.path[sizeof r.path - 1] = 0;
    sct_bank(d, 0);
    mix_summary(d, r.unload ? "unloaded" : "new track");
    ssy_stop(d);
    stc_detach(d, r.unload ? "unloaded" : "new track");    /* before the bank it reads is freed */
    stm_bank_free(&g_bank[d]);
    if (r.unload) { stc_release(d); return; }
    char why[240];
    long t0 = rrm_now_ms();
    int rc = stm_bank_find(g_root[0] ? g_root : rrp_media_root(), r.kind, r.id, r.path, &g_bank[d], why, sizeof why);
    long ms = rrm_now_ms() - t0;
    struct stm_bank *b = &g_bank[d];
    char ix[96] = "";
    if (b->index_bytes)
        snprintf(ix, sizeof ix, "; index.json %u KB %s%s", (b->index_bytes + 1023) / 1024,
                 b->index_cached ? "cached" : "read", b->has_v2 ? ", index-v2 present (not read)" : "");
    if (rc == STM_FOUND) {
        uint32_t s = b->frames / 44100;
        char pg[24] = "";
        if (b->fmt == STM_FMT_FLAC) snprintf(pg, sizeof pg, ", %u pages", b->role[0].pages);
        rrm_log("STEMS_BANK deck %d id %u: %s bundle %s, 4 roles checked, %u:%02u.%u (%u frames%s), three_part %d, %ld ms%s",
                d + 1, r.id, fmt_name(b->fmt), b->bundle, s / 60, s % 60, (b->frames % 44100) / 4410, b->frames,
                pg, b->three_part, ms, ix);
        struct stm_src src;
        if (stm_src_shift(r.path, &src, why, sizeof why)) {
            rrm_log("STEMS_MIX deck %d refused: %s (deck stays stock)", d + 1, why);
            stm_bank_free(b);
            stc_release(d);
            return;
        }
        smx_attach(d, src.shift, b->headroom);
        stc_roles(d, (1u << STM_NROLES) - 1);             /* all four roles: the timing check needs the full mix */
        if (stc_attach(d, b, why, sizeof why)) {
            rrm_log("STEMS_CACHE deck %d refused: %s (deck stays stock)", d + 1, why);
            stc_detach(d, "refused");
            stm_bank_free(b);
            stc_release(d);
            return;
        }
        smx_clear_stats(d);
        for (int j = 0; j < NPLAY; j++) g_play_base[d][j] = g_play_calls[d][j];
        g_gen[d]++;
        memset(g_keep[d], 0, sizeof g_keep[d]);
        ssy_arm(d, src.shift, b->frames);
        g_attached[d] = 1;
        sct_bank(d, 1);
        rrm_log("STEMS_MIX deck %d ready: %s, shift %d frames (predicted), headroom %.4f (%s); stock until the timing check confirms", d + 1, src.kind, (int)src.shift,
                (double)b->headroom, b->manifest ? "manifest" : "no manifest: 1.0");
    } else {
        rrm_log("STEMS_BANK deck %d id %u: %s (%s), %ld ms%s", d + 1, r.id, rc == STM_NONE ? "none" : "refused", why, ms, ix);
        stm_bank_free(&g_bank[d]);
        stc_release(d);                                   /* step 9: no stems track: the cache memory goes back */
    }
}

static volatile uint32_t g_reader[2];     /* each deck's PcmReader (Player + 0xc8), from the poll */

/* worker: the cues the player has buffered on deck d (CUE point, hot cues 1-8), on the stems
 * timeline, to the cache. A cue whose word does not read or looks wrong is left out. One
 * STEMS_CUES line when the set changes (at most one per 5 s per deck; light log). */
static void cues_tick(int d, long now)
{
    static uint32_t last[2][STC_CUES]; static long said[2]; static int pending[2], init;
    if (!init) { init = 1; memset(last, 0xff, sizeof last); }                    /* none known yet: no line for "no cues" */
    uint32_t rd = g_reader[d], fr[STC_CUES], st, pos;
    if (!g_attached[d] || !rd || !stc_live(d)) return;
    uint32_t frames = g_bank[d].frames;
    for (int c = 0; c < STC_CUES; c++) {
        fr[c] = STC_NOCUE;
        if (c == STC_CUES - 1) {                          /* step 8: the slip background playhead while slipping */
            int slipping; int32_t ms;
            if (!rrp_deck_slip(d, &slipping, &ms) && slipping && ms >= 0) {
                int64_t f = smx_frame(d, (uint32_t)((int64_t)ms * 441 / 10));
                if (f >= 0 && f < (int64_t)frames) fr[c] = (uint32_t)f;
            }
            continue;
        }
        uint32_t base = c ? rd + PCMR_HOTCUE + (uint32_t)(c - 1) * PCMR_HOTCUE_STRIDE : rd;
        uint32_t ost = c ? 0 : PCMR_CUE_STATE, opos = c ? 4 : PCMR_CUE_POS, want = c ? PCMR_HOTCUE_STORED : PCMR_CUE_READY;
        if (rrp_peek_word(base + ost, &st) || st != want || rrp_peek_word(base + opos, &pos)) continue;
        int64_t f = smx_frame(d, pos);
        if (f >= 0 && f < (int64_t)frames) fr[c] = (uint32_t)f;
    }
    stc_set_cues(d, fr);
    int changed = memcmp(fr, last[d], sizeof fr) != 0;
    if (changed) { memcpy(last[d], fr, sizeof fr); pending[d] = 1; }
    if (!pending[d] || now - said[d] < 5000) return;
    pending[d] = 0; said[d] = now;
    char l[200]; int n = 0, k = 0;
    for (int c = 0; c < STC_CUES; c++) {
        if (fr[c] == STC_NOCUE) continue;
        uint32_t s = fr[c] / 44100; k++;
        static const char *const NAME[STC_CUES] = { "CUE", "A", "B", "C", "D", "E", "F", "G", "H", "SLIP" };
        n += snprintf(l + n, sizeof l - (size_t)n, " %s %u:%02u.%u", NAME[c], s / 60, s % 60, (fr[c] % 44100) / 4410);
        if (n >= (int)sizeof l - 24) break;
    }
    rrm_log("STEMS_CUES deck %d: %d buffered cue%s%s (their stems pages are kept)", d + 1, k, k == 1 ? "" : "s", k ? l : "");
}

/* worker (step 8, d30 run 3: two readers of one deck were suspected at different places): every
 * 30 s while a stem is muted on deck d, each reader's calls, misses and last position. Light.
 * Step 9: the counts restart at each load (run 4: the first line after a load showed a wrapped
 * miss count); also frames per call and the calls that asked for the same position again. */
static void pos_tick(int d, long now)
{
    static long said[2]; static uint32_t calls0[2][NPLAY], miss0[2][NPLAY], fr0[2][NPLAY], rep0[2][NPLAY], gen0[2];
    if (!g_attached[d] || smx_get_audible(d) == SMX_ALL || now - said[d] < 30000) return;
    int first = !said[d] || gen0[d] != g_gen[d];
    said[d] = now; gen0[d] = g_gen[d];
    char l[400]; int n = 0;
    for (int j = 0; j < NPLAY; j++) {
        uint32_t c = g_play_calls[d][j], f = g_play_frames[d][j], rp = g_play_rep[d][j];
        struct smx_stats js; smx_get_slot_stats(d, j, &js);
        uint32_t dc = c - calls0[d][j], dm = js.notready - miss0[d][j], df = f - fr0[d][j], dr = rp - rep0[d][j];
        calls0[d][j] = c; miss0[d][j] = js.notready; fr0[d][j] = f; rep0[d][j] = rp;
        if (first || !dc || n > (int)sizeof l - 110) continue;
        if (dm > dc) dm = 0;                                         /* never a wrapped count */
        uint32_t p = g_play_last[d][j], sec = p / 44100;
        n += snprintf(l + n, sizeof l - (size_t)n, "%s'%s' %u calls (%u frames each, %u at the same position again), %u not ready, last at %u:%02u.%u", n ? "; " : "",
                      g_play_name[j], dc, df / dc, dr, dm, sec / 60, sec % 60, (p % 44100) / 4410);
    }
    if (n) rrm_log("STEMS_POS deck %d (30 s, a stem muted): %s", d + 1, l);
}

/* worker (step 9): each playing reader's pace on deck d every 5 s while a stems track is loaded;
 * one STEMS_READ line when it changes between normal (< 10,000 calls/s) and fast, at most one per
 * 10 s per deck. Run 4: deck 2 without Master Tempo was read at ~45,000 calls/s and leaked. */
#define READ_FAST 10000u
static void read_tick(int d, long now)
{
    static long last[2], said[2]; static uint32_t c0[2][NPLAY], gen0[2]; static int fast[2][NPLAY], init[2];
    if (now - last[d] < 5000) return;
    long dt = now - last[d]; last[d] = now;
    int fresh = !init[d] || gen0[d] != g_gen[d] || dt > 15000;
    init[d] = 1; gen0[d] = g_gen[d];
    char l[300]; int n = 0, changed = 0;
    for (int j = 0; j < NPLAY; j++) {
        uint32_t c = g_play_calls[d][j], dc = c - c0[d][j]; c0[d][j] = c;
        if (fresh || !g_attached[d]) { if (fresh) fast[d][j] = 0; continue; }
        uint32_t rate = (uint32_t)((uint64_t)dc * 1000 / (uint64_t)dt);
        int f = rate >= READ_FAST;
        if (f != fast[d][j] && (f || fast[d][j])) changed = 1;
        fast[d][j] = f;
        if (dc && n < (int)sizeof l - 60) n += snprintf(l + n, sizeof l - (size_t)n, "%s'%s' %s (%u calls/s)", n ? ", " : "", g_play_name[j], f ? "fast" : "normal", rate);
    }
    if (changed && n && now - said[d] >= 10000) {
        said[d] = now;
        rrm_log("STEMS_READ deck %d: %s", d + 1, l);
    }
}

/* step 9 (d30 run 4: cpu0 at 92-99 % while cpu1 was 45-55 % busy; the worker's pages came late):
 * the worker moves to cpu1 at SCHED_IDLE, so it only takes cpu1's idle time and every player
 * thread there (the audio threads) goes first. If the kernel refuses SCHED_IDLE, it stays where it
 * was (cpu0 and cpu1, nice 10). Test setting stems_worker = stock keeps the old placement. */
#ifndef SCHED_IDLE
#define SCHED_IDLE 5
#endif
static void worker_placement(void)
{
    char v[16];
    if (rrm_cfg("stems_worker", v, sizeof v) && !strcmp(v, "stock")) { rrm_log("STEMS_CPU worker: stock placement (stems_worker = stock), nice 10"); return; }
    struct { int prio; } sp = { 0 };
    long tid = (long)syscall(SYS_gettid);
    unsigned long m0 = rrm_thread_affinity();
    if (syscall(SYS_sched_setscheduler, tid, SCHED_IDLE, &sp) != 0) {
        rrm_log("STEMS_CPU worker: SCHED_IDLE refused (%d): stays as it was (core mask 0x%lx, nice 10)", errno, m0);
        return;
    }
    int rc = rrm_thread_set_affinity(2);
    rrm_log("STEMS_CPU worker: SCHED_IDLE, %s (core mask 0x%lx -> 0x%lx): it takes only idle time there", rc ? "core move refused" : "on cpu1", m0, rrm_thread_affinity());
}

/* step 10 (c): the roles the cache keeps, every pass of the worker (a mute must find its pages
 * soon). Until the timing check confirms: all four (handle, stemsync). Then sum mode: the three
 * stems, the audible ones filled first (step 9); diff mode: only the muted stems, each kept 2 s
 * after it is turned on again (its fade back reads it, and a quick second mute finds it). */
static void roles_tick(int d, long now)
{
    if (!g_attached[d] || !smx_confirmed(d)) return;
    unsigned need = smx_roles_needed(d);
    if (smx_get_mode() == SMX_SUM) { stc_roles(d, SMX_ALL); stc_prio(d, need); return; }
    unsigned m = 0;
    for (int r = 0; r < 3; r++) {
        if (need >> r & 1) g_keep[d][r] = now;
        if (g_keep[d][r] && now - g_keep[d][r] < KEEP_MS) m |= 1u << r;
    }
    stc_roles(d, m); stc_prio(d, 0);
}

static volatile int g_go;                                /* worker: 0 wait, 1 run, -1 end (stems refused) */
static void *worker(void *arg)
{
    (void)arg;
    if (!sct_wait_go(&g_go)) return NULL;
    rrm_thread_tag("stems", "rrm-stems");
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);
    worker_placement();
    long last_cues = 0;
    for (;;) {
        for (int d = 0; d < 2; d++) if (g_req[d].seq != g_done[d]) handle(d);
        long now = rrm_now_ms();
        if (now - last_cues >= 200) {
            last_cues = now;
            for (int d = 0; d < 2; d++) {
                cues_tick(d, now); pos_tick(d, now); read_tick(d, now);
            }
        }
        for (int d = 0; d < 2; d++) roles_tick(d, now);
        /* pages and timing checks: a short pause between them keeps this thread gentle; idle: 20 ms */
        int w = ssy_work();
        usleep(stc_work() || w ? 2000 : 20000);
    }
    return NULL;
}

/* ------------------------------ audio thread ------------------------------ */

typedef uint32_t (*fn_stream)(void *self, uint32_t pos, float *out, uint32_t n);
static fn_stream g_orig = (fn_stream)(uintptr_t)PCMR_STREAMAT;

/* callers by TLS pointer (TPIDRURO, no system call). Only the threads that play are mixed, known by
 * their names (d30 run fix): "JuceALSA" (the ALSA callback; Master Tempo off) and "FGPR:N" (the
 * Master Tempo worker: TimeStretchFGPR::run -> calcurate -> TimeStretch::getStreamAt, CODE). Every
 * other caller (the cue buffering after a load, AutoCue's search) always gets the stock output. */
#define NTHR 16
static volatile uint32_t g_thr_id[NTHR], g_thr_calls[NTHR], g_thr_tid[NTHR];
static volatile uint32_t g_play[NPLAY];   /* TLS pointers of the playing threads found so far */
/* step 10 (a) (d30 run 5: Master Tempo on let the vocal through 5-10 s, until the 5 s caller window
 * named FGPR:2): the poll thread lists the process's threads every 1 s and keeps the tids named
 * JuceALSA / FGPR:N here; a caller whose tid is listed becomes a playing thread at its first call
 * (one gettid per caller, and again only when the list changes) */
#define NPRE 16
static volatile uint32_t g_pre_tid[NPRE], g_pre_gen = 1;
static volatile uint32_t g_thr_pgen[NTHR];        /* audio side: the list generation a caller was checked against */
static volatile uint32_t g_thr_owner[NTHR], g_thr_base[NTHR];   /* audio side: the tid the entry's calls are counted for (a TLS block can be reused), calls before it */
static char g_pre_name[NPRE][20];                 /* poll thread: the names of the listed tids (for the log) */
static volatile uint32_t g_play_tid[NPLAY];       /* the slot's thread (for the 1 s check that it still plays) */
static volatile uint32_t g_play_new[NPLAY];       /* audio side → poll: claimed by name; 1 + the stock calls before */

/* audio side: a caller with this tid is on the list: take a free playing slot (-1: none) */
static int claim(uint32_t t, uint32_t tid, uint32_t calls)
{
    int on = 0;
    for (int i = 0; i < NPRE; i++) if (g_pre_tid[i] == tid) { on = 1; break; }
    if (!on || !tid) return -1;
    for (int k = 0; k < NPLAY; k++)
        if (!g_play[k] && __sync_bool_compare_and_swap(&g_play[k], 0, t)) {
            g_play_tid[k] = tid; g_play_new[k] = calls + 1;
            return k;
        }
    return -1;
}

static inline uint32_t tls(void)
{
#if defined(__arm__)
    uint32_t t; __asm__ volatile("mrc p15, 0, %0, c13, c0, 3" : "=r"(t)); return t;
#else
    return 1;
#endif
}

static uint32_t h_stream(void *self, uint32_t pos, float *out, uint32_t n)
{
    uint32_t r = g_orig(self, pos, out, n);
    if (__atomic_load_n(&g_go, __ATOMIC_RELAXED) != 1) return r;   /* refused or not started: the hook only calls stock */
    uint32_t me = (uint32_t)(uintptr_t)self;
    int d = me == g_reader[0] ? 0 : me == g_reader[1] ? 1 : -1;
    if (d < 0 || !out || !n || n > 65536) return r;
    uint32_t t = tls();
    int j = t == g_play[0] ? 0 : t == g_play[1] ? 1 : t == g_play[2] ? 2 : t == g_play[3] ? 3 : -1;
    if (j < 0) {
        uint32_t pg = g_pre_gen;
        for (int i = 0; i < NTHR; i++) {
            if (g_thr_id[i] == t) {                                   /* tid again after each 5 s window (a TLS block can be reused) */
                uint32_t c = g_thr_calls[i]++;
                if (!g_thr_tid[i] || g_thr_pgen[i] != pg) {           /* step 10: and when the name list changed */
                    uint32_t tid = (uint32_t)syscall(__NR_gettid);
                    g_thr_tid[i] = tid; g_thr_pgen[i] = pg;
                    if (tid != g_thr_owner[i]) { g_thr_owner[i] = tid; g_thr_base[i] = c; }   /* another thread on a reused TLS block */
                    j = claim(t, tid, c - g_thr_base[i]);
                }
                break;
            }
            if (!g_thr_id[i] && __sync_bool_compare_and_swap(&g_thr_id[i], 0, t)) {   /* a new caller: its tid, for its name */
                uint32_t tid = (uint32_t)syscall(__NR_gettid);
                g_thr_tid[i] = tid; g_thr_pgen[i] = pg; g_thr_owner[i] = tid; g_thr_base[i] = g_thr_calls[i];
                g_thr_calls[i]++;
                j = claim(t, tid, 0);
                break;
            }
        }
        if (j < 0) return r;
    }
    if (!stc_live(d)) return r;
    g_play_calls[d][j]++;
    g_play_frames[d][j] += n;
    if (g_play_last[d][j] == pos) g_play_rep[d][j]++;
    g_play_last[d][j] = pos;
    int64_t f = smx_frame(d, pos);
    stc_hint_play(d, f < 0 ? 0 : (uint32_t)f, n);  /* step 8: follows the read stream, not a reader parked elsewhere */
    ssy_feed(d, pos, out, n);                     /* the stock block, before the mix */
    smx_process_at(d, j, pos, out, n);            /* step 8: each reader its own fade */
    return r;
}

/* ------------------------------ poll thread ------------------------------- */

static uint32_t reader_of(int deck)
{
    uint32_t pe, b, e, player, rd;
    if (rrp_peek_word(PE_CELL, &pe) || !pe || rrp_peek_word(pe + 12, &b) || rrp_peek_word(pe + 16, &e) || e <= b || (e - b) / 4 <= (uint32_t)deck) return 0;
    if (rrp_peek_word(b + 4u * deck, &player) || !player || rrp_peek_word(player + PLAYER_PCMREADER, &rd)) return 0;
    return rd;
}

/* a thread's name (/proc/self/task/<tid>/comm), "" if unknown */
static void thr_name(uint32_t tid, char *out, int n)
{
    char p[48]; out[0] = 0;
    if (!tid) return;
    snprintf(p, sizeof p, "/proc/self/task/%u/comm", tid);
    int fd = open(p, O_RDONLY);
    if (fd < 0) return;
    int k = (int)read(fd, out, (size_t)n - 1);
    close(fd);
    if (k < 0) k = 0;
    out[k] = 0;
    for (int i = 0; i < k; i++) if (out[i] == '\n') { out[i] = 0; break; }
}

/* step 9: a thread's scheduling, from /proc/self/task/<tid>/stat (policy field 41, rt priority
 * 40, nice 19), e.g. "FIFO 49" or "OTHER nice 0"; "?" if it does not read */
static void thr_sched(uint32_t tid, char *out, int n)
{
    char p[48], b[512]; snprintf(out, (size_t)n, "?");
    if (!tid) return;
    snprintf(p, sizeof p, "/proc/self/task/%u/stat", tid);
    int fd = open(p, O_RDONLY);
    if (fd < 0) return;
    int k = (int)read(fd, b, sizeof b - 1);
    close(fd);
    if (k <= 0) return;
    b[k] = 0;
    char *q = strrchr(b, ')');
    if (!q) return;
    long f[42] = { 0 }; int i = 2; q++;                          /* q: " S ..." = field 3 on */
    while (*q && i < 41) {
        while (*q == ' ') q++;
        if (!*q) break;
        i++;
        int neg = *q == '-'; if (neg) q++;
        long v = 0; while (*q >= '0' && *q <= '9') v = v * 10 + (*q++ - '0');
        f[i] = neg ? -v : v;
        while (*q && *q != ' ') q++;
    }
    if (i < 41) return;
    static const char *const POL[] = { "OTHER", "FIFO", "RR", "BATCH", "?", "IDLE" };
    long pol = f[41];
    if (pol == 1 || pol == 2) snprintf(out, (size_t)n, "%s %ld", POL[pol], f[40]);
    else snprintf(out, (size_t)n, "%s nice %ld", pol >= 0 && pol <= 5 ? POL[pol] : "?", f[19]);
}

static int is_play_name(const char *n) { return !strcmp(n, RBP_AUDIO_THREAD) || !strncmp(n, RBP_MT_THREAD, sizeof RBP_MT_THREAD - 1); }

/* step 10 (a): every 1 s, the threads of the process named JuceALSA or FGPR:N (raw getdents64 on
 * /proc/self/task; light: about 60 short reads a second on the poll thread). Their tids go to the
 * list the hook checks; a playing slot whose thread has ended or was renamed is freed (one line);
 * a slot the hook took by name gets its STEMS_THREAD line here. */
struct ld64 { uint64_t ino; int64_t off; unsigned short reclen; unsigned char type; char name[]; };
static void scan_threads(void)
{
    static long last;
    long now = rrm_now_ms();
    if (now - last < 1000) return;
    last = now;
    for (int k = 0; k < NPLAY; k++) {                             /* slots the hook took by name: their line (the list as it was) */
        uint32_t tid = g_play_tid[k];
        if (!g_play[k] || !tid) continue;
        uint32_t nw = g_play_new[k];
        if (nw) {
            g_play_new[k] = 0;
            char nm[20], sc[24]; thr_name(tid, nm, sizeof nm); thr_sched(tid, sc, sizeof sc);
            if (!nm[0]) for (int i = 0; i < NPRE; i++) if (g_pre_tid[i] == tid) snprintf(nm, sizeof nm, "%.19s", g_pre_name[i]);   /* it ended already: its listed name */
            snprintf(g_play_name[k], sizeof g_play_name[k], "%.19s", nm);
            if (nw == 1) rrm_log("STEMS_THREAD playing thread tid %u '%s' learned by name (before its first call): stems from its first call; its scheduling %s", tid, nm, sc);
            else rrm_log("STEMS_THREAD playing thread tid %u '%s' learned by name (after %u stock calls: named after it started reading); its scheduling %s", tid, nm, nw - 1, sc);
        }
    }
    uint32_t got[NPRE]; char gn[NPRE][20]; int ng = 0, full = 0;
    int fd = open("/proc/self/task", O_RDONLY | O_DIRECTORY);
    if (fd < 0) return;
    static char buf[2048];
    for (;;) {
        long n = syscall(SYS_getdents64, fd, buf, sizeof buf);
        if (n <= 0) break;
        for (long o = 0; o < n;) {
            struct ld64 *e = (struct ld64 *)(buf + o);
            o += e->reclen;
            uint32_t tid = 0; const char *c = e->name;
            if (*c < '0' || *c > '9') continue;
            while (*c >= '0' && *c <= '9') tid = tid * 10 + (uint32_t)(*c++ - '0');
            char nm[20]; thr_name(tid, nm, sizeof nm);
            if (!is_play_name(nm)) continue;
            if (ng < NPRE) { memcpy(gn[ng], nm, sizeof nm); got[ng++] = tid; } else full = 1;
        }
    }
    close(fd);
    int same = 1;                                                  /* the list as a set */
    for (int i = 0; i < NPRE && same; i++) {
        uint32_t v = i < ng ? got[i] : 0; int f = !v;
        for (int x = 0; x < NPRE && !f; x++) f = g_pre_tid[x] == v;
        same = f;
    }
    for (int x = 0; x < NPRE && same; x++) {
        uint32_t v = g_pre_tid[x]; int f = !v;
        for (int i = 0; i < ng && !f; i++) f = got[i] == v;
        same = f;
    }
    if (!same) {
        for (int i = 0; i < NPRE; i++) { g_pre_tid[i] = 0; g_pre_name[i][0] = 0; }   /* (a caller checking meanwhile just misses once) */
        __sync_synchronize();
        for (int i = 0; i < ng; i++) memcpy(g_pre_name[i], gn[i], sizeof gn[i]);
        __sync_synchronize();
        for (int i = 0; i < ng; i++) g_pre_tid[i] = got[i];
        __sync_synchronize();
        g_pre_gen++;
    }
    for (int k = 0; k < NPLAY; k++) {
        uint32_t tid = g_play_tid[k];
        if (!g_play[k] || !tid) continue;
        int live = 0;
        for (int i = 0; i < ng; i++) if (got[i] == tid) live = 1;
        if (live || full) continue;
        char nm[20]; thr_name(tid, nm, sizeof nm);
        g_play[k] = 0; g_play_tid[k] = 0;
        if (nm[0]) rrm_log("STEMS_THREAD tid %u '%s' (was '%s') is not a playing thread now: its playing slot is free again", tid, nm, g_play_name[k]);
        else rrm_log("STEMS_THREAD tid %u '%s' ended: its playing slot is free again", tid, g_play_name[k]);
    }
}

/* every 5 s: name the deck readers' callers (/proc, by the tid the hook noted in that window; the
 * tid is noted again each window, as a new thread can get an ended thread's TLS block). A caller
 * named "JuceALSA" or "FGPR:N" with >= 200 calls in the window becomes a playing thread (up to 4:
 * a Master Tempo switch brings in the other one); a playing slot whose thread is now named
 * otherwise is dropped. Never the busiest caller as such: right after a load another thread reads
 * ~13x real time (d30 run). Each change gets one STEMS_THREAD line listing every caller; if no
 * playing thread is found within 60 s of the first call, one warning line. */
static void learn_audio_thread(void)
{
    static long last, first; static uint32_t prev[NTHR]; static int warned;
    long now = rrm_now_ms();
    if (now - last < 5000) return;
    last = now;
    uint32_t dl[NTHR], tid[NTHR]; char nm[NTHR][20], list[480]; int ln = 0;
    list[0] = 0;
    for (int i = 0; i < NTHR; i++) {
        uint32_t c = g_thr_calls[i]; dl[i] = c - prev[i]; prev[i] = c; nm[i][0] = 0; tid[i] = 0;
        if (!g_thr_id[i]) continue;
        tid[i] = g_thr_tid[i];
        thr_name(tid[i], nm[i], sizeof nm[i]);
        g_thr_tid[i] = 0;                                         /* noted again by the next call */
        if (dl[i] && ln < (int)sizeof list - 40) ln += snprintf(list + ln, sizeof list - (size_t)ln, "%s tid %u '%s' %u", ln ? "," : "", tid[i], nm[i], dl[i]);
    }
    if (ln && !first) first = now;
    for (int i = 0; i < NTHR; i++) {
        if (!g_thr_id[i] || !nm[i][0]) continue;
        int k = -1, free_k = -1;
        for (int j = 0; j < NPLAY; j++) { if (g_play[j] == g_thr_id[i]) k = j; if (!g_play[j] && free_k < 0) free_k = j; }
        if (k >= 0 && !is_play_name(nm[i])) {
            g_play[k] = 0; g_play_tid[k] = 0;
            rrm_log("STEMS_THREAD tid %u '%s' no longer a playing thread: not mixed; callers in 5 s:%s", tid[i], nm[i], list);
        } else if (k < 0 && free_k >= 0 && is_play_name(nm[i]) && dl[i] >= 200) {
            snprintf(g_play_name[free_k], sizeof g_play_name[free_k], "%.19s", nm[i]);
            g_play_tid[free_k] = tid[i];
            g_play[free_k] = g_thr_id[i];
            char sc[24]; thr_sched(tid[i], sc, sizeof sc);
            rrm_log("STEMS_THREAD playing thread tid %u '%s' (%u calls in 5 s): stems can play from it; callers in 5 s:%s; its scheduling %s", tid[i], nm[i], dl[i], list, sc);
        }
    }
    int np = 0;
    for (int j = 0; j < NPLAY; j++) np += g_play[j] != 0;
    if (!np && first && !warned && now - first >= 60000) {
        warned = 1;
        rrm_log("STEMS_THREAD no deck reader call from '%s' or '%s*' yet (stems stay stock); callers in 5 s:%s", RBP_AUDIO_THREAD, RBP_MT_THREAD, ln ? list : " none");
    }
}

/* test setting stems_mute (until the controls exist): "vocal", "drums", "harmonics" in any
 * order (",", " " or "+" between), or "none". Applied at each load and when it changes. */
static char g_mute_cfg[48] = "\x01";
static unsigned mute_mask(const char *v)
{
    unsigned m = 0;
    if (strstr(v, "vocal")) m |= 1;
    if (strstr(v, "drum")) m |= 2;
    if (strstr(v, "harm")) m |= 4;
    return m;
}
static void apply_mutes(int d, const char *why)
{
    int on, by; unsigned muted;
    sct_state(d, &on, &muted, &by);
    if (muted == mute_mask(g_mute_cfg)) return;
    sct_set_muted(d, mute_mask(g_mute_cfg), why);
}

static void st_poll(void)
{
    scan_threads();
    learn_audio_thread();
    {   /* step 11 (run 7): sum is the mix; stems_mix = diff (step 10 (c)) stays a test setting only:
         * stock - the muted stems leaves the separation's residue audible and lets a muted stem through
         * while a new mute's pages decode */
        char mv[16]; static int said = -1;
        int mode = rrm_cfg("stems_mix", mv, sizeof mv) && !strcmp(mv, "diff") ? SMX_DIFF : SMX_SUM;
        smx_mode(mode);
        if (mode != said) {
            said = mode;
            rrm_log("STEMS_MIX mode %s", mode == SMX_DIFF ? "diff (the player's mix minus the muted stems; test setting stems_mix = diff)" : "sum (the audible stems added up)");
        }
    }
    sct_poll();
    char v[48];
    if (!rrm_cfg("stems_mute", v, sizeof v)) v[0] = 0;
    int mute_changed = strcmp(v, g_mute_cfg) != 0;
    if (mute_changed) snprintf(g_mute_cfg, sizeof g_mute_cfg, "%s", v);
    for (int d = 0; d < 2; d++) {
        uint32_t rd = reader_of(d);
        if (rd != g_reader[d]) g_reader[d] = rd;
        if (mute_changed && g_seen[d].state == 18) apply_mutes(d, "test setting stems_mute");
    }
    for (int d = 0; d < 2; d++) {
        uint32_t st = 0, id = 0; int kind = 0;
        if (rrp_deck_rec(d, &st, &kind, &id)) continue;
        if (st == 18 && (g_seen[d].state != 18 || id != g_seen[d].id)) {
            char p[512];
            if (rrp_deck_path(d, p, sizeof p)) p[0] = 0;
            g_req[d].id = id; g_req[d].kind = kind; g_req[d].unload = 0;
            memcpy(g_req[d].path, p, sizeof p);
            __sync_synchronize();
            g_req[d].seq++;
            sct_load(d);                                          /* mutes reset and stems mode left at every load */
            if (mute_mask(g_mute_cfg)) apply_mutes(d, "test setting stems_mute, at load");
        } else if (st != 18 && g_seen[d].state == 18) {          /* unloaded, or a new load starts */
            g_req[d].unload = 1; g_req[d].path[0] = 0;
            __sync_synchronize();
            g_req[d].seq++;
            sct_reset(d, st == 7 ? "track load" : "track unloaded");   /* d30 run 2: stems mode left, mutes cleared, BEAT LOOP stops */
        }
        g_seen[d].state = st; g_seen[d].id = id;
    }
}

/* everything that can fail, the patches last: a refusal leaves none of the stems patches and no thread of
 * ours. The shared KeyManager::onKey hook (core) can stay in: without the stems key handler it only calls
 * stock and the other modules' handlers, as it does when another module installed it. */
static int st_install(const rrm_patch *p, int n)
{
    pthread_t t; pthread_attr_t a;
    __atomic_store_n(&g_go, 0, __ATOMIC_RELEASE);
    pthread_attr_init(&a); pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED); pthread_attr_setstacksize(&a, 256 * 1024);
    int rc = pthread_create(&t, &a, worker, NULL);
    pthread_attr_destroy(&a);
    if (rc) { rrm_log("STEMS refused: worker thread not started (%d)", rc); return -1; }
    if (sct_init() != 0) { __atomic_store_n(&g_go, -1, __ATOMIC_RELEASE); return -1; }
    if (rrm_onkey_install() != 0) {
        rrm_log("STEMS refused: KeyManager::onKey not stock (the controls need it)");
        sct_start(0); __atomic_store_n(&g_go, -1, __ATOMIC_RELEASE);
        return -1;
    }
    return rrm_patch_all(p, n);
}

static int st_init(void)
{
    if (rrm_cfg_on("stemprobe", 0)) {
        rrm_log("STEMS refused: stemprobe is on (both hook getStreamAt); set stemprobe = off to use stems");
        return -1;
    }
    {   char mv[16]; smx_mode(rrm_cfg("stems_mix", mv, sizeof mv) && !strcmp(mv, "diff") ? SMX_DIFF : SMX_SUM); }
    rrm_patch p[2] = {
        { PCMR_SLOT_STREAMAT, PCMR_STREAMAT, (void *)h_stream, "PcmReader::getStreamAt" },
        sct_led_patch(),
    };
    char m[160];
    if (rrm_cfg("stems_media", m, sizeof m) && m[0] == '/') snprintf(g_root, sizeof g_root, "%s", m);   /* bench */
    int ok = st_install(p, 2) == 0;
    sct_start(ok);                                        /* the hooks idle until here: no bank, no controls */
    __atomic_store_n(&g_go, ok ? 1 : -1, __ATOMIC_RELEASE);
    if (!ok) return -1;
    rrm_log("STEMS on (d30 step 11): bank lookup at each load (index.json, 44.1 kHz FLAC / WAV banks), page cache %u pages per role + %u at each buffered cue and the slip playhead, timing check against the full mix, mix in getStreamAt (%s; all stems on = stock untouched), playing threads learned by name every 1 s; controls: hold BEAT LOOP %d ms = pads 1 vocal, 2 harmonics, 3 drums, 4 bypass", STC_SLOTS, STC_CUE_PAGES, smx_get_mode() == SMX_DIFF ? "diff: the player's mix minus the muted stems" : "sum", SCT_HOLD_MS);
    return 0;
}

const rrm_module rrm_mod_stems = { "stems", 0, st_init, st_poll, 0 };
