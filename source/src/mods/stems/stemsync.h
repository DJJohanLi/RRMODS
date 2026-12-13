/* stemsync.h -- XDJ-RR Mods: the stems timing check (build d30 step 5).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * The shift (RR position − stems frame) is predicted at load from the file kind (stemsrc.c). No
 * muted stem is heard until this check confirms it on the audio:
 *   - audio thread (ssy_feed, getStreamAt, before the mix): SSY_CAP frames of the stock output
 *     (left channel) are copied on the track's own timeline (overlapping time-stretch reads land
 *     on the same frames); a jump restarts the capture.
 *   - worker (ssy_work): the full-mix role around pos − predicted shift (± SSY_RANGE) is read
 *     from the page cache and correlated with the capture (normalized; coarse on 8× averaged
 *     frames, then exact around the best coarse lag and around the runner-up). Confirmed = corr
 *     ≥ SSY_MIN and the runner-up (more than 2 coarse lags away) at least SSY_MARGIN lower, both
 *     at full rate. Then smx_confirm(measured shift) and the full-mix role is dropped from the
 *     cache. On real stems banks (tools/stems/sync_check.c, 1 capture per s over whole tracks):
 *     96 % of captures confirm on real music, 72 % on the looped RRTEST, none ever wrong.
 *   - a quiet or ambiguous capture (silence, a held tone) is retried a moment later, without
 *     limit; SSY_MAXMISS loud captures that do not match = the deck stays stock (fail closed) and
 *     tries again after SSY_BACKOFF_MS (step 12; before: until the next load). A no-match whose
 *     search window the track's start or end cut is retried like a quiet one (step 12: the
 *     capture at 0:00.0 of an MP3 never matched).
 * Audio-thread code: no locks, allocation, system calls or logging.
 */
#ifndef RRM_STEMSYNC_H
#define RRM_STEMSYNC_H
#include <stdint.h>

#define SSY_CAP      8192      /* frames captured (186 ms) */
#define SSY_RANGE    4096      /* ± frames searched around the predicted shift */
#define SSY_DEC      8         /* coarse step */
#define SSY_MIN      0.90f     /* normalized correlation needed */
#define SSY_MARGIN   0.05f     /* the best peak over the runner-up (more than 2 coarse lags away), both at full rate */
#define SSY_MAXMISS  3
#define SSY_RETRY_MS 500       /* after a quiet / ambiguous capture */
#define SSY_BACKOFF_MS 5000    /* step 12: after SSY_MAXMISS misses, the next round */

/* worker: at each load (after smx_attach / stc_attach): start checking deck d (frames = the
 * bank's length) */
void ssy_arm(int d, int32_t predicted, uint32_t frames);
/* worker: stop deck d (track change / unload) */
void ssy_stop(int d);
/* worker: check a finished capture of either deck. 1 = did work */
int  ssy_work(void);

/* audio thread: the stock output of one getStreamAt call (Float2, n frames at track pos) */
void ssy_feed(int d, uint32_t pos, const float *out, uint32_t n);

/* the plain correlation (worker; bench).
 *   x: capture, n frames (mono float), on RR positions start .. start + n − 1
 *   y: full-mix (mono float) on stems frames ylo .. ylo + yn − 1
 * Every placement o = 0 .. yn − n (x[0] at stems frame ylo + o) is tried.
 * Returns SSY_OK (res: best o, corr), SSY_QUIET (x or y nearly silent), SSY_AMBIG (a second peak
 * too close to the best) or SSY_NOMATCH (best corr below SSY_MIN). */
enum { SSY_OK = 0, SSY_QUIET, SSY_AMBIG, SSY_NOMATCH };
struct ssy_res { int32_t o; float corr, second; };
int  ssy_correlate(const float *x, uint32_t n, const float *y, uint32_t yn, struct ssy_res *res);

struct ssy_stats {
    uint32_t captures, quiet, ambig, miss;
    int confirmed, refused;
    int32_t shift; float corr;
    long ms;                   /* from ssy_arm to the confirmation */
};
void ssy_get_stats(int d, struct ssy_stats *s);

#endif
