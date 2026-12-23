/* host_pickup_test.c -- XDJ-RR Mods: host test of src/core/pickup.h (a borrowed knob waits for its centre).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 */
#include "host.h"
#include "../src/core/pickup.h"

static rrm_pickup P;
static void fresh(void) { static const rrm_pickup z = RRM_PICKUP_INIT; P = z; }
static int is(float v, int live) { return fabsf(P.val - v) < 1e-6f && P.live == live; }

int main(void)
{
    fresh(); rrm_pickup_turn(&P, 0.0f, 1); rrm_pickup_turn(&P, 0.01f, 1); rrm_pickup_turn(&P, 0.3f, 1);
    CHECK(is(0.5f, 0), "K1 a knob resting left, then moved on the left side: nothing changes");
    rrm_pickup_turn(&P, 0.49f, 1); rrm_pickup_turn(&P, 0.2f, 1);
    CHECK(is(0.2f, 1), "K2 been in the centre: it counts");
    fresh(); rrm_pickup_turn(&P, 0.1f, 1); rrm_pickup_turn(&P, 0.9f, 1);
    CHECK(is(0.9f, 1), "K3 a fast turn over the centre, no event inside it: counts too");
    fresh(); rrm_pickup_turn(&P, 0.9f, 1);
    CHECK(is(0.5f, 0), "K4 the first event ever is no turn over the centre");
    fresh(); rrm_pickup_turn(&P, 0.51f, 0); rrm_pickup_turn(&P, 0.6f, 1);
    CHECK(is(0.6f, 1), "K5 left in the centre by the mic: the next turn counts at once");

    fresh(); rrm_pickup_turn(&P, 0.5f, 1); rrm_pickup_turn(&P, 0.8f, 1); rrm_pickup_turn(&P, 0.81f, 0); rrm_pickup_turn(&P, 0.79f, 1);
    CHECK(is(0.79f, 1), "K6 not really moved while it was the mic's: still counts");
    rrm_pickup_turn(&P, 0.3f, 0); rrm_pickup_turn(&P, 0.31f, 1);
    CHECK(is(0.5f, 0), "K7 turned while it was the mic's: centre value, pick up again");

    fresh(); rrm_pickup_turn(&P, 0.5f, 1); rrm_pickup_turn(&P, 0.8f, 1); rrm_pickup_lost(&P);
    rrm_pickup_turn(&P, 0.0f, 1); rrm_pickup_turn(&P, 0.4f, 1);
    CHECK(is(0.8f, 0), "K8 turned unseen: the value stays, no jump");
    rrm_pickup_turn(&P, 0.9f, 1);
    CHECK(is(0.9f, 1), "K9 the knob comes by the old place: it has the value again");
    fresh(); rrm_pickup_turn(&P, 0.1f, 1); rrm_pickup_lost(&P); rrm_pickup_turn(&P, 0.9f, 1);
    CHECK(is(0.5f, 0), "K10 never picked up and turned unseen: still the centre value");

    fresh(); rrm_pickup_turn(&P, 0.1f, 1);
    float odd[] = { NAN, INFINITY, -0.1f, 1.1f }; for (int i = 0; i < 4; i++) rrm_pickup_turn(&P, odd[i], 1);
    CHECK(is(0.5f, 0) && P.last == 0.1f, "K11 NaN and values outside 0..1 are ignored");

    /* whatever happens: the value moves at most as far as the knob itself, plus the zone */
    unsigned r = 1; int bad = 0, took = 0; float pos = 0.0f; fresh();
    for (int i = 0; i < 2000000; i++) {
        r = r * 1664525u + 1013904223u; unsigned k = r >> 20; float step = (float)((r >> 8) & 1023) / 1023.0f - 0.5f;
        if (k % 97 == 0) { pos = (float)(k % 101) / 100.0f; rrm_pickup_lost(&P); continue; }
        pos += k % 7 ? step * 0.1f : step; if (pos < 0) pos = 0; if (pos > 1) pos = 1;
        float before = P.val, from = P.last; int known = P.known && !P.away, live = P.live && !P.away;
        if (k % 13 == 0) { rrm_pickup_turn(&P, pos, 0); if (P.val != before && P.val != 0.5f) bad++; continue; }
        rrm_pickup_turn(&P, pos, 1); took += P.live && !live;
        if (fabsf(P.val - before) > (known ? fabsf(pos - from) : 0.0f) + RRM_PICKUP_ZONE + 1e-5f) bad++;
        if (!P.live && P.val != before) bad++;
        if (P.live && P.val != pos) bad++;
    }
    printf("     2000000 random moves, picked up %d times\n", took);
    CHECK(bad == 0 && took > 1000, "K12 2000000 random moves: the value never jumps further than the knob was turned");
    RESULT();
}
