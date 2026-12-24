/* browse_int.h -- XDJ-RR Mods: library snapshot shared by browse.c (reader,
 * worker thread), probe.c (logger) and browser.c (the d18 on-screen browser,
 * menu thread).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * A struct lib is built once by lib_load and never changed afterwards; it is
 * replaced as a whole (lib_put) and freed only under g_lib_mx. So a reader
 * holding g_lib_mx may use everything in it. Strings are UTF-8 offsets into
 * pool; track references inside a lib are indices into t[].
 */
#ifndef BROWSE_INT_H
#define BROWSE_INT_H
#include "../../core/rrm.h"
#include "../browse/browse.h"
#include "../keys/keys.h"
#include "../../platform/media.h"
#include "../../platform/decks.h"

#define MAX_LIBS    RRP_MEDIA_MAX

struct trk {
    uint32_t id;                         /* rekordbox track id (unique per stick only) */
    uint32_t path, title, artist, album, genre, key;   /* pool offsets ("" = 0-length string) */
    uint32_t anlz;                       /* d34: analysis file, /PIONEER/USBANLZ/.../ANLZ0000.DAT ("" if none) */
    uint32_t bpm_x100;
    uint16_t secs;
    uint8_t  rating, color;
};
struct grp { uint32_t gid, name, first, cnt; };          /* artist: tracks art_trk[first..+cnt] */
struct pls {                                             /* playlist or folder */
    uint32_t id, parent, order, name, first, cnt;        /* tracks pl_trk[first..+cnt] (playlists) */
    uint32_t kids;                                       /* folders: direct children */
    uint8_t  folder;
};

struct lib {
    char dir[512], file[512];
    struct rrp_fst st;
    int kind;                            /* music_id device kind: 2 = USB1, 3 = USB2, 0 = other */
    uint32_t n;                          /* tracks */
    struct trk *t;
    uint32_t *by_id;                     /* track indices sorted by id (lookup) */
    uint32_t *by_title;                  /* track indices in title order (TRACK) */
    uint32_t na; struct grp *art; uint32_t *art_trk;     /* ARTIST, by name; tracks by title */
    uint32_t np; struct pls *pl; uint32_t *pl_trk;       /* PLAYLIST tree, sorted (parent, order) */
    char *pool; size_t used, cap;
    uint32_t *stems, nstems;             /* d30 step 10 (d): track ids CDJMODS/index.json lists (sorted; with stems = on);
                                            the only fields changed after lib_put (stems_follow, under g_lib_mx) */
    int stems_read;
    int stems_tries; long stems_at;      /* stems_follow: failed reads of index.json so far, not before this time again */
};

extern struct lib *g_lib[MAX_LIBS];
extern pthread_mutex_t g_lib_mx;
extern volatile unsigned g_lib_gen;      /* +1 whenever a library is added, replaced or dropped */

/* index of track id in l, or -1 (caller holds g_lib_mx) */
int brw_lib_find(const struct lib *l, uint32_t id);
int brw_lib_has_stems(const struct lib *l, uint32_t id);   /* d30 step 10 (d): index.json lists it */

/* probe.c, called from the browse worker */
void probe_decks_tick(void);
void probe_ui_tick(void);
void probe_shot_tick(void);

#endif
