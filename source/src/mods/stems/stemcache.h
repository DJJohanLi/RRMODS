/* stemcache.h -- XDJ-RR Mods: the stems page cache (build d30 step 3).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Per deck and role, a window of STC_SLOTS decoded pages around the play position. Page p lives
 * in slot p % STC_SLOTS (direct-mapped), so the audio side finds a page without a search.
 * Step 7: the window follows the play direction (reverse play fills behind first), and the
 * stem roles also keep STC_CUE_PAGES pages at each cue the player has buffered (the CUE point and
 * hot cues 1-8, stc_set_cues), so a jump there finds its stems ready. A read that misses the
 * window looks in those cue slots (a short scan).
 *
 * Threads:
 *   - worker (stems.c, low priority): stc_attach / stc_detach / stc_work: all file I/O, FLAC
 *     decoding, the per-page PCM SHA-256 check and allocation.
 *   - audio thread (step 4, getStreamAt): stc_read and stc_hint only. No locks, no allocation, no
 *     file I/O: a sequence counter per slot; a page that is being replaced reads as "not ready".
 */
#ifndef RRM_STEMCACHE_H
#define RRM_STEMCACHE_H
#include <stdint.h>
#include "stembank.h"

/* step 8: 20 pages (6 behind, 13 ahead: −4.5 s … +9.7 s; 10 MB per deck, 4 roles), so beat jumps
 * and loop moves land on pages already there. STC_SLOTS = STC_BEHIND + STC_AHEAD + 1. A bench can
 * build a smaller window with -D (tests/stemcache_test.c uses 4 / 7). */
#ifndef STC_BEHIND
#define STC_BEHIND  6
#endif
#ifndef STC_AHEAD
#define STC_AHEAD   13
#endif
#define STC_SLOTS   ((unsigned)(STC_BEHIND + STC_AHEAD + 1))
#define STC_CUES    10        /* cue 0 = the CUE point, 1-8 = hot cues A-H, 9 = the slip playhead while slipping (step 8) */
#define STC_CUE_PAGES 2       /* pages kept from each cue on (stem roles only: 3 × 18 × 128 KB per deck) */
#define STC_NOCUE   0xffffffffu

/* worker: start caching deck d from bank b (found and checked by stm_bank_find; b stays owned by
 * the caller and must stay valid until stc_detach). 0 = ok; -1 = memory or a role file did not
 * open (why says which; the deck stays stock). */
int  stc_attach(int d, const struct stm_bank *b, char *why, size_t wn);
/* worker: stop deck d (track change / unload): pages read as "not ready" from here on; logs the
 * deck's page summary once. */
void stc_detach(int d, const char *reason);
/* worker: fill at most one page (both decks, nearest the play position first).
 * 1 = a page was filled or failed, 0 = nothing to do. */
int  stc_work(void);

/* audio thread (or any): the stems frame being played on deck d (frame = 44.1 kHz stems timeline) */
void stc_hint(int d, uint32_t frame);
/* audio thread (step 8): the play reads' hint, filtered: a read far from the stream the hint is
 * on moves it only after a jump (the near reads stop) or when the far reads play on (n = frames) */
void stc_hint_play(int d, uint32_t frame, uint32_t n);
/* audio thread: copy n frames (s16 stereo) of role r from stems frame f. 0 = all there; -1 = any
 * frame not ready, outside the track, or the deck is not live (the caller plays stock). */
int  stc_read(int d, int r, uint32_t f, uint32_t n, int16_t *out);
/* the deck is attached and no page has failed its check */
int  stc_live(int d);
/* worker: the cue positions on the stems timeline (frame; STC_NOCUE = none), cue 0 = CUE point,
 * 1-8 = hot cues. Pages for them are read after the play page and the next two ahead. */
void stc_set_cues(int d, const uint32_t frame[STC_CUES]);
/* which roles to keep cached (bit r = role r; default all four). The full-mix role is only needed
 * by the correlator (step 5). Step 10: a role that leaves the mask has its slots cleared and its
 * PCM memory given back by the worker (one STEMS_CACHE line); diff mode keeps only the muted stems. */
void stc_roles(int d, unsigned mask);
/* step 9: roles filled first over the whole window and the cues (bit r = role r; 0 = none): the
 * worker sets the audible stems while a stem is muted, as those are the pages the mix reads */
void stc_prio(int d, unsigned mask);
/* step 9, worker: deck d has no stems track (after stc_detach): its PCM memory goes back to the
 * system (madvise; the mapping stays). 1 = given back now. A later stc_attach uses it again. */
int  stc_release(int d);
/* the PCM memory one deck uses while a stems track is loaded (bytes) */
size_t stc_mem_bytes(void);

/* counters for the log and the bench */
struct stc_stats {
    uint32_t pages, fails, evicted;      /* pages decoded / read OK, pages that failed, pages replaced */
    uint32_t cue_pages, jumps, reverse;  /* pages read for cues; play position jumps (> 1 page); reverse page steps */
    uint32_t max_ms, sum_ms;              /* per page (one role) */
    long first_ms, window_ms;             /* from attach: first play page in all roles; full window */
    uint32_t dropped;                     /* step 10: roles taken out of the cache (memory given back) */
};
void stc_get_stats(int d, struct stc_stats *s);

#endif
