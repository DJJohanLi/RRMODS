/* stembank.h -- XDJ-RR Mods: find and check a track's OverCue stems bank (build d30 step 2).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Worker-thread code (file I/O, allocation). Never call it from the audio thread.
 * Format: OverCue's open stems format (MIT). Read only.
 */
#ifndef RRM_STEMBANK_H
#define RRM_STEMBANK_H
#include <stddef.h>
#include <stdint.h>

enum { STM_VOCAL = 0, STM_DRUMS, STM_HARM, STM_FULL, STM_NROLES };
enum { STM_FMT_NONE = 0, STM_FMT_FLAC, STM_FMT_WAV };
#define STM_PAGE_BYTES  131072u               /* 32,768 frames of s16 stereo */
#define STM_PAGE_FRAMES 32768u
#define STM_MAX_PAGES   4096u
#define STM_INDEX_MAX   (16u << 20)           /* index.json read cap (bytes) */

extern const char *const STM_ROLE_NAME[STM_NROLES];    /* log names: vocal drums harmonics full-mix */

struct stm_role {
    char file[600];
    uint32_t pages;                           /* FLAC: page count; WAV: 0 */
    uint8_t *table;                           /* FLAC: the 48-byte entries (pages × 48), malloc'd */
};

struct stm_bank {
    int fmt;                                  /* STM_FMT_* */
    uint32_t id;
    char bundle[17];
    char dir[512];                            /* <mount>/CDJMODS/stems/<bundle> */
    uint32_t frames;                          /* per role, incl. leading silence */
    int three_part;
    struct stm_role role[STM_NROLES];
    /* step 4: overcue-manifest.json `headroom` (the full mix = source × headroom); 1.0 when the
     * bundle has no manifest (manifest = 0) */
    float headroom; int manifest;
    /* index stats for the log */
    uint32_t index_bytes; long index_ms; int index_cached; int has_v2;
};

/* Results of stm_bank_find */
enum { STM_FOUND = 1, STM_NONE = 0, STM_REFUSED = -1 };

/* media_root: "/media" on the unit. kind: the deck's device kind (2 USB1, 3 USB2).
 * path: the file the deck plays (rrp_deck_path). On STM_FOUND *out holds the checked bank
 * (free it with stm_bank_free); otherwise *out is empty and why says what happened. */
int  stm_bank_find(const char *media_root, int kind, uint32_t id, const char *path,
                   struct stm_bank *out, char *why, size_t wn);
void stm_bank_free(struct stm_bank *b);
/* drop the cached index.json (bench; the cache also drops itself when the file changes) */
void stm_index_forget(void);

/* step 10 (d): the track ids <mount>/CDJMODS/index.json lists (its "tracks" keys), sorted, for a
 * stems mark in the browsers (the banks themselves are checked only at load). *ids is malloc'd
 * (free it); 1 = read, 0 = no index.json, -1 = refused (size, bad JSON, not overcue-index/1).
 * Any thread but the audio thread; its own buffer (not the stems worker's cache). */
int  stm_index_ids(const char *mount, uint32_t **ids, uint32_t *n);

/* a plain decimal JSON number (exposed for the bench). 0 = ok */
int  stm_json_number(const char *s, size_t n, double *v, size_t *used);

/* JSON string → UTF-8 (exposed for the bench). 0 = ok */
int  stm_json_unescape(const char *in, size_t n, char *out, size_t cap);

#endif
