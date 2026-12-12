/* stemmix.h -- XDJ-RR Mods: the stems mix in getStreamAt (build d30 step 4).
 *
 * Step 10: two ways to mix, `stems_mix` (smx_mode):
 *   - diff (default): out = stock − Σ (1 − g[r]) · stem[r] / 32768 / headroom, the player's own mix
 *     minus the muted stems; only the muted stems are read (and cached).
 *   - sum (test setting, the step 4-9 mix, described below): out = the sum of the audible stems.
 * In both, the stems part of a steady call is kept per reader and reused: a call whose frames
 * overlap the last one copies the overlap and reads only the new frames (JuceALSA reads a playing
 * deck in 25-frame windows that slide by ~1 frame; a paused deck asks for the same 13 frames
 * again). Same samples as the full path (bench M23-M25).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * smx_process runs on the audio thread, after the stock getStreamAt has filled `out`
 * (Float2, n frames at 44.1 kHz, track position pos):
 *   - every stem audible (and no fade running): `out` is left untouched (bit-exact stock, no
 *     cache read);
 *   - any stem muted: `out` fades (SMX_FADE frames) to the sum of the audible stems read from the
 *     page cache at stems frame pos − shift, × 1 / headroom (the bank's full mix = source ×
 *     headroom, so the sum is back at the stock level);
 *   - a page not ready (or pos before the stems start, or past their end): the stock block, and
 *     the next mixed block fades in from stock again. Never silence.
 * No locks, no allocation, no system calls, no logging on the audio thread.
 */
#ifndef RRM_STEMMIX_H
#define RRM_STEMMIX_H
#include <stdint.h>

#define SMX_ALL    7u          /* bit 0 vocal, 1 drums, 2 harmonics (the stembank role numbers) */
#define SMX_FADE   256u        /* frames per fade (≈ 5.8 ms of track time) */
#define SMX_MAXN   1024u       /* longer calls play stock (the unit's are 25 / 64 frames) */
#define SMX_SLOTS  4           /* readers per deck with their own fade state (step 8: the playing threads) */

/* worker, before stc_attach: the deck's shift (RR pos − stems frame, predicted) and the bank's
 * headroom. The deck plays stock until smx_confirm (step 5: the timing check). */
void smx_attach(int d, int32_t shift, float headroom);
/* worker: the timing check confirmed the shift (measured): stems may be heard from now on */
void smx_confirm(int d, int32_t shift);
int  smx_confirmed(int d);
/* audible stems (bit r = role r heard), from the poll thread (controls; a load resets to SMX_ALL) */
void smx_audible(int d, unsigned mask);
unsigned smx_get_audible(int d);
/* the stems frame for track position pos (-1: before the stems start) */
int64_t smx_frame(int d, uint32_t pos);

/* audio thread: 1 = `out` was replaced (or faded), 0 = left as stock. smx_process_at: reader j
 * (0..SMX_SLOTS-1) keeps its own fade (step 8); smx_process = reader 0. A miss after stems were
 * heard fades to stock from the last stems sample over SMX_FADE frames (no hard cut, step 8). */
int smx_process(int d, uint32_t pos, float *out, uint32_t n);
/* step 10: the mix (SMX_DIFF default, SMX_SUM the old path); a change starts every reader at stock */
#define SMX_SUM  0
#define SMX_DIFF 1
void smx_mode(int mode);
int  smx_get_mode(void);
/* step 10: the stem roles the mix reads while every stem keeps its present setting (bit r):
 * sum = the audible ones, diff = the muted ones. The worker caches these. */
unsigned smx_roles_needed(int d);
/* bench: 0 = never reuse the last block (the full path, for the comparison checks) */
void smx_test_reuse(int on);
int smx_process_at(int d, int j, uint32_t pos, float *out, uint32_t n);

struct smx_stats {
    uint32_t mixed;            /* calls that changed the output */
    uint32_t notready;         /* calls that needed stems but played stock (page not there) */
    uint32_t frames;           /* frames changed */
    uint32_t waiting;          /* calls with a stem muted that played stock: timing not confirmed yet */
    uint32_t reused;           /* step 10: frames copied from the reader's last block (not read again) */
};
void smx_get_stats(int d, struct smx_stats *s);              /* all readers */
void smx_get_slot_stats(int d, int j, struct smx_stats *s);  /* reader j */
void smx_clear_stats(int d);

#endif
