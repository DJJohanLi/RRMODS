/* stemctl.h -- XDJ-RR Mods: the stems controls (build d30 step 6).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Hold BEAT LOOP for 500 ms on a deck whose track has a stems bank: that deck's four pads become
 * stems switches (way A: the press goes to the player as always; at 500 ms the pad mode and the
 * beat loop page are put back to what they were before the press, guarded). Pads: 1 vocal,
 * 2 harmonics, 3 drums (each press mutes / unmutes), 4 bypass (full mix; the mutes are kept).
 * Any pad-mode key (HOT CUE, BEAT LOOP, BEAT JUMP, SLIP LOOP) or a track load leaves stems mode;
 * the key itself goes to the player. Mutes stay until changed or a track load.
 * LEDs (ui::Player::checkLedStat, after stock): in stems mode the pads chase 1-2-3-4 and blink
 * twice on entry, then pads 1-3 lit = that stem plays, pad 4 lit = bypass on; BEAT LOOP lit, the
 * other pad-mode LEDs off. BEAT LOOP beats like a heart (on, off, on, pause; step 7) in or out of
 * stems mode while a stem is muted, bypass is off and the track's bank is live.
 */
#ifndef RRM_STEMCTL_H
#define RRM_STEMCTL_H
#include <stdint.h>
#include "../../core/rrm.h"

#define SCT_HOLD_MS   500        /* BEAT LOOP long press */

/* patch entry for the stems module's patch group (ui::Player::checkLedStat) */
rrm_patch sct_led_patch(void);
/* init before the hooks: makes the control thread, which only waits. 0 = ok */
int  sct_init(void);
/* ok 1 (hooks in): key subscriber on, the control thread runs; 0 (refused): the thread ends */
void sct_start(int ok);
/* a thread made before the hooks waits here for *go: 1 = run (returns 1), -1 = end (returns 0) */
int  sct_wait_go(const volatile int *go);
/* stems worker: a bank is live on deck d (1) or gone (0) */
void sct_bank(int d, int live);
/* poll thread: a new track on deck d (mutes reset, stems mode left) */
void sct_load(int d);
/* poll thread: the same reset when deck d's track leaves (d30 step 7: unloaded, stick pulled, or
 * a new load starting); what = the reason for the log */
void sct_reset(int d, const char *what);
/* the test setting stems_mute (bit 0 vocal, 1 drums, 2 harmonics) */
void sct_set_muted(int d, unsigned muted, const char *why);
/* poll thread: one-off log lines (players found / refused) */
void sct_poll(void);

/* bench: the state of deck d (on = stems mode, muted mask, bypass) */
void sct_state(int d, int *on, unsigned *muted, int *bypass);
/* d35: 1 = the stems controls own this key on deck d (0/1) now: stems mode is on, or the key is a
 * press they kept. The beat jump bank 3 module leaves such keys alone, whatever the order. */
int  sct_busy(int d, unsigned id);

/* d36: set one LED record of deck ch on a ui::Player LedStat (state 0 off, 1 on, 2 blink with period ms;
 * rgb 1 = white pads); made as stock makes it, left alone when rbp forces it. */
void sct_led(void *ls, unsigned id, unsigned ch, int state, int period, int rgb);
/* d36: run fn(player, ls) after stock on every ui::Player LED refresh, through the stems module's own
 * hook on that slot. 0 = chained; -1 = the stems hook is not in (the caller may patch the slot itself). */
int  sct_led_chain(void (*fn)(void *player, void *ls));

#endif
