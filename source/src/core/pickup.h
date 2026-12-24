/* pickup.h -- XDJ-RR Mods: a borrowed knob does nothing until it has been in its centre once.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * PARAMETER (AUX knob) and FX EQ (mic EQ knobs) use knobs that rest anywhere while nothing is
 * plugged in there. Taken as they stand they change every effect unasked: fully left the stock Dub
 * Echo is hardly heard, fully right it piles up far over the music (issue #2). So the value stays at
 * the centre, where nothing is changed, until the knob itself has been there. What the engine says
 * at the start is not used: on a unit it said AUX 1.000 at three starts. Only a move shows where
 * the knob is.
 *
 *   turned while it belongs to the mic or the aux input   back to the centre value, pick up again
 *   turned unseen (SHIFT + AUX = brake time)              the value stays, the knob takes it over
 *                                                         when it comes by there again
 *
 * rrm_pickup_turn from the thread that brings the knob's events, rrm_pickup_lost from any thread;
 * val and live may be read anywhere.
 */
#ifndef RRM_PICKUP_H
#define RRM_PICKUP_H

#define RRM_PICKUP_ZONE 0.02f                   /* +-2 % of travel: the centre zone of both modules */

typedef struct {
    volatile float val;                         /* what the effects get, 0..1 */
    volatile int live;                          /* 1 = the knob has val */
    volatile int away;                          /* 1 = turned unseen since the last event */
    float last; int known;                      /* where the knob was seen last */
} rrm_pickup;
#define RRM_PICKUP_INIT { 0.5f, 0, 0, 0.5f, 0 }

static inline int rrm_pickup_near(float a, float b) { float d = a - b; return d > -RRM_PICKUP_ZONE && d < RRM_PICKUP_ZONE; }

/* The knob moved to v. ours: it drives the effects now, not the mic or the aux input. A fast turn
 * can jump over the place from one event to the next: that counts too. */
static inline void rrm_pickup_turn(rrm_pickup *p, float v, int ours)
{
    if (!(v >= 0.0f && v <= 1.0f)) return;      /* also NaN */
    if (p->away) { p->away = 0; p->live = 0; p->known = 0; }
    if (!ours) {
        if (!rrm_pickup_near(v, p->val)) { p->live = 0; p->val = 0.5f; }
    } else if (p->live || rrm_pickup_near(v, p->val) ||
               (p->known && (rrm_pickup_near(p->last, p->val) || (p->last < p->val) != (v < p->val)))) {
        p->live = 1; p->val = v;
    }
    p->last = v; p->known = 1;
}

/* The knob was turned and its events went elsewhere. */
static inline void rrm_pickup_lost(rrm_pickup *p) { p->away = 1; }

#endif
