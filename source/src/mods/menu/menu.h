/* menu.h -- XDJ-RR Mods: what other modules may ask of the MODS menu (src/mods/menu).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 */
#ifndef RRM_MENU_H
#define RRM_MENU_H

/* d28: a short readout on the menu's plane (fb1) over the stock Beat FX beat number:
 * "<value> ms" (pct 0) or "<value> %" (pct 1). Shown at once, hidden 1.5 s after the
 * last call; never while the menu or the MODS browser is open. Any thread; cheap. */
void rrm_menu_readout(int value, int pct);
/* d35: the same readout with a short text (up to 8 characters), e.g. "JUMP -16" */
void rrm_menu_readout_text(const char *t);
/* d42: SHIFT + AUX vinyl brake time; decks: bit 0 deck 1, bit 1 deck 2; v = brake value 0..255 */
void rrm_menu_readout_brake(int decks, int v);
/* 1 = the menu runs, so readouts can be shown */
int  rrm_menu_readout_ok(void);

#endif
