/* browse.h -- XDJ-RR Mods: public interface of the browse module (src/mods/browse).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Live controls for the MODS menu: safe to call from the menu thread. Nothing is
 * saved: a power-off (or the next stick insert for Color FX) brings back RRMODS.txt.
 */
#ifndef RRM_BROWSE_H
#define RRM_BROWSE_H
#include <stddef.h>
#include <stdint.h>
#include "../../platform/display.h"

/* Browser probe (d16): running? and a screenshot of fb0 (+ fb1) after delay_ms. */
int   rrm_browse_running(void);
int   rrm_browse_capture(long delay_ms);
/* Tracks parsed from the sticks' exports (USB1 + USB2). */
int   rrm_browse_tracks(void);
/* d18 MODS browser (browser.c). Called only from the menu thread, which owns
 * the view: open, knob turn (delta), push, BACK (1 = close it), LOAD to deck
 * 0/1, tick (1 = redraw needed), draw into BRW_W x BRW_H RGB565. */
#define BRW_W 800
#define BRW_H 310
void  rrm_brw_open(void);
void  rrm_brw_turn(int d);
void  rrm_brw_push(void);
int   rrm_brw_back(void);
void  rrm_brw_load(int deck);
int   rrm_brw_tick(void);
void  rrm_brw_draw(uint16_t *px);

/* d30 step 10 (d): the stock browser (any thread but the audio thread). 1 = a browse list is on
 * screen and the row under its cursor is a track whose title belongs only to tracks with a
 * stems bank on that stick (CDJMODS/index.json; stems = on); 0 = a list is on screen, no
 * stems mark; -1 = no stock browse list on screen. */
int   rrm_brw_stock_stems(void);

/* d34: the analysis file (absolute ANLZ0000.DAT path) of the track at source, from the stick's
 * export; 0 = found, -1 = not in the stick's library (folder track), -2 = no library of that
 * stick (not read yet, or no export). */
int   rrm_browse_anlz(const char *source, char *out, size_t cap);

#endif
