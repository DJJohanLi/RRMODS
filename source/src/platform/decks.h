/* decks.h -- XDJ-RR Mods platform: the two decks' load records, the file a deck
 * plays, and loading a library track by id.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Load record: stTotalWk + 0x1610 + deck * 0x5c (stride from
 * db::DbIF::request_DuplicateLoad): state at +0, music_id {node, device kind,
 * browse kind, 0, track id} at +8. Device kind 2 = USB1, 3 = USB2.
 */
#ifndef RRP_DECKS_H
#define RRP_DECKS_H
#include <stddef.h>
#include <stdint.h>

#define RRP_REC_BYTES 32u

/* raw load record of deck 0/1 (RRP_REC_BYTES bytes). 0 = read */
int rrp_deck_rec_raw(int deck, uint8_t *rec);
/* Stock UI elapsed milliseconds and the stock playing indication, deck 0/1.
 * 0 = valid; unavailable while the stock snapshot is absent or not settled. */
struct rrp_transport { int32_t elapsed_ms; int playing; };
/* 0 = valid; else which check refused, *seen = the word it saw (mode for MOVING / RANGE). */
enum { RRP_TR_ARG = 1, RRP_TR_CELL, RRP_TR_VTABLE, RRP_TR_WATCHER, RRP_TR_STAT, RRP_TR_MOVING, RRP_TR_RANGE };
int rrp_deck_transport(int deck, struct rrp_transport *out, uint32_t *seen);
/* d30 step 8: slipping now, and the slip background playhead in ms; 0 = read */
int rrp_deck_slip(int deck, int *slipping, int32_t *slip_ms);
/* d35: deck 0/1's ui::Player and PlayerInnards, identity-checked; 0 = found (else an RRP_TR_ code) */
int rrp_deck_innards(int deck, uint32_t *player, uint32_t *inn);
/* deck 0/1 load record: state (1 empty, 7 loading, 18 loaded, 6 unloaded), device kind, id. 0 = read */
int rrp_deck_rec(int deck, uint32_t *state, int *kind, uint32_t *id);
/* the file deck 0/1 plays (PlayEngine -> player -> ReaderOwner -> ReaderImpl). 0 = ok */
int rrp_deck_path(int deck, char *path, size_t cap);
/* load track (kind, id) to deck 0/1 through the player's load-by-id path.
 * 1 = the player took it, 0 = it refused, -3 = function not stock, -4 = deck busy loading */
int rrp_load_id(int deck, int kind, uint32_t id, const char *title);
/* result of the last load on deck 0/1, read once: 1 loaded, 2 not loaded (8 s), 0 none yet */
int rrp_load_result(int deck, uint32_t *id);
/* confirm pending loads from the load records (call every ~200 ms from one worker) */
void rrp_load_tick(void);

/* d24 fix round: BPM of player 0/1 with the tempo slider, from the beat grid:
 * PlayEngine::getQBpmForDisplay(ch, true), const (rr108.h FN_PE_QBPM). 0 = no grid,
 * not stock or no engine; raw = the value returned, unit = 100 or 10 (taken by range). */
float rrp_deck_bpm(int ch, unsigned *raw, int *unit);

#endif
