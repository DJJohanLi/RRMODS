/* jump.c -- XDJ-RR Mods: beat jump pages 3 and 4 (build d35, d36).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Stock beat jump mode (pad mode 4) has two pages on the BEAT JUMP button: page 1 = -1 / +1 / -2 / +2
 * beats, page 2 = -4 / +4 / -8 / +8 (page byte PlayerInnards +0x7b). This module adds page 3 on the same
 * button: -16 / +16 / -32 / +32. The cycle is page 1 -> 2 -> 3 -> 1:
 *   - BEAT JUMP pressed in mode 4 on page 2, bank 3 off: the press is kept (the player never sees it),
 *     bank 3 goes on. The player's page byte stays 1 (page 2), so its LEDs look like page 2.
 *   - BEAT JUMP pressed with bank 3 on: bank 3 off, the press goes to the player, which flips its page
 *     byte 1 -> 0: page 1.
 *   - Pads in mode 4 with bank 3 on: press, hold and release are kept; the press calls the same engine
 *     call the player's pad code makes (DjEngineIF::playBeatJump, onKey_Pad 0x279a04) on the same thread
 *     (the key thread), with -16 / +16 / -32 / +32. The engine refuses a jump past the track's ends, as
 *     for any stock jump.
 * Bank 3 goes off on another pad-mode key, a load on that deck, SHIFT + pad (the pad goes to the
 * player: its loop move), a pad press when the deck is no longer in mode 4, or when the stems controls
 * own the deck (stems mode). The stock beat jump indicator draws only 1 / 2 / 4 / 8 (a 16 would show
 * as "1"), so each jump and the page change show on the MODS menu readout ("JUMP -16", "PAGE 3"; it
 * has room for 8 characters, so 128 is "JMP -128").
 * With jump_remember = on (on by default; off is v1.1.0's behaviour: another pad mode leaves the page)
 * the page is remembered per deck while the pads are HOT CUE, BEAT LOOP, SLIP LOOP or stems, as the
 * player remembers page 1 / 2: BEAT JUMP then goes to the player as always (it sets mode 4 again), and
 * the page comes back on that key's release, or on a pad press if the mode was not set yet by then. A
 * load on that deck, or a page the player changed itself, forgets it (issue #4).
 *
 * d36: page 4 = -64 / +64 / -128 / +128, after page 3 on the same button: page 1 -> 2 -> 3 -> 4 -> 1
 * (the press on page 3 is kept too; the press on page 4 goes to the player, which flips to page 1).
 * The BEAT JUMP LED shows the page: stock on pages 1 and 2, an even blink (500 ms on, 500 ms off) on
 * page 3, two short flashes and a pause every second on page 4 (issue #4: d38's 1000 ms blink was hard
 * to tell from page 3's; ui::Player::checkLedStat after stock: through the stems module's hook
 * when it is in, else our own stock-checked patch of that slot, made from the poll thread after
 * every module's init). A refused jump is logged with the time since the last one (the engine gives
 * no room while its refusal flags are set, Player::getJumpableNumOfBeats, CODE; +0xf35's meaning *unconfirmed*).
 *
 * d37: page 4 jumps directly. playBeatJump only reaches what the deck's PcmReader holds
 * decoded (about 20 s each way, unconfirmed), so it refused every +-64 / +-128 in d36 run 1. Page 4 now
 * moves the position itself, the way the factory console's `jump` command does (setPlayingTime ->
 * Player::setPlayingPosition(pos, false)), in samples: target = now + the grid's time from the current
 * beat to the beat n away (as Loop::calcBeatJumpPoint steps the grid), or n x the beat width when the
 * track has no grid. Past the track's start or end: refused, as stock. Each jump logs the position
 * before, the target, right after, and once more about 0.5 s later (with play / loop / slip flags), so
 * a gap, the beat phase and loops can be judged from the log. Pages 1-3 stay on playBeatJump. The
 * calls are stock-checked at install; any mismatch leaves page 4 out (page 3 -> page 1 as in d35).
 *
 * d38: page 4 goes through stock Player::playBeatJump without its buffer limit (like
 * stock pages 1-3 in a loop (the loop moves) and when paused (both directions)). A small thunk makes the
 * stock frame and enters Player::playBeatJump after its getJumpableNumOfBeats check; the state checks of
 * that call (its +0xf35 / +0xf36 / ... flags, reservations) are read by us first. The d37 direct jump stays
 * as the fallback when those words are not stock. A sampler thread reads the deck's position every
 * 20 ms while a deck is on page 4: the rate before a far jump, the landing, the stall and the lag after
 * it (JUMP_FAR_T); with `jump_phase = on` (default) a lag of 5-500 ms is corrected once, as soon as
 * the deck plays on at its rate (one forward / back move by the lag, through setPlayingPosition).
 * Far jumps and refusals are all logged, rate-limited.
 *
 * Safety: the engine call is stock-checked at install (two words) and the player's DjEngineIF must be
 * the one getInstance returns (else the pad goes to the player); every press re-reads the deck's ui::Player and PlayerInnards through
 * rrp_deck_innards (identity-checked). Anything unexpected: the key goes to the player as stock.
 * Nothing is written to the player's state except, on page 4, the position (through the player's own
 * setPlayingPosition).
 */
#include "../../core/rrm.h"
#include "../../platform/input.h"
#include "../../platform/peek.h"
#include "../../platform/decks.h"
#include "../menu/menu.h"
#include "../stems/stemctl.h"

typedef int (*fn_bj)(void *dj, int ch, int beats);

static const int STEP[2][4] = { { -16, 16, -32, 32 }, { -64, 64, -128, 128 } };   /* pages 3 and 4; pads 1-4, as stock: left back, right forward */

static struct jd {
    volatile int bank3;                            /* 0 stock, 3 page 3, 4 page 4 */
    volatile int own[4];                           /* pad presses kept (press ownership) */
    volatile int own_key;                          /* the BEAT JUMP press we kept (its hold / release are ours) */
    volatile int back;                             /* 3 / 4: the page another pad mode interrupted; 0 none */
    volatile int ret;                              /* BEAT JUMP was pressed to come back: resume() may take back */
} g_j[2];
static volatile int g_shift[3];
static int g_on;
static int g_far;                                          /* 0 no page 4, 1 stock path (d38), 2 direct jump (d37 fallback) */
static int g_remember;                                     /* jump_remember (on by default): page 3 / 4 comes back after another pad mode */
static volatile unsigned g_jumps, g_refused, g_pages, g_pages4, g_nojump;
static long g_last_jump_ms[2];

static void leave(int d, const char *why)
{
    int b = g_j[d].bank3;
    if (!b) return;
    g_j[d].bank3 = 0;
    rrm_log("JUMP deck %d page %d off (%s)", d + 1, b, why);
}

/* 0 = deck d is in beat jump mode (page byte in *page); else why not, for the log */
static const char *deck_mode(int d, uint32_t *inn, int *page)
{
    uint32_t pl, mode = 0;
    uint8_t pg = 0;
    if (rrp_deck_innards(d, &pl, inn)) return "player check failed";
    if (rrp_peek_word(*inn + PI_PADMODE, &mode) || rrp_peek(*inn + PI_PAGE_BEATJUMP, &pg, 1)) return "player check failed";
    *page = pg;
    return mode == 4 ? NULL : "not in beat jump mode";
}

/* the page another pad mode interrupted, once the player is in beat jump mode again on its page 2 */
static void resume(int d)
{
    struct jd *k = &g_j[d];
    uint32_t inn;
    int page = 0, on, byp; unsigned muted;
    if (!g_remember || !k->ret || k->bank3) return;
    sct_state(d, &on, &muted, &byp);
    if (on || deck_mode(d, &inn, &page)) return;           /* stems still has the pads, or the mode is not set yet: at the next key */
    int b = k->back == 4 && !g_far ? 3 : k->back;
    k->ret = 0; k->back = 0;
    if (page != 1 || !b) return;                           /* the player is on page 1: so are we */
    k->bank3 = b;
    rrm_menu_readout_text(b == 4 ? "PAGE 4" : "PAGE 3");
    rrm_log("JUMP deck %d page %d on again (it was on before the other pad mode)", d + 1, b);
}

/* the readout draws 8 characters: "JUMP -128" would show as "JUMP -12" */
static void jump_text(char *t, size_t n, int beats) { snprintf(t, n, beats > 99 || beats < -99 ? "JMP %+d" : "JUMP %+d", beats); }

/* 1 = the player's engine (innards +0x30) is the DjEngineIF getInstance returns, as stock's pad code uses */
static int engine_ok(int d, uint32_t inn, uint32_t *dj)
{
    void *inst = rrm_dj();
    *dj = 0;
    if (!rrp_peek_word(inn + PI_DJ, dj) && *dj && (void *)(uintptr_t)*dj == inst) return 1;
    g_refused++;
    if (g_refused <= 5) rrm_log("JUMP deck %d refused: the player's engine 0x%x is not DjEngineIF 0x%x (pad to the player)", d + 1, *dj, (unsigned)(uintptr_t)inst);
    return 0;
}

static void do_jump(int d, uint32_t dj, int beats)
{
    int r = CALL(fn_bj, A_DJ_BEATJUMP)((void *)(uintptr_t)dj, d, beats);
    long now = rrm_now_ms(), since = g_last_jump_ms[d] ? now - g_last_jump_ms[d] : -1;
    g_jumps++;
    char t[12];
    jump_text(t, sizeof t, beats);
    if (r) { rrm_menu_readout_text(t); g_last_jump_ms[d] = now; }
    else g_nojump++;
    if (g_jumps <= 20 || g_jumps % 50 == 0 || (!r && g_nojump <= 30))   /* light: the first 20, every 50th, the first 30 refusals */
        rrm_log("JUMP deck %d %+d beats: %s, %ld ms after the last jump (%u jumps, %u refused so far)", d + 1, beats,
                r ? "jumped" : "not jumped (the engine gave no room: not decoded that far yet, or past the track's start or end; R7)", since, g_jumps, g_nojump);
}

/* ---- d37: page 4 direct jump ---- */
typedef long (*fn_pe_ch)(void *pe, int ch);
typedef void *(*fn_pl_ptr)(void *pl);
typedef long (*fn_pl_long)(void *pl);
typedef void (*fn_pl_setpos)(void *pl, long pos, int flag);
static long ff(double x) { long i = (long)x; return (double)i > x ? i - 1 : i; }   /* floor, no libm */
static int g_phase_on;                                     /* jump_phase: correct the lag after a far jump */
static struct far_chk { int d, beats; long target, at_ms; volatile int pending; } g_fc;
static volatile unsigned g_far_jumps, g_far_refused;

static int words(uint32_t a, uint32_t w0, uint32_t w1)
{
    uint32_t w[2];
    return !rrp_peek(a, w, 8) && w[0] == w0 && w[1] == w1;
}
static int far_check(void)
{
    static const struct { uint32_t a, w0, w1; const char *n; } C[] = {
        { A_PE_GETPOS, PE_GET_W0, PE_GET_W1, "PlayEngine::getPlayingPosition" },
        { A_PE_ISLOOP, PE_GET_W0, PE_GET_W1, "PlayEngine::isLooping" },
        { A_PE_ISPLAY, PE_GET_W0, PE_GET_W1, "PlayEngine::isPlaying" },
        { A_PE_ISSLIPON, PE_GET_W0, PE_GET_W1, "PlayEngine::isSlipModeOn" },
        { A_PL_SETPOS, PL_SETPOS_W0, PL_SETPOS_W1, "Player::setPlayingPosition" },
        { A_PL_BEATPOS, PL_BEATPOS_W0, PL_BEATPOS_W1, "Player::getBeatPosInfo" },
        { A_PL_QBPM, PL_QBPM_W0, PL_QBPM_W1, "Player::getQuantizedBpm" },
        { A_PL_TOTLEN, PL_TOTLEN_W0, PL_TOTLEN_W1, "Player::getTotalLength" },
    };
    for (unsigned i = 0; i < sizeof C / sizeof *C; i++)
        if (!words(C[i].a, C[i].w0, C[i].w1)) {
            uint32_t w[2] = { 0, 0 };
            rrp_peek(C[i].a, w, 8);
            rrm_log("JUMP page 4 refused: %s not stock (0x%x 0x%x) -- page 3 goes back to page 1", C[i].n, w[0], w[1]);
            return 0;
        }
    return 1;
}

/* the engine's PlayEngine and the deck's playengine::Player (identity-checked), or NULL */
static void *far_player(int d, void **pe)
{
    uint32_t e = 0, b = 0, en = 0, pl = 0, vt = 0;
    *pe = NULL;
    if (rrp_peek_word(PE_CELL, &e) || !e) return NULL;
    if (rrp_peek_word(e + PE_PLAYERS, &b) || rrp_peek_word(e + PE_PLAYERS + 4, &en) || !b || en < b) return NULL;
    if ((uint32_t)d >= (en - b) / 4 || rrp_peek_word(b + 4 * d, &pl) || !pl) return NULL;
    if (rrp_peek_word(pl, &vt) || vt != PLE_VTBL) return NULL;
    *pe = (void *)(uintptr_t)e;
    return (void *)(uintptr_t)pl;
}

/* samples from the current beat to the beat n away on the grid; 0 = done (*delta), else why not */
static const char *grid_delta(void *pl, long pos, int n, long *delta, int *grid)
{
    uint32_t bp = (uint32_t)(uintptr_t)CALL(fn_pl_ptr, A_PL_BEATPOS)(pl), has = 0, off = 0, b = 0, e = 0;
    *grid = 0;
    if (bp && !rrp_peek_word(bp, &has) && has && !rrp_peek_word(bp + BP_OFFSET, &off)
        && !rrp_peek_word(bp + BP_BEATS, &b) && !rrp_peek_word(bp + BP_BEATS + 4, &e) && b && e > b && (e - b) % 8 == 0
        && (e - b) / 8 < 200000) {
        long cnt = (long)((e - b) / 8), lo = 0, hi = cnt - 1;
        long cur = (long)((double)pos / 44.1) - (long)(int32_t)off;
        uint32_t ms = 0, m2 = 0;
        if (rrp_peek_word(b + BEAT_MS, &ms)) return "grid read failed";
        if (cur < (long)ms) lo = hi = 0;                   /* before the first beat: count from it */
        else while (lo < hi) {                             /* last beat at or before the position */
            long mid = (lo + hi + 1) / 2;
            if (rrp_peek_word(b + 8 * mid + BEAT_MS, &ms)) return "grid read failed";
            if ((long)ms <= cur) lo = mid; else hi = mid - 1;
        }
        long j = lo + n;
        if (j < 0) return "past the track's start (grid)";
        if (j >= cnt) return "past the track's end (grid)";
        if (rrp_peek_word(b + 8 * lo + BEAT_MS, &ms) || rrp_peek_word(b + 8 * j + BEAT_MS, &m2)) return "grid read failed";
        *grid = 1;
        *delta = ff(((double)(int32_t)m2 - (double)(int32_t)ms) * 44.1);
        return NULL;
    }
    long q = CALL(fn_pl_long, A_PL_QBPM)(pl) & 0xffff;       /* no grid: bpm x 100, as Bpm::getBeatWidthSample */
    if (q < 2000 || q > 99900) return "no beat grid and no BPM";
    *delta = ff(n * 264600000.0 / (double)q + 0.5);
    return NULL;
}


/* ---- d38: page 4 through stock Player::playBeatJump, without the buffer limit ---- */
int jf_bj_thunk(void *pl, int n) __attribute__((visibility("hidden")));
__asm__(".text\n.arm\n.align 2\n.global jf_bj_thunk\n.hidden jf_bj_thunk\n.type jf_bj_thunk, %function\n"
        "jf_bj_thunk:\n"
        "  push {r4, r5, lr}\n"                            /* Player::playBeatJump's own frame */
        "  sub sp, sp, #20\n"
        "  mov r4, r0\n"
        "  mov r5, r1\n"
        "  str r1, [sp, #12]\n"                            /* the count, where its body reads it */
        "  ldr ip, 1f\n"
        "  bx ip\n"                                         /* on at 0x815d0; returns through its epilogue */
        ".align 2\n1: .word " A_PLBJ_BODY_ASM "\n.size jf_bj_thunk, .-jf_bj_thunk\n");

typedef int (*fn_rsv)(void *pl, unsigned m);
_Static_assert(A_PLBJ_BODY == 0x000815d0u, "A_PLBJ_BODY_ASM must match A_PLBJ_BODY");
static int stock_path_check(void)
{
    static const struct { uint32_t a, w; } C[] = PLJ_CHECKS;
    for (unsigned i = 0; i < sizeof C / sizeof *C; i++) {
        uint32_t w = 0;
        if (rrp_peek_word(C[i].a, &w) || w != C[i].w) {
            rrm_log("JUMP page 4 stock path refused: 0x%x holds 0x%x, not 0x%x -- page 4 %s", C[i].a, w, C[i].w,
                    g_far == 2 ? "jumps directly (d37)" : "off");
            return 0;
        }
    }
    return 1;
}
static int rd8(uint32_t a, uint8_t *b) { return rrp_peek(a, b, 1); }
/* getJumpableNumOfBeats's state checks (0x7f6e0-0x7f78c), read only: NULL = free, else why not */
static const char *bj_busy(uint32_t pl, int *q)
{
    uint32_t c = 0;
    uint8_t b = 0;
    *q = 0;
    if (rrp_peek_word(pl + PL_QCELL, &c) || !c || rd8(c + 8, &b)) return "player read failed";
    *q = b;
    if (b && (rd8(pl + PL_QWAIT, &b) || b)) return "stock refusal (+0xf35)";
    if (rd8(pl + PL_F36, &b) || b) return "engine busy (+0xf36)";
    if (rd8(pl + PL_E67, &b) || b) return "engine busy (+0xe67)";
    if (rrp_peek_word(pl + PL_F04, &c)) return "player read failed";
    if (c && (rd8(c + 12, &b) || b)) return "engine busy (+0xf04)";
    if (CALL(fn_rsv, A_PL_ISRESERVED)((void *)(uintptr_t)pl, ~8u) & 0xff) return "another reservation pending (stock)";
    if (rrp_peek_word(pl + PL_E9C, &c) || !c || rd8(c + 8, &b) || b) return "engine busy (+0xe9c)";
    if (rd8(pl + PL_F27, &b) || b) return "engine busy (+0xf27)";
    return NULL;
}

/* rate-limited far jump lines: at most 12 a second, 1,000 per power-on; the rest counted (d38b: 4 / 400
 * dropped 117 lines of d38 run 1). Called from the key thread and the follower: a lock keeps the count. */
static unsigned g_flog, g_flog_drop;
static pthread_mutex_t g_flog_mx = PTHREAD_MUTEX_INITIALIZER;
static int far_log_ok(void)
{
    static long win;
    static int inwin;
    int ok;
    pthread_mutex_lock(&g_flog_mx);
    long now = rrm_now_ms();
    if (now - win >= 1000) { win = now; inwin = 0; }
    if (g_flog >= 1000 || inwin >= 12) { g_flog_drop++; ok = 0; }
    else { g_flog++; inwin++; ok = 1; }
    pthread_mutex_unlock(&g_flog_mx);
    return ok;
}

/* ---- d38b: the follower. One per deck, every 20 ms while the deck is on page 4 (or a run is open).
 * A reference line while the deck plays steadily: expected(t) = p_ref + r (t - t_ref) + D. A far jump's
 * landing shows as a jump of the position off that line (> 2 s); D grows by that press's grid size (the
 * nearest of the open run's presses; else the measured jump), and the run stays open. When the deck
 * plays on at r and no press is waiting to land, the lag (expected - position) is corrected once
 * (jump_phase), so a run of quick presses gets one correction after its last landing. d38 kept one
 * window per press: each new press cancelled it, and the next had no rate (d38 run 1). ---- */
#define FS_RING 32
#define FS_NP   8
static struct fpress { int n; long t, delta; } g_press[2][FS_NP];   /* key thread -> follower */
static volatile unsigned g_np[2];                          /* presses written (entry = count % FS_NP) */
static struct fol {
    long t[FS_RING], p[FS_RING];                           /* the ring: last 640 ms */
    unsigned char play[FS_RING];
    long p2[FS_RING];                                      /* d39b: the other deck's position at the same moment */
    unsigned char ok2[FS_RING];                            /* d39b: the other deck playing (no loop, no SLIP) */
    unsigned n;
    int anchored;                                          /* the line is valid */
    long t_ref, p_ref, D, t_anchor;
    double r;
    unsigned seen;                                         /* presses taken from g_press */
    int run;                                               /* 0 none, 1 pressed / landed, waiting for steady play, 2 corrected: lag again at +300 ms */
    int presses, landings, nk, stall_ms, landed_beats;
    long t_first, t_lastpress, t_land, p_land, t_corr, lag, lagk[3], sizes[4], len, wait_ms;
    int nsz;
    long last_t, last_p;
    long t_end;                                            /* d39: when the last run ended with the line kept (0 none) */
    double r_end;                                          /* d39: that run's rate */
    const char *why;                                       /* d39: why fs_rate said no (for the log) */
    /* d39b: the run's reference against the other deck (phase in beats, before the press) */
    int line_ok, d2;                                       /* the line has a measured rate; deck 2's phase was taken */
    double phi0, br2, r2a;                                 /* beat(deck) - beat(other) before the press; the other's beats / samples per ms */
    long t_a, q_a;                                         /* that sample's time and the other deck's position there (review 1) */
    int by2;                                               /* the correction used the other deck */
    double r1c;                                            /* this deck's rate after the landing, kept for the 300 ms check */
    long t_s0, p_s0, stall_sum;                            /* the first steady sample after the last landing; the stalls added up (ms) */
    const char *why2;                                      /* why deck 2 was no reference (for the log) */
    char refs[256];                                        /* the three lag figures, for the run's log line */
    /* d39c: the last good phase to the other deck (after a run corrected against it, or one under 5 ms), for the
     * next run after a missed one */
    int k_ok, missed, rest, unm;                           /* kept phase valid; a run missed since; this run restores it; a landing counted unmatched */
    double kphi, kr2, rest_b;                              /* the kept phase (beats), the other deck's rate then; this run's restore (beats) */
    long kt;                                               /* when it was kept */
    char rlog[96];                                         /* the restore, for the run's log line */
    double len1b;                                          /* this deck's beat in samples at the press (d2_ref) */
    int byl, mlag_ok, kml_ok;                              /* review: the lag went by the line; this run's lag figure taken; the misses' sum known */
    long mlag, kml;                                        /* this run's lag figure (samples); the lag the missed runs since the kept phase left */
} g_fol[2];
static volatile unsigned g_far_corr, g_far_corr_skip, g_far_runs, g_far_kept, g_far_d2;
static volatile unsigned g_far_drop, g_far_unm, g_far_rest, g_far_relag;   /* d39c: samples dropped (preempted); unmatched landings counted; kept phases restored; landings during the lag work */

/* samples per ms over [t_end - span, t_end] of one deck's series in the ring (P / OK: deck d, or the other deck) */
static int series_rate(struct fol *f, const long *P, const unsigned char *OK, long t_end, long span, long min_span, double slack_ms, double *r)
{
    long t0 = 0, p0 = 0, t1 = 0, p1 = 0;
    int have = 0;
    for (unsigned k = f->n > FS_RING ? f->n - FS_RING : 0; k < f->n; k++) {
        unsigned i = k % FS_RING;
        if (f->t[i] > t_end || f->t[i] < t_end - span) continue;
        if (!OK[i]) { f->why = "paused, loop or SLIP in the window"; return 0; }
        if (have && (P[i] < p1 || P[i] - p1 > 88200)) { f->why = "a jump in the 300 ms window"; return 0; }   /* a jump inside the span */
        if (!have) { t0 = f->t[i]; p0 = P[i]; have = 1; }
        t1 = f->t[i]; p1 = P[i];
    }
    if (!have || t1 - t0 < min_span || p1 <= p0) { f->why = min_span >= 200 ? "under 200 ms of samples" : "too few samples"; return 0; }
    *r = (double)(p1 - p0) / (double)(t1 - t0);
    if (*r < 20.0 || *r > 120.0) { f->why = "rate out of range"; return 0; }                /* x0.45 .. x2.7 of 44.1 per ms */
    /* d38b review: every step near the mean (a jog nudge or a Sync bend is not steady play): within
     * 3 % plus 1.5 ms of play (the clock counts whole ms, so a 20 ms step alone wobbles about 5 %) */
    long lt = -1, lp = 0;
    int odd = 0, osg = 0;                                  /* d39c: a second outlier step only as the first one's catch-up (opposite sign: a late
                                                            * audio block holds one step and the next catches up); review: not two nudges */
    for (unsigned k = f->n > FS_RING ? f->n - FS_RING : 0; k < f->n; k++) {
        unsigned i = k % FS_RING;
        if (f->t[i] > t_end || f->t[i] < t_end - span) continue;
        if (lt >= 0 && f->t[i] - lt >= 10) {
            double want = *r * (double)(f->t[i] - lt), got = (double)(P[i] - lp);
            double slack = 0.03 * want + slack_ms * *r;
            if (got < want - slack || got > want + slack) {
                int sg = got < want ? -1 : 1;
                if (++odd > 2 || (odd == 2 && sg == osg)) { f->why = "uneven steps (over 3 %)"; return 0; }
                osg = sg;
            }
        }
        lt = f->t[i]; lp = P[i];
    }
    return 1;
}
static int fs_rate(struct fol *f, long t_end, long span, double *r) { return series_rate(f, f->p, f->play, t_end, span, 200, 1.5, r); }
/* a series' rate over [t0, t1]. d39b: least squares (two ends alone: up to 1-1.5 % off on a busy core). d39c: the median
 * of the slopes between samples at least 100 ms apart (a late audio block shifts one or two samples by up to about 10 ms:
 * least squares over 200 ms moved by 3 % and more with that in the bench; the median does not). 0 = done */
static int ls_rate(struct fol *f, const long *P, long t0, long t1, double *r)
{
    long tt[FS_RING], pp[FS_RING];
    int m = 0;
    for (unsigned k = f->n > FS_RING ? f->n - FS_RING : 0; k < f->n; k++) {
        unsigned j = k % FS_RING;
        if (f->t[j] < t0 || f->t[j] > t1) continue;
        tt[m] = f->t[j]; pp[m] = P[j]; m++;
    }
    if (m < 5) return -1;
    double v[FS_RING * FS_RING / 2];
    int nv = 0;
    for (int a = 0; a < m; a++)
        for (int b = a + 1; b < m; b++)
            if (tt[b] - tt[a] >= 100 && nv < (int)(sizeof v / sizeof *v)) v[nv++] = (double)(pp[b] - pp[a]) / (double)(tt[b] - tt[a]);
    if (nv < 3) return -1;
    for (int a = 1; a < nv; a++) { double x = v[a]; int b = a - 1; while (b >= 0 && v[b] > x) { v[b + 1] = v[b]; b--; } v[b + 1] = x; }   /* insertion sort */
    *r = nv & 1 ? v[nv / 2] : 0.5 * (v[nv / 2 - 1] + v[nv / 2]);
    return 0;
}

/* d39b: a deck's beat at a position, from its grid (as grid_delta reads it), with the beat's length in
 * samples; no grid: from the BPM. 0 = done. */
static int beat_at(void *pl, long pos, double *beat, double *len)
{
    uint32_t bp = (uint32_t)(uintptr_t)CALL(fn_pl_ptr, A_PL_BEATPOS)(pl), has = 0, off = 0, b = 0, e = 0;
    if (bp && !rrp_peek_word(bp, &has) && has && !rrp_peek_word(bp + BP_OFFSET, &off)
        && !rrp_peek_word(bp + BP_BEATS, &b) && !rrp_peek_word(bp + BP_BEATS + 4, &e) && b && e > b && (e - b) % 8 == 0
        && (e - b) / 8 >= 2 && (e - b) / 8 < 200000) {
        long cnt = (long)((e - b) / 8), lo = 0, hi = cnt - 1;
        double cur = (double)pos / 44.1 - (double)(int32_t)off;
        uint32_t ms = 0, m2 = 0;
        while (lo < hi) {                                  /* last beat at or before the position (or the first) */
            long mid = (lo + hi + 1) / 2;
            if (rrp_peek_word(b + 8 * mid + BEAT_MS, &ms)) return -1;
            if ((double)(int32_t)ms <= cur) lo = mid; else hi = mid - 1;
        }
        if (lo > cnt - 2) lo = cnt - 2;                    /* past the last beat: the last beat's length */
        if (rrp_peek_word(b + 8 * lo + BEAT_MS, &ms) || rrp_peek_word(b + 8 * (lo + 1) + BEAT_MS, &m2)) return -1;
        double w = (double)(int32_t)m2 - (double)(int32_t)ms;
        if (w < 100.0 || w > 3000.0) return -1;            /* 20-600 BPM */
        *beat = (double)lo + (cur - (double)(int32_t)ms) / w;
        *len = w * 44.1;
        return 0;
    }
    long q = CALL(fn_pl_long, A_PL_QBPM)(pl) & 0xffff;
    if (q < 2000 || q > 99900) return -1;
    *len = 264600000.0 / (double)q;
    *beat = (double)pos / *len;
    return 0;
}
static double frac1(double x) { double i = (double)(long)x; if (i > x) i -= 1.0; return x - i; }   /* x - floor(x) */

/* d39: the 0.3 s gap (d38c run 1). A press soon after the previous run ended (its landing or correction
 * still inside the 300 ms window) has no clean window of its own. The previous run's rate is still good a
 * moment later, if the deck kept playing at it. The span: back from the press over every sample since the
 * last jump or stall (the run's own steady play after its landing counts too), at least 100 ms; every step
 * within 3 % + 1.5 ms of play, the mean within 1 % + 0.5 ms of play, over the whole span and over the part
 * since the run ended (50 ms at least) (d39 review: 1 % + 1.5 ms over 40 ms let a 4.75 % tempo move
 * through; now about 1.8 % at 60 ms, 1.5 % at 100 ms). 1 = use r_end. */
static int fs_keep(struct fol *f, long t_press)
{
    if (!f->t_end || t_press - f->t_end > 600 || t_press <= f->t_end) return 0;
    double r = f->r_end;
    unsigned lo = f->n > FS_RING ? f->n - FS_RING : 0, k = f->n;
    long t1 = -1, p1 = 0, t0 = -1, p0 = 0, nt = -1, np = 0;
    while (k > lo) {                                       /* newest sample before the press, backwards */
        unsigned i = --k % FS_RING;
        if (f->t[i] >= t_press) continue;
        if (!f->play[i]) break;
        if (nt >= 0) {
            long dp = np - f->p[i], dt = nt - f->t[i];
            if (dp < 0 || dp > 88200 || (dt >= 10 && (double)dp < 0.5 * r * (double)dt)) break;   /* a jump or a stall */
        } else { t1 = f->t[i]; p1 = f->p[i]; }
        t0 = f->t[i]; p0 = f->p[i]; nt = t0; np = p0;
    }
    if (t1 < 0 || t1 - t0 < 100) return 0;
    long lt = -1, lp = 0;
    int odd = 0;
    for (unsigned q = lo; q < f->n; q++) {
        unsigned i = q % FS_RING;
        if (f->t[i] < t0 || f->t[i] > t1) continue;
        if (lt >= 0 && f->t[i] - lt >= 10) {
            double want = r * (double)(f->t[i] - lt), got = (double)(f->p[i] - lp);
            double slack = 0.03 * want + 1.5 * r;
            if ((got < want - slack || got > want + slack) && ++odd > 1) return 0;
        }
        lt = f->t[i]; lp = f->p[i];
    }
    double want = r * (double)(t1 - t0), got = (double)(p1 - p0), tol = 0.01 * want + 0.5 * r;
    if (got < want - tol || got > want + tol) return 0;
    /* and the part since the run ended alone (a tempo move after the run would be diluted by the run's own
     * samples before it): at least 50 ms, the same tolerance (about 1.8 % at 60 ms, 1.5 % at 100 ms) */
    long e0 = -1, q0 = 0;
    for (unsigned q = lo; q < f->n; q++) { unsigned i = q % FS_RING; if (f->t[i] >= f->t_end && f->t[i] >= t0 && f->t[i] <= t1) { e0 = f->t[i]; q0 = f->p[i]; break; } }
    if (e0 < 0 || t1 - e0 < 50) return 0;
    want = r * (double)(t1 - e0); got = (double)(p1 - q0); tol = 0.01 * want + 0.5 * r;
    return got >= want - tol && got <= want + tol;
}

static void run_end(int d, struct fol *f, const char *why, long lag2, int corrected)
{
    char sz[64] = "";
    for (int i = 0, o = 0; i < f->nsz && o < (int)sizeof sz - 12; i++) o += snprintf(sz + o, sizeof sz - o, "%s%+.1f", i ? " " : "", f->sizes[i] / 44100.0);
    if (corrected) g_far_corr++; else g_far_corr_skip++;
    g_far_runs++;
    if (far_log_ok()) {
        if (corrected)
            rrm_log("JUMP_FAR_T deck %d: %d press(es), %d landing(s) (s: %s), rate %.2f (x%.3f), stall %d ms, lag %+ld samples (%+.1f ms); "
                    "corrected; %+ld samples (%+.1f ms) 300 ms later%s%s", d + 1, f->presses, f->landings, sz,
                    f->r, f->r / 44.1, f->stall_ms, f->lag, f->lag / 44.1, lag2, lag2 / 44.1, f->refs, f->by2 ? f->rlog : "");
        else
            rrm_log("JUMP_FAR_T deck %d: %d press(es), %d landing(s) (s: %s), rate %.2f (x%.3f), stall %d ms, lag %+ld samples (%+.1f ms); not corrected (%s)%s%s",
                    d + 1, f->presses, f->landings, sz, f->r, f->r / 44.1, f->stall_ms, f->lag, f->lag / 44.1, why, f->refs, f->rest && !f->byl && f->lag ? f->rlog : "");
    }
    int had_line = f->line_ok;
    /* d39c: the phase to the other deck is good after a run corrected against it (its 300 ms figure within 10 ms) or
     * one under 5 ms with the other deck as the reference all through: keep it. A run that had a landing and ended
     * otherwise left the deck off: the next run within 8 s restores the kept phase (deck 2 playing on since). */
    /* review: "under 5 ms" only when that figure was the other deck's (not the line's, by a tiebreak) */
    int good = f->d2 && ((corrected && f->by2 && lag2 > -441 && lag2 < 441) || (!corrected && !f->byl && f->lag > -221 && f->lag < 221 && !strcmp(why, "lag under 5 ms")));
    if (good) { f->kphi = f->phi0; f->kr2 = f->r2a; f->kt = f->last_t; f->k_ok = 1; f->missed = 0; f->kml = 0; f->kml_ok = 1; }
    else if (corrected || (f->landings && strcmp(why, "lag under 5 ms"))) {
        if (corrected) f->k_ok = 0;
        else {                                             /* a miss: what it left (its own lag figure) adds up; unknown: no restore */
            f->missed = 1;
            if (f->mlag_ok && f->kml_ok) f->kml += f->mlag; else f->kml_ok = 0;
        }
    }
    f->run = 0; f->presses = f->landings = f->nk = f->stall_ms = f->nsz = f->landed_beats = 0; f->lag = 0;
    f->d2 = 0; f->line_ok = 0; f->stall_sum = 0; f->refs[0] = 0; f->why2 = NULL; f->by2 = 0; f->rest = 0; f->rest_b = 0; f->unm = 0; f->rlog[0] = 0;
    f->byl = 0; f->mlag_ok = 0; f->mlag = 0;
    f->t_end = had_line ? f->last_t : 0; f->r_end = f->r;  /* d39: callers that drop the line clear t_end; d39b review: a run on the
                                                            * other deck alone leaves no rate of its own to keep */
}

/* d39b: the other deck as the phase reference. At the press: the last ring sample before it, both decks
 * playing there (this deck's own last step at 0.8-1.25x the other's tempo: not held in a stall; one 20 ms step
 * wobbles 5 % or more with the ms clock and a busy core, so this is no tempo check: that comes after the landing), the other deck steady over the 300 ms before; phi0 = beat(d) - beat(other) there. A page 4
 * jump moves deck d by whole beats, so after the landing the fraction of beat(d) - beat(other) should be phi0's
 * again (plus the drift of two slightly different tempos); what is missing is the stall (d39 run 1: the presses
 * with no clean 300 ms of their own). NULL = taken. */
static const char *d2_ref(int d, struct fol *f, long t_press, double r_line, double *len1)
{
    void *pe2, *pl2 = far_player(1 - d, &pe2), *pe1, *pl1 = far_player(d, &pe1);
    if (!pl1 || !pl2 || pe1 != pe2) return "no engine player";
    long ta = -1, pa = 0, qa = 0, tb = -1, pb = 0;
    int ok = 0;
    for (unsigned k = f->n > FS_RING ? f->n - FS_RING : 0; k < f->n; k++) {
        unsigned j = k % FS_RING;
        if (f->t[j] < t_press && f->t[j] > ta) { tb = ta; pb = pa; ta = f->t[j]; pa = f->p[j]; qa = f->p2[j]; ok = f->ok2[j] && f->play[j]; }
    }
    if (ta < 0) return "no sample before the press";
    if (!ok) return "not playing at the press";
    double r2 = 0;
    /* steady, no jump: d39c: each step within 3 % + 10 ms, as the watch (deck 2's own figures are not a line: a late audio
     * block on the unit is no jump; bench with the unit's kind of noise: 1.5 ms refused a third of the runs) */
    if (!series_rate(f, f->p2, f->ok2, t_press - 1, 300, 200, 10.0, &r2)) return f->why;
    ls_rate(f, f->p2, t_press - 301, t_press - 1, &r2);    /* its rate: least squares (re-review) */
    double b1, l1, b2, l2;
    if (beat_at(pl1, pa, &b1, &l1) || beat_at(pl2, qa, &b2, &l2)) return "no beat grid or BPM";
    if (tb >= 0 && ta - tb >= 10) {                      /* deck d's own last step: playing, not held in a stall */
        double r1 = (double)(pa - pb) / (double)(ta - tb), want = r2 / l2 * l1;
        if (r1 < 0.8 * want || r1 > 1.25 * want) return "this deck held or far off the other's tempo (stall, jog or tempo)";
    }
    /* d39c: before the press only a coarse check (4 %; this deck's own 300 ms rate, when it has one): a Sync bend just
     * before the press puts that rate 2 % off while the tempos are the same (bench F32). The real check comes after the
     * landing, on a median rate (2 %) */
    if (r_line > 0) { double q = r_line / (r2 / l2 * l1); if (q < 0.96 || q > 1.04) return "the decks not at the same tempo before the press (over 4 %)"; }
    f->phi0 = b1 - b2; f->br2 = r2 / l2; f->r2a = r2; f->t_a = ta; f->q_a = qa;
    f->rest = 0; f->rest_b = 0;
    /* d39c: a run within 8 s of the last good phase, after runs that left the deck off by a lag they measured, with both
     * decks playing on since (the other deck without a jump or stop, watched every step; this deck without a foreign
     * jump): that phase, not the one at this press, when the phase moved by what the missed runs measured they left (within
     * 25 ms + 3 ms a second since (a 0.3 % tempo gap, plus 25 ms of noise); review: a bigger tempo gap, or a jog on this deck,
     * moves it by something else, and that stands; a miss with no measured lag: no restore).
     * Whole beats from the missed runs' figure. */
    if (f->k_ok && f->missed && f->kml_ok && t_press - f->kt <= 8000) {
        double x = frac1(f->kphi - f->phi0), mb = (double)f->kml / l1, tol = (25.0 + 3.0 * (double)(t_press - f->kt) / 1000.0) * 44.1 / l1;
        x = x < 0.5 ? x : x - 1.0;
        double w = mb - x; long kw = (long)(w + (w < 0 ? -0.5 : 0.5));
        x += (double)kw;                                   /* the whole beats the misses' figure says */
        double e = x - mb; if (e < 0) e = -e;
        double ms = x * l1 / 44.1;
        if (e <= tol && ms > -10.0 && ms < 600.0) { f->rest_b = x; f->phi0 += x; f->rest = 1; }
        else f->k_ok = 0;
    }
    *len1 = l1; f->len1b = l1;
    return NULL;
}

/* the other deck must play on for the whole run (a hot cue, CUE, a pause, a loop or its own jump makes phi0 stale).
 * d39c: sample to sample, as a jump or a stop shows (d39b compared it with a line extrapolated from 300 ms: on the unit
 * that line drifted off within a run 5 times while deck 2 played on): each step within 3 % plus 10 ms of its rate.
 * NULL = still a reference. */
static volatile unsigned g_far_d2drop, g_far_lineoff;   /* other deck dropped mid-run; line refused (its rate not the deck's) */
static const char *d2_step(struct fol *f, unsigned i, double r2)
{
    if (!f->ok2[i]) return "the other deck stopped, looped or SLIP";
    if (f->n < 2) return NULL;
    unsigned j = (i + FS_RING - 1) % FS_RING;
    long dt = f->t[i] - f->t[j];
    if (!f->ok2[j] || dt <= 0) return NULL;              /* review: a long gap (dropped samples) too: 3 % of it + 10 ms */
    double want = r2 * (double)dt, dev = (double)(f->p2[i] - f->p2[j]) - want;
    if (dev < 0) dev = -dev;
    return dev > 0.03 * want + 441.0 ? "the other deck jumped" : NULL;
}
static const char *d2_watch(struct fol *f, unsigned i)
{
    const char *w = d2_step(f, i, f->r2a);
    if (w) { g_far_d2drop++; return !f->ok2[i] ? "the other deck stopped, looped or SLIP during the run" : "the other deck jumped during the run"; }
    return NULL;
}

/* The lag in beats from L, the fraction of a beat deck d is behind its phase to the other deck (0..1). The fraction
 * is sure; the whole beats are not. With no other figure a stall only makes a deck late: L, or L - 1 above 0.75. With
 * the line's or the hold figure (rb, in beats): the choice of L - 1, L, L + 1 nearest it.
 * landed_beats (the beats of the page 4 presses the landings were matched to: 64 or 128 each) gives absolute, whose
 * fraction is L's and whose whole beats are those the presses add up to. Quick landings with no line of their own
 * (line_ok 0, 2 or more landings) can hide more stalls than L - 1 .. L + 1 covers (bench replay of d39b run 1, 227
 * presses, Sync on: one beat off), so absolute is taken then, but only when the hold or line figure confirms it within
 * a quarter beat. The match window is 0.5 s (22,050 samples), more than one beat above 120 BPM (20,672 samples at 128
 * BPM), so a landing matched to the wrong press would move the deck a whole beat; without a figure to confirm it,
 * absolute is not used. */
static double lag_beats(double L, double absolute, int have_ref, double rb, int line_ok, int landings)
{
    double c = L < 0.75 ? L : L - 1.0;
    if (!have_ref) return c;
    double best = 9.0;
    for (int k = -1; k <= 1; k++) { double x = L + k, e = x - rb < 0 ? rb - x : x - rb; if (e < best) { best = e; c = x; } }
    if (!line_ok && landings > 1) { double e = absolute - rb; if (e < 0) e = -e; if (e <= 0.25) c = absolute; }
    return c;
}

/* d39b: deck d's lag in samples against the other deck at ring sample i. br1 = deck d's beats per ms measured
 * after the landing: it gates (both within 1.5 %) and takes the drift since phi0 out. NULL = done. */
static const char *d2_lag1(int d, struct fol *f, unsigned i, double r1, double ref, int have_ref, long *lag)
{
    void *pe2, *pl2 = far_player(1 - d, &pe2), *pe1, *pl1 = far_player(d, &pe1);
    if (!pl1 || !pl2 || pe1 != pe2) return "no engine player";
    if (!f->ok2[i]) return "the other deck stopped, looped or SLIP during the run";   /* d39c: its steps are watched every step */
    double b1, l1, b2, l2;
    if (beat_at(pl1, f->p[i], &b1, &l1) || beat_at(pl2, f->p2[i], &b2, &l2)) return "no beat grid or BPM";
    double br1 = r1 / l1, q = br1 / f->br2;
    /* d39c: 3 %, on this deck's median rate over 200+ ms after the landing (d39b: least squares and 1.5 %; on the unit
     * that refused 3 runs that were at one tempo) */
    if (q < 0.97 || q > 1.03) return "the decks are not at the same tempo after the landing (over 3 %)";
    /* behind by L (+ whole) beats, or ahead by 1 - L. d39c: no drift term: the run keeps deck d's phase to the other deck
     * as it was at the press. With Sync the tempos are the same; without, a deck up to 3 % off the other's tempo is held
     * to that phase for the run (up to 3 % of the run's time, about 40 ms in 1.3 s; under 0.5 % by ear: 6 ms). d39b took
     * the drift out from 1 to 1.5 %, from a rate measured after the landing; on the unit that was noise, and a drift term
     * from the median rate still walked off in the bench under load (busy core) */
    double c = lag_beats(frac1(f->phi0 - (b1 - b2)), f->phi0 + f->landed_beats - (b1 - b2), have_ref, ref / l1, f->line_ok, f->landings);
    *lag = (long)(c * l1 + (c < 0 ? -0.5 : 0.5));
    return NULL;
}
/* the median over the last 3 ring samples (review 14: one sample could straddle an audio block) */
static const char *d2_lag(int d, struct fol *f, double r1, double ref, int have_ref, long *lag)
{
    long v[3];
    if (f->n < 3) return "too few samples";
    for (int k = 0; k < 3; k++) {
        const char *w = d2_lag1(d, f, (f->n - 1 - (unsigned)k) % FS_RING, r1, ref, have_ref, &v[k]);
        if (w) return w;
    }
    long a = v[0], b = v[1], c = v[2];
    *lag = a > b ? (b > c ? b : a > c ? c : a) : (a > c ? a : b > c ? c : b);
    return NULL;
}

/* one 20 ms step of deck d's follower */
static void fol_step(int d, void *pe, void *pl)
{
    struct fol *f = &g_fol[d];
    void *pe2 = NULL;
    /* d39b review: the other channel identity-checked too. d39c: before the clock: its memory reads go through a pipe
     * (one lock for all our threads) and inside the timed window they dropped samples (d39b run 1: presses "not
     * followed (under 200 ms of samples)" while both decks played) */
    int other = far_player(1 - d, &pe2) && pe2 == pe;
    long now = rrm_now_ms();                               /* the clock right at the position read (review N1) */
    long p = CALL(fn_pe_ch, A_PE_GETPOS)(pe, d);
    long p2 = other ? CALL(fn_pe_ch, A_PE_GETPOS)(pe, 1 - d) : 0;   /* d39b: the other deck at the same moment */
    if (rrm_now_ms() - now > 1) { g_far_drop++; return; }  /* preempted in between: drop this sample */
    int play = CALL(fn_pe_ch, A_PE_ISPLAY)(pe, d) & 0xff;
    int loop = CALL(fn_pe_ch, A_PE_ISLOOP)(pe, d) & 0xff, slip = CALL(fn_pe_ch, A_PE_ISSLIPON)(pe, d) & 0xff;
    int play2 = 0, loop2 = 0, slip2 = 0;
    if (other) {
        play2 = CALL(fn_pe_ch, A_PE_ISPLAY)(pe, 1 - d) & 0xff;
        loop2 = CALL(fn_pe_ch, A_PE_ISLOOP)(pe, 1 - d) & 0xff; slip2 = CALL(fn_pe_ch, A_PE_ISSLIPON)(pe, 1 - d) & 0xff;
    }
    unsigned i = f->n % FS_RING;
    f->t[i] = now; f->p[i] = p; f->play[i] = play && !loop && !slip;
    f->p2[i] = p2; f->ok2[i] = play2 && !loop2 && !slip2; f->n++;
    if (f->k_ok && (now - f->kt > 8000 || d2_step(f, i, f->kr2))) f->k_ok = 0;   /* d39c: the kept phase: the other deck on, no jump */
    long len = CALL(fn_pl_long, A_PL_TOTLEN)(pl);
    unsigned np = g_np[d];
    __sync_synchronize();
    for (; f->seen != np; f->seen++) {                     /* new presses */
        if (np - f->seen > FS_NP) { f->seen = np - FS_NP; }
        struct fpress *e = &g_press[d][f->seen % FS_NP];
        if (!f->run) {                                    /* the run's line: anchored fresh at this press */
            double r = 0, len1 = 0;
            int kept = 0, line_ok = 0, no_line = !f->anchored;
            const char *why = NULL;
            f->why = "";
            if (no_line) why = "no steady play before the press: paused, loop, SLIP or just started";
            else if (fs_rate(f, e->t - 1, 300, &r)) line_ok = 1;            /* samples strictly before the press (review N2) */
            else {
                why = f->why;
                if (fs_keep(f, e->t)) { r = f->r_end; kept = 1; line_ok = 1; g_far_kept++; }
            }
            const char *why2 = d2_ref(d, f, e->t, line_ok ? r : 0.0, &len1);
            if (!line_ok && why2) {
                f->anchored = 0; f->t_end = 0; f->missed = 1; f->kml_ok = 0;   /* d39c: its landing not followed: the deck may be left off, by an unknown lag (no restore) */
                if (far_log_ok()) {
                    if (no_line)
                        rrm_log("JUMP_FAR_T deck %d %+d: not followed (%s; the other deck: %s)", d + 1, e->n, why, why2);
                    else
                        rrm_log("JUMP_FAR_T deck %d %+d: not followed (play not steady just before the press: jog, Sync bend or tempo move; %s; the other deck: %s)", d + 1, e->n, why, why2);
                }
                g_far_corr_skip++; g_far_runs++;
                continue;
            }
            if (!line_ok) r = f->br2 * len1;              /* d39b: no rate of its own: the other deck's tempo (checked at the lag) */
            if (kept && far_log_ok()) rrm_log("JUMP_FAR_T deck %d %+d: %ld ms after the last run: its rate kept (%.2f)", d + 1, e->n, e->t - f->t_end, r);
            if (!line_ok && far_log_ok()) rrm_log("JUMP_FAR_T deck %d %+d: followed against the other deck (its own play: %s)", d + 1, e->n, why);
            f->rlog[0] = 0;
            if (!why2 && f->rest) {                       /* d39c: said on the run's own line when used (no extra line: the 12 a second limit) */
                snprintf(f->rlog, sizeof f->rlog, "; phase kept from %.1f s before (a run since left the deck off): %+.1f ms of it",
                         (double)(e->t - f->kt) / 1000.0, f->rest_b * len1 / 44.1);
            }
            f->t_end = 0;
            long ta = -1, pa = 0;                         /* the last ring sample before the press */
            for (unsigned k = f->n > FS_RING ? f->n - FS_RING : 0; k < f->n; k++) {
                unsigned j = k % FS_RING;
                if (f->t[j] < e->t && f->t[j] > ta) { ta = f->t[j]; pa = f->p[j]; }
            }
            f->r = r; f->t_ref = ta; f->p_ref = pa; f->D = 0; f->t_anchor = ta;
            f->run = 1; f->t_first = e->t; f->anchored = 1; f->len = len;
            f->line_ok = line_ok; f->d2 = why2 == NULL; f->why2 = why2; f->stall_sum = 0; f->refs[0] = 0;
        }
        if (f->run == 2) { f->run = 1; f->stall_sum = 0; }    /* a press during the check after a correction (its stall is fixed) */
        f->presses++; f->t_lastpress = e->t; f->nk = 0;
        /* a press may wait in the engine up to one beat (stock): its beat from the grid size, + 200 ms */
        long w = e->n ? (long)((double)(e->delta < 0 ? -e->delta : e->delta) / (double)(e->n < 0 ? -e->n : e->n) / f->r) + 200 : 800;
        f->wait_ms = w < 800 ? 800 : w > 2000 ? 2000 : w;
    }
    if (!play || loop || slip || (f->anchored && len != f->len)) {
        if (f->run) run_end(d, f, !play ? "not playing" : loop ? "loop" : slip ? "slip" : "track changed", 0, 0);
        f->anchored = 0; f->t_end = 0; f->k_ok = 0;
        goto done;
    }
    if (f->run && g_j[d].bank3 != 4) { run_end(d, f, "left page 4", 0, 0); f->anchored = 0; f->t_end = 0; f->k_ok = 0; goto done; }
    if (f->run && now - f->t_lastpress > 3000 && f->run != 2) { run_end(d, f, "no steady play within 3 s of the press", 0, 0); f->anchored = 0; f->t_end = 0; goto done; }
    if (!f->anchored) {                                   /* anchor on 200+ ms of steady play */
        double r;
        if (fs_rate(f, now, 300, &r)) { f->anchored = 1; f->r = r; f->t_ref = now; f->p_ref = p; f->D = 0; f->t_anchor = now; f->len = len; }
        goto done;
    }
    if (f->run && f->d2) { const char *w = d2_watch(f, i); if (w) { f->d2 = 0; f->why2 = w; } }   /* review 1: every step */
    long exp = f->p_ref + (long)(f->r * (double)(now - f->t_ref)) + f->D;
    long dev = p - exp;
    if (dev > 88200 || dev < -88200) {                    /* a jump off the line */
        if (!f->run && g_np[d] != f->seen) goto done;     /* d39b: its press is handed over this moment: the next step takes both */
        if (!f->run) { f->anchored = 0; f->t_end = 0; f->k_ok = 0; goto done; }   /* not from page 4 (hot cue, pads 1-3, needle): not ours */
        /* the open run's press whose grid size fits (within 0.5 s), or two of them: a waiting jump can land
         * and the next press land at once inside one 20 ms sample (bench replay of d38 run 1) */
        long best = dev, bestdiff = 22050;
        int found = 0, nl = 1, beats = 0;
        unsigned k0 = f->seen > FS_NP ? f->seen - FS_NP : 0;
        for (unsigned k = k0; k < f->seen; k++) {
            struct fpress *e = &g_press[d][k % FS_NP];
            if (e->t < f->t_first || !e->delta) continue;
            long diff = dev - e->delta;
            if (diff < 0) diff = -diff;
            if (diff < bestdiff) { bestdiff = diff; best = e->delta; found = 1; nl = 1; beats = e->n; }
            for (unsigned k2 = k + 1; k2 < f->seen; k2++) {
                struct fpress *e2 = &g_press[d][k2 % FS_NP];
                if (e2->t < f->t_first || !e2->delta) continue;
                long d2 = dev - e->delta - e2->delta;
                if (d2 < 0) d2 = -d2;
                if (d2 < bestdiff) { bestdiff = d2; best = e->delta + e2->delta; found = 1; nl = 2; beats = e->n + e2->n; }
            }
        }
        if (!found) {
            /* d39c: with the other deck as the reference, a jump of whole 64-beat steps (within 2 beats) in a run with
             * presses not yet landed is page 4's (d39b run 1: 14 quick presses, a landing matched no press and 5 stalls
             * stayed); the other deck's beat fraction needs no size. The line, which does, is dropped for this run. A
             * jump of another size, or with no other deck: a hot cue, CUE, a load: not ours. */
            struct fpress *e = &g_press[d][(f->seen - 1) % FS_NP];
            double bl = e->n ? (double)e->delta / (double)e->n : 0.0, k = 0, fr = 1;
            if (bl < 0) bl = -bl;
            long km = 0;
            if (bl > 0) { k = (double)dev / (64.0 * bl); km = (long)(k + (k < 0 ? -0.5 : 0.5)); fr = (k - (double)km) * 64.0; if (fr < 0) fr = -fr; }
            int fit = 0;                                   /* review: 64 x km is the sum of the newest 1-4 presses not yet landed (sign included) */
            int pend = f->presses - f->landings;
            if (km != 0 && fr <= 2.0) {
                long sum = 0;
                for (unsigned k2 = f->seen, c2 = 0; k2 > 0 && (int)c2 < pend && c2 < 4; c2++) {
                    struct fpress *e2 = &g_press[d][--k2 % FS_NP];
                    if (e2->t < f->t_first) break;
                    sum += e2->n;
                    if (64 * km == sum) { fit = (int)c2 + 1; break; }
                }
            }
            if (!f->d2 || f->presses <= f->landings || !fit) {
                run_end(d, f, "a jump not made on page 4", 0, 0);
                f->anchored = 0; f->t_end = 0; f->k_ok = 0;
                goto done;
            }
            best = dev; nl = fit; beats = 64 * km; f->line_ok = 0; f->unm = 1; g_far_unm++;
        }
        f->D += best; f->landed_beats += beats;
        if (f->nsz < 4) f->sizes[f->nsz++] = best;
        f->landings += nl; f->t_land = now; f->p_land = p; f->nk = 0; f->stall_ms = -1;
        goto done;
    }
    if (f->run == 2) {                                    /* the check 300 ms after a correction */
        if (now - f->t_corr >= 300) {
            long l2 = -dev;
            const char *src = f->by2 ? "; the 300 ms figure from the line" : f->line_ok ? NULL : "; the 300 ms figure from the rough line";
            if (f->d2 && f->by2) { long q = 0; if (!d2_lag(d, f, f->r1c, 0, 1, &q)) { l2 = q; src = NULL; } }   /* against the other deck when that was the reference */
            if (src) strncat(f->refs, src, sizeof f->refs - strlen(f->refs) - 1);
            run_end(d, f, "", l2, 1);
        }
        goto done;
    }
    if (f->run == 1) {
        double step = (double)(p - f->last_p) / (double)(now - f->last_t > 0 ? now - f->last_t : 1);
        if (f->landings && f->stall_ms < 0 && p - f->p_land > (long)(0.3 * f->r * 20)) {
            long tm = now - (long)((double)(p - f->p_land) / f->r + 0.5);
            f->stall_ms = (int)(tm > f->t_land ? tm - f->t_land : 0);
            f->stall_sum += f->stall_ms;
        }
        if (step < 0.8 * f->r || step > 1.25 * f->r) { f->nk = 0; goto done; }
        if (f->nk == 0) { f->t_s0 = now; f->p_s0 = p; }   /* d39c: this steady stretch starts at this sample (d39b: the last one, which a stall may
                                                            * still hold part of: the median rate came out 2 % low, bench F31) */
        f->lagk[f->nk++ % 3] = -dev;
        if (f->nk < 3) goto done;
        int pending = f->t_lastpress > f->t_land && now - f->t_lastpress < f->wait_ms;   /* a press still to land (one beat + 200 ms) */
        if (pending) goto done;
        if (!f->landings) { if (now - f->t_lastpress >= 1500) run_end(d, f, "no landing seen in 1.5 s", 0, 0); goto done; }
        /* d39b: with the other deck as the reference, 200 ms of steady play after the landing give deck d's own
         * tempo for the gate and the drift (review 3: a Sync bend or tempo move after the press is seen) */
        if (now - f->t_s0 < 200) goto done;              /* re-review: the line's rate is checked against it too */
        if (f->stall_ms < 0) f->stall_ms = 0;
        double r1 = f->r;
        int r1_ok = !ls_rate(f, f->p, f->t_s0, now, &r1);  /* least squares over the steady samples since */
        if (!f->line_ok) f->r = r1;                       /* review 7: the logged rate is measured, not the other deck's */
        long lag_line = (f->lagk[0] + f->lagk[1] + f->lagk[2]) / 3, lag_hold = (long)(r1 * (double)f->stall_sum), lag_d2 = 0;
        /* re-review: the line only when its rate is the deck's after the landing (within 1 %): a tempo move or bend
         * before the press puts its rate off, and that is false lag (3 % over 1.5 s: about 45 ms) */
        /* d39c: 2.5 % (d39b's 1 % refused 15 of 70 runs on the unit's noisy positions; the line and the other deck agreed
         * within about 6 ms all the same) */
        int line_good = f->line_ok && (!r1_ok || (r1 / f->r > 0.975 && r1 / f->r < 1.025));
        int lineoff = f->line_ok && !line_good;
        if (lineoff) { g_far_lineoff++; f->line_ok = 0; }   /* counted; such a run leaves no kept rate (review nit) */
        long rs = 0;                                       /* d39c: a restored phase adds its offset to what the line and hold see */
        if (f->rest) { double bb, ll; void *pe1, *pl1 = far_player(d, &pe1); if (pl1 && !beat_at(pl1, p, &bb, &ll)) rs = (long)(f->rest_b * ll); }
        /* d39c: the hold figure misses the part of each stall before the sample that saw the landing (up to one 20 ms step:
         * about 10 ms a landing); with many quick landings their stalls pass a beat, and the whole-beat choice needs it */
        long hold_adj = lag_hold + (f->stall_sum > 0 ? (long)(r1 * 10.0 * (double)f->landings) : 0);
        const char *why2 = f->d2 ? d2_lag(d, f, r1, (line_good ? (double)lag_line : (double)hold_adj) + (double)rs, line_good || f->stall_sum > 0, &lag_d2) : f->why2;
        /* review 1: both figures there and apart: something is off. d39c: over 25 ms apart (the unit: within 6.5 ms in d39b
         * run 1), the one whose rate this deck plays at after the landing (by 0.5 % more): the line when the decks are not at
         * one tempo (the other deck's phase would pull the deck), the other deck when the line's rate was bent before the
         * press (a Sync bend); neither: no correction */
        long gap = lag_d2 - rs - lag_line;
        int disagree = 0, use_line = 0;
        if (!why2 && line_good && (gap > 1102 || gap < -1102)) {
            double r2s = f->br2 * f->len1b, ed = r1 / r2s - 1.0, el = r1 / f->r - 1.0;
            if (ed < 0) ed = -ed;
            if (el < 0) el = -el;
            if (el + 0.005 < ed) use_line = 1;
            else if (!(ed + 0.005 < el)) {                 /* one tempo: the one nearer the stalls seen (the hold figure), else none */
                long hd = lag_d2 - rs - hold_adj, hl = lag_line - hold_adj;
                if (hd < 0) hd = -hd;
                if (hl < 0) hl = -hl;
                if (f->stall_sum > 0 && hl + 441 < hd) use_line = 1; else if (!(f->stall_sum > 0 && hd + 441 < hl)) disagree = 1;
            }
        }
        int byline = why2 || use_line;
        f->byl = byline;
        /* the lag a miss leaves, for a later restore: only a measured one (the other deck's, or the line's); the hold figure
         * alone misses a bend or tempo move after the landing (bench F33 first draft: 106 ms against 63 left) */
        f->mlag = !byline ? lag_d2 - rs : lag_line;
        { long hd = f->mlag - hold_adj; if (hd < 0) hd = -hd;   /* review: the hold figure agrees (a jog during the run makes them differ) */
          f->mlag_ok = (!byline || line_good) && f->stall_sum > 0 && hd <= 2205; }
        { char o2[96];
          if (why2) snprintf(o2, sizeof o2, "no (%s)", why2); else snprintf(o2, sizeof o2, "%+.1f ms", lag_d2 / 44.1);
          snprintf(f->refs, sizeof f->refs, "; by %s; the other deck %s, line %s%+.1f ms, hold (+10 ms a landing) %+.1f ms",
                   disagree ? "none (the other deck and the line over 25 ms apart)" : !byline ? "the other deck" : use_line ? "the line (this deck not at the other's tempo)" : "the line",
                   o2, lineoff ? "(its rate not the deck's) " : !line_good ? "(no rate) " : "", lag_line / 44.1, hold_adj / 44.1); }
        if (why2 && !line_good) {
            f->lag = 0;
            run_end(d, f, lineoff ? "no reference: the line's rate is not the deck's after the landing, and the other deck no good"
                                     : "no reference: no rate of its own and the other deck no good", 0, 0);
            goto done;
        }
        f->lag = byline ? lag_line : lag_d2;
        if (disagree) { f->mlag_ok = 0; run_end(d, f, "the other deck and the line disagree", 0, 0); goto done; }
        long a = f->lag < 0 ? -f->lag : f->lag;
        /* the cap grows with the landings: one stall each, at most 500 ms in all (bench replay: 3 quick landings
         * stacked 200-215 ms). Against the other deck 400 ms a landing (d39b; d39 run 1 had 160.3 and 163.6 ms over
         * the old 160); the line keeps 160 ms (review 4: the line's guard against a wrong rate) */
        /* d39c: against the other deck, 400 ms a landing up to 600 ms a run (d39b run 1: 4 landings 447 ms); more only when
         * the line or the hold figure confirms the whole beats (within a quarter beat; 14 quick presses: 10 landings, 740 ms
         * in the bench replay, 5 stalls left on the unit), at most 1.5 s */
        long cap = (byline ? 7056L : 17640L) * f->landings;
        if (cap > (byline ? 22050L : 66150L)) cap = byline ? 22050L : 66150L;
        if (!byline && f->rest) cap += rs < 0 ? -rs : rs;  /* d39c: a restored phase brings the missed run's lag with it (bench F33) */
        int big = !byline && a - (rs < 0 ? -rs : rs) > 26460;
        if (big) { long cf = (line_good ? lag_line : hold_adj) + rs, e2 = lag_d2 - cf; if (e2 < 0) e2 = -e2; if (f->stall_sum <= 0 && !line_good) e2 = 1L << 30; big = (double)e2 > 0.25 * (double)f->len1b; }
        const char *why = a < 221 ? "lag under 5 ms" : a > cap ? (byline ? "lag over 160 ms a landing (not a stall)" : "lag over 400 ms a landing (not a stall)")
                        : big ? "lag over 600 ms and the line and the stalls do not confirm its whole beats"
                        : !g_phase_on ? "jump_phase = off" : NULL;
        if (why) { if (big || !g_phase_on) f->mlag_ok = 0; run_end(d, f, why, 0, 0); goto done; }
        /* d39b: the position read again right before the move (the lag work above can take a while on a busy
         * core; p + lag would lose that time: bench replay, about 1 ms a correction) */
        long pnow = CALL(fn_pe_ch, A_PE_GETPOS)(pe, d);
        /* d39c: a landing in the meantime (a press thought landed still waited: d39b run 1, 237.0 s, a +280 ms fix
         * refused) does not end the run: nothing moved, the next step sees the landing and the lag is worked out again */
        if (pnow - p > 4410 || pnow < p) { g_far_relag++; f->nk = 0; f->mlag_ok = 0; goto done; }
        f->by2 = !byline; f->r1c = r1;
        if (!byline) g_far_d2++;
        if (!byline && f->rest) g_far_rest++;            /* review: counted when the kept phase was used */
        CALL(fn_pl_setpos, A_PL_SETPOS)(pl, pnow + f->lag, 0);
        f->run = 2; f->t_corr = now;
        goto done;
    }
    /* steady, no run: the line follows the deck (tempo fader, Sync, jog) at every step; a run takes
     * its own line at its first press (d38b review: a 2 s old line put tempo moves into the lag) */
    f->t_ref = now; f->p_ref = p; f->D = 0; f->t_anchor = now; f->len = len;
done:
    f->last_t = now; f->last_p = p;
}

static int fs_active(void)
{
    int any = 0;
    for (int d = 0; d < 2; d++) any |= g_j[d].bank3 == 4 || g_fol[d].run || g_np[d] != g_fol[d].seen;
    return any;
}

static void fs_step(void)
{
    for (int d = 0; d < 2; d++) {
        if (g_j[d].bank3 != 4 && !g_fol[d].run && g_np[d] == g_fol[d].seen) { g_fol[d].anchored = 0; g_fol[d].t_end = 0; g_fol[d].k_ok = 0; continue; }
        void *pe, *pl = far_player(d, &pe);
        if (pl) fol_step(d, pe, pl);
    }
}

#ifndef RRM_JUMP_BENCH
static void *fs_thread(void *arg)
{
    (void)arg;
    rrm_thread_tag("JUMP", "rrm-jumpfs");
    for (;;) {
        int any = fs_active();
        usleep(any ? 20 * 1000 : 100 * 1000);
        if (any) fs_step();
    }
    return NULL;
}
#endif

/* key thread: page 4 pad press through the stock path. 1 = jumped */
static int far_stock(int d, int n)
{
    void *pe, *pl = far_player(d, &pe);
    const char *no = NULL;
    long pos = 0, after = 0, len = 0, delta = 0, t = rrm_now_ms();
    int play = 0, loop = 0, slip = 0, q = 0, grid = 0, r = 0;
    if (!pl) no = "engine player check failed";
    else {
        pos = CALL(fn_pe_ch, A_PE_GETPOS)(pe, d);
        play = CALL(fn_pe_ch, A_PE_ISPLAY)(pe, d) & 0xff;
        loop = CALL(fn_pe_ch, A_PE_ISLOOP)(pe, d) & 0xff;
        slip = CALL(fn_pe_ch, A_PE_ISSLIPON)(pe, d) & 0xff;
        len = CALL(fn_pl_long, A_PL_TOTLEN)(pl);
        if (len <= 0) no = "no track";
        else if (!(no = bj_busy((uint32_t)(uintptr_t)pl, &q))) {
            r = jf_bj_thunk(pl, n) & 0xff;
            after = CALL(fn_pe_ch, A_PE_GETPOS)(pe, d);
            if (!r) no = "the engine refused (past the track's start or end, or no BPM)";
        }
    }
    if (no) {
        g_far_refused++;
        if (far_log_ok()) rrm_log("JUMP_FAR deck %d %+d beats: not jumped (%s); position %ld of %ld; play %d loop %d slip %d",
                                  d + 1, n, no, pos, len, play, loop, slip);
        return 0;
    }
    g_far_jumps++;
    int immediate = after - pos > 88200 || pos - after > 88200;
    if (grid_delta(pl, pos, n, &delta, &grid)) delta = immediate ? after - pos : 0;
    unsigned k = g_np[d];                                  /* hand it to the follower before the log line (d39b: the follower */
    struct fpress *e = &g_press[d][k % FS_NP];             /* could see a landing at once before its press and drop it) */
    e->n = n; e->t = t; e->delta = delta;
    __sync_synchronize();
    g_np[d] = k + 1;
    if (far_log_ok())
        rrm_log("JUMP_FAR deck %d %+d beats: %ld -> %ld (%s, %+.3f s), play %d loop %d slip %d (stock path)", d + 1, n, pos, after,
                immediate ? "at once" : "waits for the engine", (after - pos) / 44100.0, play, loop, slip);
    return 1;
}

/* key thread: page 4 pad press. 1 = jumped */
static int far_jump(int d, int n)
{
    void *pe, *pl = far_player(d, &pe);
    const char *no = NULL;
    long pos = 0, delta = 0, target = 0, len = 0, after = 0;
    int grid = 0, play = 0, loop = 0, slip = 0;
    if (!pl) no = "engine player check failed";
    else {
        pos = CALL(fn_pe_ch, A_PE_GETPOS)(pe, d);
        play = CALL(fn_pe_ch, A_PE_ISPLAY)(pe, d) & 0xff;
        loop = CALL(fn_pe_ch, A_PE_ISLOOP)(pe, d) & 0xff;
        slip = CALL(fn_pe_ch, A_PE_ISSLIPON)(pe, d) & 0xff;
        len = CALL(fn_pl_long, A_PL_TOTLEN)(pl);
        if (len <= 0) no = "no track";
        else if (!(no = grid_delta(pl, pos, n, &delta, &grid))) {
            target = pos + delta;
            if (target < 0) no = "past the track's start";
            else if (target > len - 1) no = "past the track's end";
        }
    }
    if (no) {
        g_far_refused++;
        if (g_far_refused <= 30) rrm_log("JUMP_FAR deck %d %+d beats: not jumped (%s)", d + 1, n, no);
        return 0;
    }
    CALL(fn_pl_setpos, A_PL_SETPOS)(pl, target, 0);
    after = CALL(fn_pe_ch, A_PE_GETPOS)(pe, d);
    g_far_jumps++;
    if (g_far_jumps <= 30 || g_far_jumps % 50 == 0)
        rrm_log("JUMP_FAR deck %d %+d beats: %ld -> %ld (%+.3f s, %s), now %ld; play %d loop %d slip %d", d + 1, n, pos, target,
                delta / 44100.0, grid ? "grid" : "BPM", after, play, loop, slip);
    if (g_far_jumps <= 30) { g_fc.d = d; g_fc.beats = n; g_fc.target = target; g_fc.at_ms = rrm_now_ms(); g_fc.pending = 1; }
    return 1;
}

/* poll thread: the position about 0.5 s after a page 4 jump (read only) */
static void far_followup(void)
{
    if (!g_fc.pending) return;
    long el = rrm_now_ms() - g_fc.at_ms;
    if (el < 450) return;
    g_fc.pending = 0;
    void *pe, *pl = far_player(g_fc.d, &pe);
    if (!pl) return;
    long p = CALL(fn_pe_ch, A_PE_GETPOS)(pe, g_fc.d);
    int play = CALL(fn_pe_ch, A_PE_ISPLAY)(pe, g_fc.d) & 0xff, loop = CALL(fn_pe_ch, A_PE_ISLOOP)(pe, g_fc.d) & 0xff;
    rrm_log("JUMP_FAR deck %d %+d after %ld ms: position %ld = target %+ld samples (%+.0f ms; %ld ms of play at x1 = %ld); play %d loop %d",
            g_fc.d + 1, g_fc.beats, el, p, p - g_fc.target, (p - g_fc.target) / 44.1, el, (long)(el * 44.1), play, loop);
}

/* key thread (KeyManager::onKey, before stock): 1 = kept from the player */
static int jump_key(unsigned id, unsigned ch, unsigned op, const uint8_t *b)
{
    (void)b;
    if (ch != 1 && ch != 2) return 0;
    int d = (int)ch - 1;
    struct jd *k = &g_j[d];
    if (id == RRP_KEY_SHIFT) { rrp_shift_track(g_shift, ch, op); return 0; }
    if (id >= RRP_KEY_PAD1 && id <= RRP_KEY_PAD4) {
        int p = (int)(id - RRP_KEY_PAD1), take = 0;
        uint32_t inn = 0, dj = 0;
        if (op == RRP_OP_DOWN && !g_shift[ch]) resume(d);
        int bank = k->bank3;                               /* read once: a load seen by the poll thread can leave() meanwhile */
        if (op == RRP_OP_DOWN && bank) {
            int page;
            const char *no = NULL;
            if (sct_busy(d, id)) no = "stems controls on this deck";
            else if (g_shift[ch]) no = "SHIFT + pad: passed to the player";
            else if (!(no = deck_mode(d, &inn, &page)) && !engine_ok(d, inn, &dj)) no = "engine check failed";
            if (no) leave(d, no); else take = 1;
        }
        if (!rrp_press(&k->own[p], op, take)) return 0;
        if (op == RRP_OP_DOWN) {
            if (bank == 4) { int n = STEP[1][p]; char t[12]; jump_text(t, sizeof t, n); if (g_far == 1 ? far_stock(d, n) : far_jump(d, n)) rrm_menu_readout_text(t); }
            else do_jump(d, dj, STEP[0][p]);
        }
        return 1;
    }
    if (id == RRP_KEY_BEATJUMP) {
        if (k->own_key && op != RRP_OP_DOWN) {             /* the hold / release of the press we kept */
            if (op == RRP_OP_UP || op == RRP_OP_CANCEL) k->own_key = 0;
            return 1;
        }
        if (op != RRP_OP_DOWN) { resume(d); return 0; }    /* the player has had the press by now */
        if (sct_busy(d, id)) { leave(d, "stems controls on this deck"); k->ret = k->back != 0; return 0; }
        int bank = k->bank3;                               /* read once, as for the pads */
        if (bank == 4) { leave(d, "BEAT JUMP: the player goes to page 1"); return 0; }
        if (bank == 3 && !g_far) { leave(d, "BEAT JUMP: the player goes to page 1 (no page 4)"); return 0; }
        if (bank == 3) {                               /* page 3 -> page 4: kept as well */
            if (g_shift[ch]) { leave(d, "SHIFT + BEAT JUMP: passed to the player"); return 0; }
            k->own_key = 1;
            k->bank3 = 4;
            g_pages4++;
            rrm_menu_readout_text("PAGE 4");
            rrm_log("JUMP deck %d page 4 on: pads -64 / +64 / -128 / +128 (BEAT JUMP kept)", d + 1);
            return 1;
        }
        if (g_shift[ch]) return 0;
        uint32_t inn;
        int page = 0;
        if (deck_mode(d, &inn, &page)) { k->ret = k->back != 0; return 0; }    /* another mode: the player's press */
        k->ret = k->back = 0;                              /* in beat jump mode: this press turns the page */
        if (page != 1) return 0;                           /* page 1: the player's press */
        k->own_key = 1;
        k->bank3 = 3;
        g_pages++;
        rrm_menu_readout_text("PAGE 3");
        rrm_log("JUMP deck %d page 3 on: pads -16 / +16 / -32 / +32 (BEAT JUMP kept; the player stays on page 2)", d + 1);
        return 1;
    }
    if (op != RRP_OP_DOWN) return 0;
    if (id == RRP_KEY_HOTCUE || id == RRP_KEY_BEATLOOP || id == RRP_KEY_SLIPLOOP) {
        k->ret = 0;
        int bank = k->bank3;
        if (bank) { if (g_remember) k->back = bank; leave(d, "another pad mode"); }
    } else if (id == RRP_KEY_LOAD) { k->ret = k->back = 0; leave(d, "LOAD"); }
    return 0;
}

/* LED thread: BEAT JUMP blinks evenly on page 3; on page 4 it flashes twice in every second, 120 ms at 0
 * and at 240 ms (drawn refresh by refresh, as the stems heartbeat is) */
typedef void (*fn_uiled)(void *player, void *ls);
static void jump_led(void *player, void *ls)
{
    if (*(volatile uint32_t *)player != UIP_VTBL) return;
    unsigned ch = *((volatile uint8_t *)player + UIP_CH);
    if (ch != 1 && ch != 2) return;
    int b = g_j[ch - 1].bank3;
    if (b == 3) sct_led(ls, LED_BEATJUMP, ch, 2, 500, 0);
    else if (b == 4) { long t = rrm_now_ms() % 1000; sct_led(ls, LED_BEATJUMP, ch, t < 120 || (t >= 240 && t < 360), 0, 0); }
}
static void h_led(void *player, void *ls)
{
    CALL(fn_uiled, UIP_ORIG_LED)(player, ls);
    if (player && ls) jump_led(player, ls);
}
static int g_led;                                          /* 0 not yet, 1 chained, 2 own patch, -1 none */
static void led_install(void)
{
    static int tries;
    if (g_led) return;
    if (sct_led_chain(jump_led) == 0) { g_led = 1; rrm_log("JUMP page LEDs: through the stems module's LED hook"); return; }
    if (*(volatile uint32_t *)(uintptr_t)UIP_SLOT_LED == UIP_ORIG_LED) {     /* no stems hook (every init has run) */
        rrm_patch p = { UIP_SLOT_LED, UIP_ORIG_LED, (void *)h_led, "ui::Player::checkLedStat (jump)" };
        g_led = rrm_patch_all(&p, 1) == 0 ? 2 : -1;
        rrm_log(g_led == 2 ? "JUMP page LEDs: ui::Player::checkLedStat hooked" : "JUMP page LEDs refused: the LED slot could not be patched");
        return;
    }
    if (++tries >= 40) { g_led = -1; rrm_log("JUMP page LEDs refused: the LED slot holds 0x%x (not stock, not the stems hook)", *(volatile uint32_t *)(uintptr_t)UIP_SLOT_LED); }
}

static void jump_poll(void)
{
    static long last;
    static unsigned said;
    static uint32_t seen_id[2]; static int seen_kind[2], seen_state[2], seen[2];
    for (int d = 0; d < 2; d++) {                              /* any load, also through the browser: stock pages again */
        uint32_t id = 0; int kind = 0; uint32_t st = 0;
        if (rrp_deck_rec(d, &st, &kind, &id)) continue;
        if (!seen[d]) { seen[d] = 1; seen_id[d] = id; seen_kind[d] = kind; seen_state[d] = (int)st; continue; }
        if (id == seen_id[d] && kind == seen_kind[d] && (int)st == seen_state[d]) continue;
        seen_id[d] = id; seen_kind[d] = kind; seen_state[d] = (int)st;
        g_j[d].ret = g_j[d].back = 0;
        if (g_j[d].bank3) leave(d, "track load");
    }
    if (g_on) { led_install(); far_followup(); }
    long now = rrm_now_ms();
    if (!g_on || now - last < 600000) return;              /* a summary every 10 minutes, only when used */
    last = now;
    if (g_pages + g_pages4 + g_jumps + g_far_jumps + g_far_refused == said) return;
    said = g_pages + g_pages4 + g_jumps + g_far_jumps + g_far_refused;
    rrm_log("JUMP_STAT page 3 entered %u times, page 4 %u times, %u jumps, %u not jumped, %u refused (engine check); page 4 %u jumped, %u not; "
            "%u followed runs: %u corrected (%u against the other deck), %u not, %u on the last run's rate, other deck dropped mid-run %u times, line's rate off after the landing %u times; "
            "%u samples dropped (preempted), %u landings counted by size alone, %u kept phases restored, %u landings during the lag work; %u far lines dropped (rate limit)",
            g_pages, g_pages4, g_jumps, g_nojump, g_refused, g_far_jumps, g_far_refused, g_far_runs, g_far_corr, g_far_d2, g_far_corr_skip, g_far_kept, g_far_d2drop, g_far_lineoff,
            g_far_drop, g_far_unm, g_far_rest, g_far_relag, g_flog_drop);
}

#ifdef RRM_JUMP_BENCH
/* Drive the actual sampler and module poll from the timing harness. */
__attribute__((visibility("default"))) void rrm_jump_bench_step(int poll)
{
    if (poll) jump_poll();
    else if (g_far && fs_active()) fs_step();
}
#endif

static int jump_init(void)
{
    const uint32_t *w = (const uint32_t *)(uintptr_t)A_DJ_BEATJUMP;
    if (w[0] != DJBJ_W0 || w[1] != DJBJ_W1) {
        rrm_log("JUMP refused: DjEngineIF::playBeatJump not stock (0x%x 0x%x) -- no page 3", w[0], w[1]);
        return -1;
    }
    if (!rrm_dj()) { rrm_log("JUMP refused: no DjEngineIF -- no page 3"); return -1; }
    if (rrm_onkey_install() != 0) { rrm_log("JUMP refused: KeyManager::onKey not stock -- no page 3"); return -1; }
    g_far = far_check() ? 2 : 0;
    if (g_far && stock_path_check()) g_far = 1;
    g_phase_on = rrm_cfg_on("jump_phase", 1);
    g_remember = rrm_cfg_on("jump_remember", 1);
#ifndef RRM_JUMP_BENCH
    if (g_far) {
        pthread_t th;
        pthread_attr_t at;
        pthread_attr_init(&at);
        pthread_attr_setstacksize(&at, 64 * 1024);
        if (pthread_create(&th, &at, fs_thread, NULL) != 0) rrm_log("JUMP sampler thread failed (no JUMP_FAR_T lines, no phase correction)");
        else pthread_detach(th);
        pthread_attr_destroy(&at);
    }
#endif
    rrm_onkey_subscribe(jump_key);
    g_on = 1;
    rrm_log("JUMP ready: beat jump page 3 (-16 / +16 / -32 / +32) and page 4 (-64 / +64 / -128 / +128, %s) after page 2 on the BEAT JUMP button; readout %s; jump_phase %s; jump_remember %s",
            g_far == 1 ? "stock path" : g_far == 2 ? "direct jump" : "off", rrm_menu_readout_ok() ? "on the MODS menu plane" : "off (menu not running)", g_phase_on ? "on" : "off",
            g_remember ? "on" : "off");
    return 0;
}

const rrm_module rrm_mod_jump = { "jump", 0, jump_init, jump_poll, 0 };
