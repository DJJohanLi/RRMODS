/* decks.c -- XDJ-RR Mods platform: deck load records, deck file path, load by id.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Moved unchanged from src/mods/browse/browse.c in d19 (d16-d18c behaviour).
 */
#include "../core/rrm.h"
#include "peek.h"
#include "decks.h"

#define LOAD_REC    0x1610u          /* + deck * 0x5c: load record (state at +0, music_id at +8) */
#define LOAD_STRIDE 0x5cu

int rrp_deck_rec_raw(int deck, uint8_t *rec)
{
    return rrp_peek(TOTAL_WK + LOAD_REC + deck * LOAD_STRIDE, rec, RRP_REC_BYTES);
}

/* UiGetPlayTime -> StatWatcher::getPlayTime reads the cached tPlayerStat.
 * IPlayingStatServer::isPlaying classifies its mode and end-of-track bit.
 * Read the same snapshot twice to reject an observable update in progress. */
int rrp_deck_transport(int deck, struct rrp_transport *out, uint32_t *seen)
{
    enum { MANAGER_STAT = UIM_STAT_WATCHER, WATCHER_DECK = SW_STAT_DECK0, STAT_FIELDS = PS_MODE, STAT_END = PS_END_BYTE };
    uint32_t manager, vt, watcher, stat, again;
    struct { uint32_t mode; int32_t total, elapsed; } a, b;
    uint8_t end_a, end_b;

    *seen = 0;
    if ((unsigned)deck >= 2) return RRP_TR_ARG;
    if (rrp_peek_word(UI_MANAGER_CELL, &manager) || manager < 0x1000 || manager > UINT32_MAX - MANAGER_STAT)
        return *seen = manager, RRP_TR_CELL;
    if (rrp_peek_word(manager, &vt) || vt != UI_MANAGER_VT)                 /* identity: stock's ui::Reception */
        return *seen = vt, RRP_TR_VTABLE;
    if (rrp_peek_word(manager + MANAGER_STAT, &watcher) || watcher < 0x1000 || watcher > UINT32_MAX - WATCHER_DECK - 4)
        return *seen = watcher, RRP_TR_WATCHER;
    uint32_t slot = watcher + WATCHER_DECK + (unsigned)deck * 4;
    if (rrp_peek_word(slot, &stat) || stat < 0x1000 || stat > UINT32_MAX - STAT_END || (stat & 3) ||
        rrp_peek(stat + STAT_FIELDS, &a, sizeof a) || rrp_peek(stat + STAT_END, &end_a, 1) ||
        rrp_peek(stat + STAT_FIELDS, &b, sizeof b) || rrp_peek(stat + STAT_END, &end_b, 1) ||
        rrp_peek_word(slot, &again) || again != stat)
        return *seen = stat, RRP_TR_STAT;
    if (a.mode != b.mode || a.total != b.total || a.elapsed != b.elapsed || ((end_a ^ end_b) & PS_END_BIT))
        return *seen = a.mode, RRP_TR_MOVING;
    if (a.mode < 2 || a.mode > 6 || a.total <= 0 || a.elapsed < 0 || a.elapsed > a.total)
        return *seen = a.mode, RRP_TR_RANGE;
    out->elapsed_ms = a.elapsed;
    out->playing = (a.mode == 2 || a.mode == 5 || a.mode == 6) && !(end_a & PS_END_BIT);
    return 0;
}

/* d30 step 8: the slip background playhead (same tPlayerStat as rrp_deck_transport). 0 = read;
 * *slipping = the deck is slipping now, *slip_ms its background position (only when slipping). */
int rrp_deck_slip(int deck, int *slipping, int32_t *slip_ms)
{
    uint32_t manager, vt, watcher, stat, again, t;
    uint8_t flag;
    *slipping = 0; *slip_ms = 0;
    if ((unsigned)deck >= 2) return RRP_TR_ARG;
    if (rrp_peek_word(UI_MANAGER_CELL, &manager) || manager < 0x1000 || manager > UINT32_MAX - UIM_STAT_WATCHER) return RRP_TR_CELL;
    if (rrp_peek_word(manager, &vt) || vt != UI_MANAGER_VT) return RRP_TR_VTABLE;
    if (rrp_peek_word(manager + UIM_STAT_WATCHER, &watcher) || watcher < 0x1000 || watcher > UINT32_MAX - SW_STAT_DECK0 - 8) return RRP_TR_WATCHER;
    uint32_t slot = watcher + SW_STAT_DECK0 + (unsigned)deck * 4;
    if (rrp_peek_word(slot, &stat) || stat < 0x1000 || stat > UINT32_MAX - PS_SLIP_TIME - 4 || (stat & 3) ||
        rrp_peek(stat + PS_SLIP_BYTE, &flag, 1) || rrp_peek_word(stat + PS_SLIP_TIME, &t) ||
        rrp_peek_word(slot, &again) || again != stat)
        return RRP_TR_STAT;
    *slipping = (flag & PS_SLIP_BIT) != 0;
    if (*slipping) *slip_ms = (int32_t)t;
    return 0;
}

/* d35: deck 0/1's ui::Player and its PlayerInnards, every link identity-checked (stock Reception,
 * ui::Player vtable and channel, PlayerInnards vtable and deck byte). 0 = found. */
int rrp_deck_innards(int deck, uint32_t *player, uint32_t *inn)
{
    uint32_t m, vt, arr, n, pl, in, w;
    uint8_t c;
    *player = *inn = 0;
    if ((unsigned)deck >= 2) return RRP_TR_ARG;
    if (rrp_peek_word(UI_MANAGER_CELL, &m) || m < 0x1000 || m > UINT32_MAX - 0x100) return RRP_TR_CELL;
    if (rrp_peek_word(m, &vt) || vt != UI_MANAGER_VT) return RRP_TR_VTABLE;
    if (rrp_peek_word(m + UIM_PLAYERS, &arr) || rrp_peek_word(m + UIM_NPLAYERS, &n) || (int32_t)n < 2 || arr < 0x1000 || (arr & 3) ||
        rrp_peek_word(arr + 4u * (unsigned)deck, &pl) || pl < 0x1000 || (pl & 3)) return RRP_TR_WATCHER;
    if (rrp_peek_word(pl, &w) || w != UIP_VTBL || rrp_peek(pl + UIP_CH, &c, 1) || c != deck + 1 ||
        rrp_peek_word(pl + UIP_INNARDS, &in) || in < 0x1000 || (in & 3)) return RRP_TR_STAT;
    if (rrp_peek_word(in, &w) || w != PI_VTBL || rrp_peek(in + PI_DECK_BYTE, &c, 1) || c != deck + 1) return RRP_TR_STAT;
    *player = pl; *inn = in;
    return 0;
}

/* deck's file path (same chain as wave.c); 0 = ok */
int rrp_deck_path(int deck, char *path, size_t cap)
{
    uint32_t pe, b, e, player, ro, impl;
    if (rrp_peek_word(PE_CELL, &pe) || !pe || rrp_peek_word(pe + 12, &b) || rrp_peek_word(pe + 16, &e) || e <= b || (e - b) / 4 <= (uint32_t)deck) return -1;
    if (rrp_peek_word(b + 4u * deck, &player) || !player || rrp_peek_word(player + 0xc8, &ro) || !ro || rrp_peek_word(ro + 4, &impl) || !impl) return -1;
    size_t n = 0;
    while (n < cap - 1) {
        uint32_t a = impl + n;
        size_t k = 4096 - (a & 4095);
        if (k > 64) k = 64;
        if (k > cap - 1 - n) k = cap - 1 - n;
        if (rrp_peek(a, path + n, k)) return -1;
        if (memchr(path + n, 0, k)) break;
        n += k;
    }
    path[cap - 1] = 0;
    return path[0] == '/' ? 0 : -1;
}

/* ------------------------------ load by id ------------------------------- */
/* The stock "load this library track to deck n" function (the phone drag-and-drop
 * and duplicate-load path), music_id {node 0, device kind, browse kind 1 =
 * library, 0, id}. d17 proved it one track at a time; d18's browser uses it. */
static const uint32_t LOAD_FN_STOCK[4] = { LOAD_FN_W0, LOAD_FN_W1, LOAD_FN_W2, LOAD_FN_W3 };
typedef int (*load_by_id_fn)(int deck, const uint8_t *music_id, int mode);
/* d18c: one pending load per deck (d18b dropped the first result when a second LOAD came
 * within 8 s). The worker confirms; result: 1 loaded, 2 not loaded (read once by the browser). */
static volatile struct { int kind; uint32_t id; long at; int result; } g_watch[2];

int rrp_deck_rec(int deck, uint32_t *state, int *kind, uint32_t *id)
{
    uint8_t r[16];
    if (deck < 0 || deck > 1 || rrp_peek(TOTAL_WK + LOAD_REC + deck * LOAD_STRIDE, r, sizeof r)) return -1;
    memcpy(state, r, 4); *kind = r[9]; memcpy(id, r + 12, 4);
    return 0;
}
int rrp_load_id(int deck, int kind, uint32_t id, const char *title)
{
    if (deck < 0 || deck > 1 || (kind != 2 && kind != 3)) return -2;
    uint32_t code[4];
    if (rrp_peek(A_LOAD_BY_ID, code, sizeof code) || memcmp(code, LOAD_FN_STOCK, sizeof code)) {
        rrm_log("BRW_LOAD refused: load function at 0x%x is not stock (%08x %08x %08x %08x)", A_LOAD_BY_ID, code[0], code[1], code[2], code[3]);
        return -3;
    }
    uint32_t state = 0;
    if (rrp_peek_word(TOTAL_WK + LOAD_REC + deck * LOAD_STRIDE, &state) || state == 7) {
        rrm_log("BRW_LOAD deck=%d is loading (state %u) -- not asked", deck + 1, state);
        return -4;
    }
    uint8_t mid[8] = { 0, (uint8_t)kind, 1, 0, (uint8_t)id, (uint8_t)(id >> 8), (uint8_t)(id >> 16), (uint8_t)(id >> 24) };
    int rc = ((load_by_id_fn)(uintptr_t)A_LOAD_BY_ID)(deck, mid, 3);
    rrm_log("BRW_LOAD deck=%d USB%d track id %u '%s': %s (rc=%d)", deck + 1, kind - 1, id, title ? title : "",
            rc == 1 ? "asked the player" : "the player refused", rc);
    if (rc == 1) { g_watch[deck].kind = kind; g_watch[deck].id = id; g_watch[deck].result = 0; g_watch[deck].at = rrm_now_ms(); }
    return rc == 1 ? 1 : 0;
}
int rrp_load_result(int deck, uint32_t *id)
{
    if (deck < 0 || deck > 1) return 0;
    int r = g_watch[deck].result;
    if (r) { *id = g_watch[deck].id; g_watch[deck].result = 0; }
    return r;
}
void rrp_load_tick(void)
{
    for (int d = 0; d < 2; d++) {
        long at = g_watch[d].at;
        if (!at) continue;
        uint8_t r[16] = { 0 };
        long el = rrm_now_ms() - at;
        if (!rrp_peek(TOTAL_WK + LOAD_REC + d * LOAD_STRIDE, r, sizeof r)) {
            uint32_t st, id; memcpy(&st, r, 4); memcpy(&id, r + 12, 4);
            int ours = r[9] == g_watch[d].kind && id == g_watch[d].id;
            if (ours && st != 7 && st != 1 && st != 6) {
                rrm_log("BRW_LOAD deck=%d confirmed: load record shows USB%d id %u (state %u) after %ld ms", d + 1, r[9] - 1, id, st, el);
                g_watch[d].at = 0; g_watch[d].result = 1; continue;
            }
            /* XZ's own rule: 1 s after LOAD a deck that isn't loading and doesn't show the
             * track did not load it. RR: an accepted load shows the new id in state 7 within 0.13-0.31 s
             * (13 of 13); a refused one never changes the record. While loading, the 8 s window below. */
            if (el >= 1000 && !ours && st != 7) {
                rrm_log("BRW_LOAD deck=%d NOT loaded: after %ld ms the record shows kind %u id %u state %u, not loading (XZ's 1 s rule) -- deck playing?", d + 1, el, r[9], id, st);
                g_watch[d].at = 0; g_watch[d].result = 2; continue;
            }
        }
        if (el > 8000) {
            rrm_log("BRW_LOAD deck=%d NOT confirmed within 8 s (record kind %u id %u state %u; the loading window) -- deck playing?", d + 1, r[9], *(uint32_t *)(r + 12), *(uint32_t *)r);
            g_watch[d].at = 0; g_watch[d].result = 2;
        }
    }
}

/* d24 fix round (Filter Echo, Gate/Comp, slip probe): see decks.h and rr108.h FN_PE_QBPM */
float rrp_deck_bpm(int ch, unsigned *raw, int *unit)
{
    static int told;
    int guard = *(const volatile uint32_t *)(uintptr_t)(FN_PE_QBPM + 8) == FN_PE_QBPM_W2 &&
                *(const volatile uint32_t *)(uintptr_t)(FN_PE_QBPM + 12) == FN_PE_QBPM_W3;
    if (!guard && !told) { told = 1; rrm_log("DECK_BPM getQBpmForDisplay not stock -- no deck BPM (Filter Echo at 128)"); }
    *raw = PE_BPM_NONE; *unit = 0;
    if (!guard || ch < 0 || ch > 1) return 0.0f;
    void *pe = *(void *volatile *)(uintptr_t)PE_CELL;
    if (!pe) return 0.0f;
    typedef unsigned (*qbpm_fn)(void *, int, int);
    unsigned v = CALL(qbpm_fn, FN_PE_QBPM)(pe, ch, 1);
    *raw = v;
    if (v >= 3000 && v <= 30000) { *unit = 100; return (float)v * 0.01f; }   /* 30-300 BPM x100 */
    if (v >= 300 && v < 3000)    { *unit = 10;  return (float)v * 0.1f; }    /* 30-300 BPM x10  */
    return 0.0f;
}
