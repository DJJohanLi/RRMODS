/* input.h -- XDJ-RR Mods platform: the RR's keys as the central key stream
 * (uif::IKeyManager::onKey, core rrm_onkey_subscribe) reports them.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Key ids and ops from the d04/d05 key map (hardware), the d18c finding on
 * held keys, and the press-ownership rule the MODS menu has used since d06.
 * Device differences stay in tables like this one: the XZ shell
 * port (d20) maps these ids to its own key events.
 */
#ifndef RRP_INPUT_H
#define RRP_INPUT_H
#include <stdint.h>

/* ---- ops ---- */
#define RRP_OP_DOWN    0u
#define RRP_OP_HOLD    1u    /* sent by the player only for a press it saw: a press we keep gets
                                no HOLD, so a hold on a kept key needs our own timer (d18c) */
#define RRP_OP_UP      2u
#define RRP_OP_CANCEL  3u
#define RRP_OP_TURN    4u    /* browse knob: signed delta (int32) at byte 12 of the key data */

/* ---- key ids (XDJ-RR firmware 1.08) ---- */
#define RRP_KEY_SHIFT      0x4103u   /* ch 1/2: the two SHIFT buttons */
#define RRP_KEY_VINYL      0x4104u   /* ch 1/2: VINYL (d24 step 6 logs it with SHIFT) */
#define RRP_KEY_CUEDELETE  0x4124u   /* ch 1/2: DELETE (memory cue), Player event 36 (d25 slip probe logs it) */
#define RRP_KEY_CUEMEMORY  0x4125u   /* ch 1/2: MEMORY, Player event 33 (d25 slip probe logs it) */
#define RRP_KEY_AUXLV      0x4408u   /* ch 0: AUX level knob, absolute (op 5), 10-bit at byte 12 */
#define RRP_KEY_LVDEPTH    0x448eu   /* ch 0: Beat FX LEVEL/DEPTH knob, absolute (op 5) */
#define RRP_KEY_HOTCUE     0x4112u   /* ch 1/2: pad-mode keys HOT CUE, BEAT LOOP, BEAT JUMP, SLIP LOOP (d30 step 1) */
#define RRP_KEY_BEATLOOP   0x4113u
#define RRP_KEY_BEATJUMP   0x4114u
#define RRP_KEY_SLIPLOOP   0x4115u
#define RRP_KEY_PAD1       0x4117u   /* ch 1/2: the four performance pads 0x4117-0x411a */
#define RRP_KEY_PAD4       0x411au
#define RRP_KEY_JOG        0x4305u   /* ch 1/2: jog turn, op 4, running pulse counter (int32) at byte 20 (d28; a step = new - last) */
#define RRP_KEY_JOGTOUCH   0x4306u   /* ch 1/2: jog top touch, op 0 touch / 2 release (d28) */
#define RRP_KEY_KNOB       0x4206u   /* browse knob: TURN, DOWN/UP = push */
#define RRP_KEY_BACK       0x4207u
#define RRP_KEY_LOAD       0x4310u   /* ch 1 = LOAD 1, ch 2 = LOAD 2 */
#define RRP_KEY_SRC_FIRST  0x0201u   /* rekordbox, MIDI, USB1, USB2 source buttons */
#define RRP_KEY_SRC_LAST   0x0204u
#define RRP_KEY_INFO       0x0205u   /* top row */
#define RRP_KEY_BROWSE     0x0208u   /* top row */
#define RRP_KEY_TAGLIST    0x0209u   /* top row */
#define RRP_KEY_MENU       0x020au   /* top row */
#define RRP_KEY_USBSTOP    0x8002u   /* USB1/2 STOP */

/* Keys that take the screen away from an overlay (d06 "ways out").
 * 1 LOAD, 2 source button, 3 USB STOP, 4 top-row button, 0 none. */
static inline int rrp_close_key(unsigned id)
{
    if (id == RRP_KEY_LOAD) return 1;
    if (id >= RRP_KEY_SRC_FIRST && id <= RRP_KEY_SRC_LAST) return 2;
    if (id == RRP_KEY_USBSTOP) return 3;
    if (id == RRP_KEY_INFO || id == RRP_KEY_BROWSE || id == RRP_KEY_TAGLIST || id == RRP_KEY_MENU) return 4;
    return 0;
}

/* Press ownership: whose a press is, is decided when it goes down; the owner
 * keeps it until release, even if the overlay closes in between. Returns
 * whether this event belongs to the owner (take = owner on DOWN). */
static inline int rrp_press(volatile int *owned, unsigned op, int take)
{
    if (op == RRP_OP_DOWN) *owned = take;
    int mine = *owned;
    if (op == RRP_OP_UP || op == RRP_OP_CANCEL) *owned = 0;
    return mine;
}

/* SHIFT state per channel (1, 2), from the key thread */
static inline void rrp_shift_track(volatile int *shift3, unsigned ch, unsigned op)
{
    if (ch < 3) shift3[ch] = op == RRP_OP_DOWN || op == RRP_OP_HOLD;
}

/* Single producer (key thread) / single consumer (UI thread) event queue. */
#define RRP_EVQ 64
typedef struct {
    volatile uint8_t t[RRP_EVQ];
    volatile int8_t  d[RRP_EVQ];
    volatile unsigned w, r;
} rrp_evq;
static inline void rrp_ev_push(rrp_evq *q, int t, int d)
{
    unsigned w = q->w;
    if (w - __atomic_load_n(&q->r, __ATOMIC_ACQUIRE) >= RRP_EVQ) return;    /* full: drop */
    q->t[w % RRP_EVQ] = (uint8_t)t; q->d[w % RRP_EVQ] = (int8_t)d;
    __atomic_store_n(&q->w, w + 1, __ATOMIC_RELEASE);
}
static inline int rrp_ev_pending(rrp_evq *q)
{
    return q->r != __atomic_load_n(&q->w, __ATOMIC_ACQUIRE);
}
static inline int rrp_ev_pop(rrp_evq *q, int *t, int *d)
{
    unsigned r = q->r;
    if (r == __atomic_load_n(&q->w, __ATOMIC_ACQUIRE)) return 0;
    *t = q->t[r % RRP_EVQ]; *d = q->d[r % RRP_EVQ];
    __atomic_store_n(&q->r, r + 1, __ATOMIC_RELEASE);
    return 1;
}

#endif
