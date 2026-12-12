/* media.c -- XDJ-RR Mods platform: stick mounts, export finder, settle timer.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Moved unchanged from src/mods/browse/browse.c in d19 (d16-d18c behaviour).
 */
#include "../core/rrm.h"
#include "media.h"
#include <dirent.h>
#include <stddef.h>

static char g_media[128] = "/media";
static long g_settle_ms = 3000;

void rrp_media_set_root(const char *root) { snprintf(g_media, sizeof g_media, "%s", root); }
const char *rrp_media_root(void) { return g_media; }
void rrp_media_set_settle(long ms) { g_settle_ms = ms; }

/* stat without glibc: the host headers would bind stat() to __stat64_time64,
 * which the unit's glibc 2.13 lacks. Kernel struct stat64 (ARM EABI), syscall 195. */
struct kstat64 {
    uint64_t st_dev; uint8_t pad0[4]; uint32_t st_ino32; uint32_t st_mode, st_nlink, st_uid, st_gid;
    uint64_t st_rdev; uint8_t pad3[4]; int64_t st_size; uint32_t st_blksize; uint64_t st_blocks;
    uint32_t st_atime_, st_atime_nsec, st_mtime_, st_mtime_nsec, st_ctime_, st_ctime_nsec; uint64_t st_ino;
};
_Static_assert(offsetof(struct kstat64, st_size) == 48 && offsetof(struct kstat64, st_mtime_) == 80 && sizeof(struct kstat64) == 104,
               "kernel stat64 layout (ARM EABI)");
int rrp_file_stat(const char *path, struct rrp_fst *o)
{
    struct kstat64 k;
    if (syscall(195, path, &k) != 0) return -1;
    if ((k.st_mode & 0170000) != 0100000) return -1;          /* regular files only */
    o->dev = k.st_dev; o->ino = k.st_ino; o->size = k.st_size; o->mtime = k.st_mtime_;
    return 0;
}

int rrp_fst_same(const struct rrp_fst *a, const struct rrp_fst *b)
{ return a->dev == b->dev && a->ino == b->ino && a->size == b->size && a->mtime == b->mtime; }

/* device kind from the mount: /media/usb1/... = 2 (USB1), /media/usb2/... = 3 (USB2) */
int rrp_media_kind(const char *dir)
{
    size_t m = strlen(g_media);
    if (strncmp(dir, g_media, m) || strncmp(dir + m, "/usb", 4)) return 0;
    char c = dir[m + 4];
    return dir[m + 5] == '/' ? (c == '1' ? 2 : c == '2' ? 3 : 0) : 0;
}

static void cpy(char *d, size_t n, const char *s) { size_t k = strlen(s); if (k >= n) k = n - 1; memcpy(d, s, k); d[k] = 0; }

/* per found file: what we saw last and since when, and whether its read failed */
static struct pend { char file[512]; struct rrp_fst st; long since; int failed, in_use; } g_pend[RRP_MEDIA_MAX];

void rrp_media_scan(const rrp_media_client *c)
{
    static struct rrp_export ex[RRP_MEDIA_MAX]; int nf = 0;
    DIR *m = opendir(g_media);
    if (m) {
        struct dirent *u;
        while ((u = readdir(m)) && nf < RRP_MEDIA_MAX) {
            if (strncmp(u->d_name, "usb", 3)) continue;
            char up[256]; snprintf(up, sizeof up, "%.127s/%.64s", g_media, u->d_name);
            DIR *d = opendir(up);
            if (!d) continue;
            struct dirent *v;
            while ((v = readdir(d)) && nf < RRP_MEDIA_MAX) {
                if (v->d_name[0] == '.' || !strcmp(v->d_name, "mfi") || !strcmp(v->d_name, "mtp")) continue;
                static const char *const SUB[2] = { "PIONEER/rekordbox/export.pdb", ".PIONEER/rekordbox/export.pdb" };
                for (int k = 0; k < 2; k++) {
                    char f[512]; struct rrp_fst st;
                    snprintf(f, sizeof f, "%.255s/%.200s/%s", up, v->d_name, SUB[k]);
                    if (!rrp_file_stat(f, &st)) {
                        snprintf(ex[nf].dir, sizeof ex[nf].dir, "%.255s/%.200s", up, v->d_name);
                        snprintf(ex[nf].file, sizeof ex[nf].file, "%s", f); ex[nf].st = st; nf++;
                        break;
                    }
                }
            }
            closedir(d);
        }
        closedir(m);
    }
    c->found(ex, nf);                            /* gone: the client drops it */
    for (int i = 0; i < RRP_MEDIA_MAX; i++) {
        int there = 0;
        for (int j = 0; j < nf; j++) if (g_pend[i].in_use && !strcmp(ex[j].file, g_pend[i].file)) there = 1;
        if (!there) g_pend[i].in_use = 0;
    }
    /* new or changed: read once it has been the same for g_settle_ms */
    long now = rrm_now_ms();
    for (int j = 0; j < nf; j++) {
        struct pend *p = NULL;
        for (int i = 0; i < RRP_MEDIA_MAX; i++) if (g_pend[i].in_use && !strcmp(g_pend[i].file, ex[j].file)) p = &g_pend[i];
        if (!p) {
            for (int i = 0; i < RRP_MEDIA_MAX; i++) if (!g_pend[i].in_use) { p = &g_pend[i]; break; }
            if (!p) continue;
            memset(p, 0, sizeof *p); p->in_use = 1; cpy(p->file, sizeof p->file, ex[j].file); p->st = ex[j].st; p->since = now;
        } else if (!rrp_fst_same(&p->st, &ex[j].st)) { p->st = ex[j].st; p->since = now; p->failed = 0; }
        if (c->current(ex[j].file, &ex[j].st) || p->failed || now - p->since < g_settle_ms) continue;
        int changed = 0;
        if (c->load(ex[j].dir, ex[j].file, &ex[j].st, &changed)) continue;
        if (changed) p->since = rrm_now_ms();                    /* try again after it settles */
        else p->failed = 1;                                      /* same file: don't retry until it changes */
    }
}
