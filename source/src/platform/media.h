/* media.h -- XDJ-RR Mods platform: the sticks and their rekordbox exports.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Mounts: <root>/usbN/<partition>/ (root /media on the unit). An export is
 * PIONEER/rekordbox/export.pdb or .PIONEER/rekordbox/export.pdb. The player
 * writes its history into export.pdb, so a new or changed file is offered for
 * reading only after it has stayed the same for the settle time (d17).
 * Files are never held open here.
 */
#ifndef RRP_MEDIA_H
#define RRP_MEDIA_H
#include <stdint.h>

#define RRP_MEDIA_MAX 4                  /* exports tracked at once */

struct rrp_fst { uint64_t dev, ino; int64_t size; uint32_t mtime; };

/* stat of a regular file without glibc's stat (kernel stat64). 0 = ok */
int  rrp_file_stat(const char *path, struct rrp_fst *o);
int  rrp_fst_same(const struct rrp_fst *a, const struct rrp_fst *b);
void rrp_media_set_root(const char *root);  /* bench: replaces /media */
const char *rrp_media_root(void);
void rrp_media_set_settle(long ms);
/* music_id device kind from a mount dir: <root>/usb1/... = 2 (USB1), <root>/usb2/... = 3 (USB2), else 0 */
int  rrp_media_kind(const char *dir);

/* One scan (call from one worker thread, about once a second). */
struct rrp_export { char dir[512], file[512]; struct rrp_fst st; };
typedef struct {
    /* every export found this scan (the client drops what is gone) */
    void (*found)(const struct rrp_export *e, int n);
    /* 1 = the client already holds this file in this state */
    int  (*current)(const char *file, const struct rrp_fst *st);
    /* read it: 1 = taken; 0 = failed (not offered again until it changes);
     * *changed = it changed while being read (offered again once it settles) */
    int  (*load)(const char *dir, const char *file, const struct rrp_fst *st, int *changed);
} rrp_media_client;
void rrp_media_scan(const rrp_media_client *c);

#endif
