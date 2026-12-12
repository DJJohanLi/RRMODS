/* slip.h -- XDJ-RR Mods: public interface of the slip reverse probe (src/mods/slip, d24 step 6).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * For the MODS menu: safe to call from the menu thread. Nothing is saved.
 */
#ifndef RRM_SLIP_H
#define RRM_SLIP_H

/* st[deck][0..2] = slip mode, slipping, reverse (1 / 0, -1 unknown). <0 = probe not running. */
int   rrm_slip_info(int st[2][3]);
/* 0 D1 SLIP, 1 D1 REV, 2 D2 SLIP, 3 D2 REV: toggle on the message thread. 0 = sent */
int   rrm_slip_action(int a);
const char *rrm_slip_name(int a);

/* d27: deck settings (module `slip`), for the MODS menu "Deck settings" page. */
typedef struct {
    int keep;                 /* SLIP back on after a load: 1 / 0 */
    int mode;                 /* vinyl brake mode: 0 TOUCH & RELEASE, 1 TOUCH, 2 RELEASE, -1 unknown */
    int vsa[2];               /* brake / spin-up value per deck, 0..255 (read back), -1 unknown */
    int needlelock;           /* 1 LOCK, 0 UNLOCK (stored for needle search, postponed in d28) */
} rrm_deckset;
int   rrm_deck_info(rrm_deckset *out);          /* <0 = the slip controls are not running */
int   rrm_deck_set_keep(int on);
int   rrm_deck_set_mode(int mode);              /* both decks, on the message thread */
int   rrm_deck_set_vsa(int deck, int v);        /* 0..255, on the message thread */
int   rrm_deck_set_needlelock(int on);
/* ms for a full stop / start at value v (Pioneer's own table), 0 = instant, -1 unknown */
int   rrm_vsa_ms(int v);
const char *rrm_brake_mode_name(int mode);

#endif
