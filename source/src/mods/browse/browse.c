/* browse.c -- XDJ-RR Mods: browser research probe (d16, watch only).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * First step of the XZ-style browser port. Nothing here changes
 * what the player does; it only reads and logs:
 *
 *  1. Library: on each stick, PIONEER/rekordbox/export.pdb (or .PIONEER/...)
 *     is parsed with XZ Mods' reader (third_party/xz/pdb, MIT). Logged: track,
 *     playlist and history counts, parse time, memory. The file is opened, read
 *     and closed at once (never held open: the player must be able to unmount
 *     the stick at USB STOP). A compact id -> path table is kept for (2).
 *  2. Deck load records: stTotalWk 0x1e291a4 + 0x1610 + deck * 0x5c (stride
 *     from db::DbIF::request_DuplicateLoad). On every change: state and the
 *     music_id {node, device kind, browse kind, 0, track id}. The track id is
 *     looked up in the parsed libraries and the library path compared with the
 *     deck's real file path (PlayEngine) -> which device kind is which stick.
 *  3. Browser state: uiBrowse 0x1e2f67c (+0 mode, +4 device, +0x14 menu shown,
 *     +0x24 track info shown, +0x4c depth), logged on change.
 *  4. Screenshot on request (MODS menu, "Screenshot"): the visible page of fb0
 *     (800x480 RGB565) is copied to RAM as shot-N.raw; the loader copies it to
 *     the stick with the log. fb0 is only read.
 *
 * d17: the export is read into RAM in one go, only after it has stayed the same
 * for 3 s (the player writes its history into it), and the reader indexes its
 * name tables once (100x faster, see third_party/xz/README.md).
 *
 * d18: the snapshot also keeps what the MODS browser (browser.c) shows: per
 * track artist/album/genre/key/BPM/length/rating/colour, the title order,
 * artist groups and the playlist tree with its entries (browse_int.h). Loads
 * go through the player's own load-by-id path (platform/decks.c rrp_load_id), confirmed from
 * the deck's load record.
 *
 * d19: the platform parts moved out, unchanged: stick scan and settle
 * (src/platform/media.c), deck records and load by id (src/platform/decks.c),
 * fault-safe reads (src/platform/peek.c); the watch-only logger and Screenshot
 * are in probe.c. This file keeps the library snapshot and the worker.
 *
 * d22 (lean line): the XZ shell is parked. The shell model (model.c) and the XZ
 * library copy (xzlib.c) are gone; BROWSE_ID looks the deck's track up in this
 * file's own table again (probe.c), and the MODS browser (browser.c) stays as
 * an option. The module starts only with browse = on.
 *
 * Settings: browse = on (default off); browse_media = <dir> (bench only,
 * replaces /media).
 */
#include "browse_int.h"
#include "../stems/stembank.h"
#include "../../platform/peek.h"
#include "pdb/pdb.h"                    /* XZ Mods, build/xz (third_party/xz) */

#define ARENA       ((size_t)3u << 20)

/* -------------------------------- libraries ------------------------------- */
/* d17: the whole export.pdb is read into RAM with one read and the stick file
 * closed at once; the reader then works from memory. A new or changed file is
 * read only after it has stayed the same for SETTLE_MS (the player itself
 * writes its history into export.pdb), and the old library stays in use
 * until the new one has been read. */
struct lib *g_lib[MAX_LIBS];
pthread_mutex_t g_lib_mx = PTHREAD_MUTEX_INITIALIZER;
volatile unsigned g_lib_gen;

static void cpy(char *d, size_t n, const char *s) { size_t k = strlen(s); if (k >= n) k = n - 1; memcpy(d, s, k); d[k] = 0; }
static void lib_free(struct lib *l)
{
    if (l) { free(l->t); free(l->by_id); free(l->by_title); free(l->art); free(l->art_trk); free(l->pl); free(l->pl_trk); free(l->pool); free(l->stems); free(l); }
}

struct mem { const uint8_t *p; size_t n; };
static int mem_fn(void *u, uint64_t off, void *b, size_t len)
{
    const struct mem *m = u;
    if (off > m->n || len > m->n - off) return -1;
    memcpy(b, m->p + off, len);
    return 0;
}
static int pool_add(struct lib *l, const char *s, size_t n, uint32_t *at)
{
    if (l->used + n + 1 > l->cap) {
        size_t c = l->cap ? l->cap * 2 : 65536;
        while (c < l->used + n + 1) c *= 2;
        char *p = realloc(l->pool, c);
        if (!p) return -1;
        l->pool = p; l->cap = c;
    }
    if (n) memcpy(l->pool + l->used, s, n);
    l->pool[l->used + n] = 0;
    *at = (uint32_t)l->used; l->used += n + 1;
    return 0;
}
static int grow(void **p, uint32_t *cap, uint32_t need, size_t sz)       /* 0 = room for need items */
{
    if (need <= *cap) return 0;
    uint32_t c = *cap ? *cap : 64;
    while (c < need) c *= 2;
    void *q = realloc(*p, (size_t)c * sz);
    if (!q) return -1;
    *p = q; *cap = c;
    return 0;
}
#define PADD(l, txt, at) pool_add(l, (txt).data, (txt).len, at)

struct collect { struct lib *l; uint32_t cap; int oom; uint32_t sample; };
static int on_track(void *u, const pdb_track *t)
{
    struct collect *c = u; struct lib *l = c->l;
    if (grow((void **)&l->t, &c->cap, l->n + 1, sizeof *l->t)) { c->oom = 1; return 1; }
    struct trk *k = &l->t[l->n];
    memset(k, 0, sizeof *k);
    if (PADD(l, t->file_path, &k->path) || PADD(l, t->title, &k->title) || PADD(l, t->artist, &k->artist) ||
        PADD(l, t->album, &k->album) || PADD(l, t->genre, &k->genre) || PADD(l, t->key, &k->key) ||
        PADD(l, t->analyze_path, &k->anlz)) { c->oom = 1; return 1; }
    k->id = t->id; k->bpm_x100 = t->bpm_x100; k->secs = t->duration_seconds; k->rating = t->rating; k->color = t->color_id;
    l->n++;
    if (c->sample < 2) {                    /* two examples, so the log shows what the fields look like */
        c->sample++;
        rrm_log("BROWSE_DB   sample id=%u bpm=%u.%02u key='%.*s' %us rating=%u color=%u rate=%u kbps=%u title='%.*s' artist='%.*s' album='%.*s' art='%.*s' path='%.*s'",
                t->id, t->bpm_x100 / 100, t->bpm_x100 % 100, (int)t->key.len, t->key.data, t->duration_seconds, t->rating,
                t->color_id, t->sample_rate, t->bitrate, (int)(t->title.len > 60 ? 60 : t->title.len), t->title.data,
                (int)(t->artist.len > 40 ? 40 : t->artist.len), t->artist.data, (int)(t->album.len > 40 ? 40 : t->album.len), t->album.data,
                (int)(t->artwork_path.len > 60 ? 60 : t->artwork_path.len), t->artwork_path.data,
                (int)(t->file_path.len > 120 ? 120 : t->file_path.len), t->file_path.data);
    }
    return 0;
}
static int count_fn(void *u, const pdb_playlist *p) { uint32_t *c = u; c[p->is_folder ? 1 : 0]++; return 0; }

/* playlist tree, collected first (pdb calls are not reentrant), entries after */
struct plcol { struct lib *l; uint32_t cap; int oom; uint32_t cnt[2]; };
static int on_playlist(void *u, const pdb_playlist *p)
{
    struct plcol *c = u; struct lib *l = c->l;
    c->cnt[p->is_folder ? 1 : 0]++;
    if (grow((void **)&l->pl, &c->cap, l->np + 1, sizeof *l->pl)) { c->oom = 1; return 1; }
    struct pls *q = &l->pl[l->np];
    memset(q, 0, sizeof *q);
    if (PADD(l, p->name, &q->name)) { c->oom = 1; return 1; }
    q->id = p->id; q->parent = p->parent_id; q->order = p->sort_order; q->folder = p->is_folder ? 1 : 0;
    l->np++;
    return 0;
}

/* sorting: qsort with a context in a static (only the worker thread sorts) */
static const struct lib *s_l;
static int cmp_id(const void *a, const void *b)
{ uint32_t x = s_l->t[*(const uint32_t *)a].id, y = s_l->t[*(const uint32_t *)b].id; return x < y ? -1 : x > y; }
static int cmp_pl(const void *a, const void *b)
{
    const struct pls *x = a, *y = b;
    if (x->parent != y->parent) return x->parent < y->parent ? -1 : 1;
    if (x->order != y->order) return x->order < y->order ? -1 : 1;
    return x->id < y->id ? -1 : x->id > y->id;
}
static int cmp_ent(const void *a, const void *b)
{ const pdb_entry *x = a, *y = b; return x->sort_order < y->sort_order ? -1 : x->sort_order > y->sort_order ? 1 : (x->track_id > y->track_id) - (x->track_id < y->track_id); }

/* d30 step 10 (d): the stock browser's cursor row (rr108.h UIB_*: title text only, no id) */
static int utf16_to_utf8(const uint16_t *u, unsigned n, char *o, size_t cap)
{
    size_t k = 0;
    for (unsigned i = 0; i < n; i++) {
        uint32_t c = u[i];
        if (c >= 0xd800 && c < 0xdc00 && i + 1 < n && u[i + 1] >= 0xdc00 && u[i + 1] < 0xe000) c = 0x10000 + ((c - 0xd800) << 10) + (u[++i] - 0xdc00);
        else if (c >= 0xd800 && c < 0xe000) c = 0xfffd;
        if (!c) break;
        if (k + 4 >= cap) return -1;
        if (c < 0x80) o[k++] = (char)c;
        else if (c < 0x800) { o[k++] = (char)(0xc0 | c >> 6); o[k++] = (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) { o[k++] = (char)(0xe0 | c >> 12); o[k++] = (char)(0x80 | (c >> 6 & 63)); o[k++] = (char)(0x80 | (c & 63)); }
        else { o[k++] = (char)(0xf0 | c >> 18); o[k++] = (char)(0x80 | (c >> 12 & 63)); o[k++] = (char)(0x80 | (c >> 6 & 63)); o[k++] = (char)(0x80 | (c & 63)); }
    }
    o[k] = 0;
    return 0;
}
int rrm_brw_stock_stems(void)
{
    static char last[UIB_LINE_TEXT_MAX * 4]; static int last_kind = -1, last_res; static unsigned last_gen;
    uint32_t mode, dev, list, cur, w;
    if (rrp_peek_word(UI_BROWSE, &mode) || mode != UIB_MODE_LIST) return -1;
    if (rrp_peek_word(UI_BROWSE + 4, &dev) || rrp_peek_word(UI_BROWSE + UIB_ACTIVE_LIST, &list) || list > 1 ||
        rrp_peek_word(UI_BROWSE + UIB_CURSOR + 4 * list, &cur) || cur >= UIB_ROWS) return 0;
    if (!rrm_cfg_on("stems", 0)) return 0;
    int kind = dev == 3 ? 2 : dev == 2 ? 3 : 0;             /* uiBrowse device 3 = USB1 (music_id kind 2), 2 = USB2 */
    if (!kind) return 0;
    uint32_t line = UIB_LINES + list * UIB_LIST_STRIDE + (cur + 1) * UIB_LINE_STRIDE;
    if (rrp_peek_word(line, &w) || !((w >> (8 * UIB_LINE_FLAGS)) & UIB_LINE_TRACK)) return 0;
    uint32_t lw; uint16_t u[UIB_LINE_TEXT_MAX];
    if (rrp_peek_word(line + UIB_LINE_LEN, &lw)) return 0;
    unsigned n = lw & 0xffff;
    if (!n || n > UIB_LINE_TEXT_MAX || rrp_peek(line + UIB_LINE_TEXT, u, n * 2)) return 0;
    char t[UIB_LINE_TEXT_MAX * 4];
    if (utf16_to_utf8(u, n, t, sizeof t)) return 0;
    if (kind == last_kind && g_lib_gen == last_gen && !strcmp(t, last)) return last_res;
    int has = 0, other = 0;
    pthread_mutex_lock(&g_lib_mx);
    for (int i = 0; i < MAX_LIBS; i++) {
        const struct lib *l = g_lib[i];
        if (!l || l->kind != kind || !l->nstems) continue;
        for (uint32_t k = 0; k < l->n; k++)
            if (!strcmp(l->pool + l->t[k].title, t)) { if (brw_lib_has_stems(l, l->t[k].id)) has++; else other++; }
    }
    pthread_mutex_unlock(&g_lib_mx);
    last_res = has && !other;
    snprintf(last, sizeof last, "%s", t); last_kind = kind; last_gen = g_lib_gen;
    return last_res;
}

int brw_lib_has_stems(const struct lib *l, uint32_t id)
{
    uint32_t lo = 0, hi = l ? l->nstems : 0;
    while (lo < hi) { uint32_t m = (lo + hi) / 2; if (l->stems[m] < id) lo = m + 1; else hi = m; }
    return l && lo < l->nstems && l->stems[lo] == id;
}

int brw_lib_find(const struct lib *l, uint32_t id)
{
    if (!l || !l->by_id) return -1;
    uint32_t lo = 0, hi = l->n;
    while (lo < hi) {
        uint32_t m = (lo + hi) / 2, v = l->t[l->by_id[m]].id;
        if (v == id) return (int)l->by_id[m];
        if (v < id) lo = m + 1; else hi = m;
    }
    return -1;
}

/* the browser's views: title order, artists, playlist tree with its entries. 0 = ok */
static int build_views(pdb *db, struct lib *l, uint32_t *n_ent, uint32_t *n_missing)
{
    *n_ent = *n_missing = 0;
    l->by_id = malloc((size_t)l->n * 4); l->by_title = malloc((size_t)l->n * 4); l->art_trk = malloc((size_t)l->n * 4);
    if (!l->by_id || !l->by_title || !l->art_trk) return -1;
    for (uint32_t i = 0; i < l->n; i++) l->by_id[i] = i;
    s_l = l; qsort(l->by_id, l->n, 4, cmp_id);

    size_t mk = pdb_mark(db);
    pdb_index ix;
    uint32_t k = 0;
    if (pdb_build_index(db, PDB_TRACK, &ix) == PDB_OK)
        for (size_t i = 0; i < ix.count && k < l->n; i++) { int t = brw_lib_find(l, ix.entries[i].track_id); if (t >= 0) l->by_title[k++] = (uint32_t)t; }
    if (k != l->n) { for (uint32_t i = 0; i < l->n; i++) l->by_title[i] = i; }      /* index failed: export order */
    pdb_reset(db, mk);

    uint32_t acap = 0; k = 0;
    if (pdb_build_index(db, PDB_ARTIST, &ix) == PDB_OK)
        for (size_t i = 0; i < ix.count && k < l->n; i++) {
            int t = brw_lib_find(l, ix.entries[i].track_id);
            if (t < 0) continue;
            if (!l->na || l->art[l->na - 1].gid != ix.entries[i].group_id) {
                if (grow((void **)&l->art, &acap, l->na + 1, sizeof *l->art)) { pdb_reset(db, mk); return -1; }
                struct grp *g = &l->art[l->na++];
                g->gid = ix.entries[i].group_id; g->first = k; g->cnt = 0;
                if (pool_add(l, ix.entries[i].name.data, ix.entries[i].name.len, &g->name)) { pdb_reset(db, mk); return -1; }
            }
            l->art_trk[k++] = (uint32_t)t; l->art[l->na - 1].cnt++;
        }
    pdb_reset(db, mk);

    if (l->np) qsort(l->pl, l->np, sizeof *l->pl, cmp_pl);
    uint32_t ecap = 0;
    for (uint32_t i = 0; i < l->np; i++) {
        struct pls *p = &l->pl[i];
        for (uint32_t j = 0; j < l->np; j++) if (l->pl[j].parent == p->id && p->folder) p->kids++;
        p->first = *n_ent; p->cnt = 0;
        if (p->folder) continue;
        const pdb_entry *e; size_t ne;
        mk = pdb_mark(db);
        if (pdb_playlist_entries(db, p->id, 0, &e, &ne) == PDB_OK && ne) {
            pdb_entry *tmp = malloc(ne * sizeof *tmp);
            if (!tmp || grow((void **)&l->pl_trk, &ecap, *n_ent + (uint32_t)ne, 4)) { free(tmp); pdb_reset(db, mk); return -1; }
            memcpy(tmp, e, ne * sizeof *tmp);
            qsort(tmp, ne, sizeof *tmp, cmp_ent);
            for (size_t q = 0; q < ne; q++) {
                int t = brw_lib_find(l, tmp[q].track_id);
                if (t < 0) { (*n_missing)++; continue; }
                l->pl_trk[(*n_ent)++] = (uint32_t)t; p->cnt++;
            }
            free(tmp);
        }
        pdb_reset(db, mk);
    }
    return 0;
}

/* NULL = could not read or parse (logged); *changed = the file changed while being read */
static struct lib *lib_load(const char *dir, const char *file, const struct rrp_fst *st, int *changed)
{
    long t0 = rrm_now_ms();
    *changed = 0;
    if (st->size <= 0 || st->size > (64 << 20)) { rrm_log("BROWSE_DB %s: size %lld refused", file, (long long)st->size); return NULL; }
    uint8_t *img = malloc((size_t)st->size);
    struct lib *l = calloc(1, sizeof *l);
    void *arena = malloc(ARENA);
    int fd = open(file, O_RDONLY);
    if (!img || !l || !arena || fd < 0) {
        rrm_log("BROWSE_DB %s: cannot read (%s)", file, fd < 0 ? "open failed" : "no memory");
        if (fd >= 0) close(fd);
        free(img); free(arena); lib_free(l); return NULL;
    }
    size_t got = 0;
    while (got < (size_t)st->size) {
        ssize_t k = pread(fd, img + got, (size_t)st->size - got, (off_t)got);
        if (k <= 0) break;
        got += (size_t)k;
    }
    close(fd);                                   /* never hold the stick */
    long t_read = rrm_now_ms() - t0;
    struct rrp_fst after;
    if (got != (size_t)st->size || rrp_file_stat(file, &after) || after.size != st->size || after.mtime != st->mtime || after.ino != st->ino) {
        *changed = 1;
        rrm_log("BROWSE_DB %s: changed or short while reading (%zu of %lld bytes) -- will read again", file, got, (long long)st->size);
        free(img); free(arena); lib_free(l); return NULL;
    }
    cpy(l->dir, sizeof l->dir, dir); cpy(l->file, sizeof l->file, file); l->st = *st; l->kind = rrp_media_kind(dir);
    struct mem m = { img, got }; pdb *db = NULL;
    int rc = pdb_open(&db, mem_fn, &m, (uint64_t)got, arena, ARENA);
    struct collect c = { l, 0, 0, 0 };
    struct plcol pc = { l, 0, 0, { 0, 0 } };
    uint32_t hi[2] = { 0, 0 }, ne = 0, nmiss = 0;
    int rt = -99, rp = -99, rh = -99, rv = -99;
    if (rc == PDB_OK) {
        rt = pdb_each_track(db, on_track, &c);
        rp = pdb_each_playlist(db, on_playlist, &pc);
        rh = pdb_each_history(db, count_fn, hi);
        if (!c.oom && !pc.oom && l->n) rv = build_views(db, l, &ne, &nmiss);
    }
    pdb_stats s = db ? pdb_get_stats(db) : (pdb_stats){ 0, 0, 0, 0 };
    size_t mem = db ? pdb_memory_used(db) : 0;
    free(arena);
    size_t ours = l->used + (size_t)l->n * (sizeof *l->t + 12) + (size_t)l->na * sizeof *l->art + (size_t)l->np * sizeof *l->pl + (size_t)ne * 4;
    rrm_log("BROWSE_DB %s: %ld bytes, device kind %d, open rc=%d, tracks %u (rc=%d%s), playlists %u + folders %u (rc=%d), histories %u (rc=%d), "
            "corrupt pages %llu, io errors %llu, reader %zu bytes, our table %zu KB, read %ld ms, total %ld ms",
            file, (long)st->size, l->kind, rc, l->n, rt, c.oom || pc.oom ? " NO MEMORY" : "", pc.cnt[0], pc.cnt[1], rp, hi[0] + hi[1], rh,
            (unsigned long long)s.corrupt_pages, (unsigned long long)s.io_errors, mem, ours / 1024, t_read, rrm_now_ms() - t0);
    rrm_log("BROWSE_VIEW %s: %u artists, %u playlist entries (%u not in the track table), views rc=%d", file, l->na, ne, nmiss, rv);
    free(img);
    if (rc != PDB_OK || !l->n || c.oom || pc.oom || rv != 0) { lib_free(l); return NULL; }
    return l;
}

static int lib_put(const char *file, struct lib *l)             /* replace or add; frees the old one. 1 = stored */
{
    struct lib *old = NULL;
    pthread_mutex_lock(&g_lib_mx);
    int slot = -1;
    for (int i = 0; i < MAX_LIBS; i++) if (g_lib[i] && !strcmp(g_lib[i]->file, file)) slot = i;
    if (slot < 0) for (int i = 0; i < MAX_LIBS; i++) if (!g_lib[i]) { slot = i; break; }
    if (slot >= 0) { old = g_lib[slot]; g_lib[slot] = l; l = NULL; g_lib_gen++; }
    pthread_mutex_unlock(&g_lib_mx);
    int stored = l == NULL;
    lib_free(old); lib_free(l);
    return stored;
}

/* the stick scan (platform/media.c) calls these from the worker */
static char g_found[RRP_MEDIA_MAX][512];      /* d35: stick roots with an export this scan (under g_lib_mx) */
static int g_nfound;
static int g_scanned;                         /* d39: the first stick scan is done (under g_lib_mx) */
static void on_found(const struct rrp_export *e, int nf)           /* gone: drop the library */
{
    pthread_mutex_lock(&g_lib_mx);
    g_nfound = 0;
    for (int j = 0; j < nf && g_nfound < RRP_MEDIA_MAX; j++) memcpy(g_found[g_nfound++], e[j].dir, sizeof g_found[0]);
    g_scanned = 1;
    pthread_mutex_unlock(&g_lib_mx);
    for (int i = 0; i < MAX_LIBS; i++) {
        struct lib *l = g_lib[i];
        if (!l) continue;
        int there = 0;
        for (int j = 0; j < nf; j++) if (!strcmp(e[j].file, l->file)) there = 1;
        if (!there) {
            rrm_log("BROWSE_DB %s: gone -- dropped", l->file);
            pthread_mutex_lock(&g_lib_mx); g_lib[i] = NULL; g_lib_gen++; pthread_mutex_unlock(&g_lib_mx);
            lib_free(l);
        }
    }
}
static int on_current(const char *file, const struct rrp_fst *st)
{
    int current = 0;
    pthread_mutex_lock(&g_lib_mx);
    for (int i = 0; i < MAX_LIBS; i++) if (g_lib[i] && !strcmp(g_lib[i]->file, file) && rrp_fst_same(&g_lib[i]->st, st)) current = 1;
    pthread_mutex_unlock(&g_lib_mx);
    return current;
}
static int on_load(const char *dir, const char *file, const struct rrp_fst *st, int *changed)
{
    struct lib *l = lib_load(dir, file, st, changed);
    if (!l) return 0;
    lib_put(file, l);
    return 1;
}
static const rrp_media_client MEDIA = { on_found, on_current, on_load };

/* ------------------------------- for the menu ------------------------------ */
int rrm_browse_tracks(void)
{
    int n = 0;
    pthread_mutex_lock(&g_lib_mx);
    for (int i = 0; i < MAX_LIBS; i++) if (g_lib[i] && g_lib[i]->kind) n += (int)g_lib[i]->n;
    pthread_mutex_unlock(&g_lib_mx);
    return n;
}
static volatile int g_running;
int rrm_browse_running(void) { return g_running; }

/* d30 step 10 (d): with stems = on, each library gets the track ids its stick's
 * CDJMODS/index.json lists (the stems mark in both browsers); with it off, they go. Every 2 s
 * (a setting change applies at the next mod stick insert, a library read at once). An index.json that is
 * there but could not be read is tried again (3 times, 10 s apart: the stick is busiest right after the
 * insert), so one read error does not cost the marks until the next insert. */
#define STEMS_TRIES 3
#define STEMS_AGAIN_MS 10000
static void stems_follow(long now)
{
    static long last;
    if (now - last < 2000) return;
    last = now;
    int want = rrm_cfg_on("stems", 0);
    for (int i = 0; i < MAX_LIBS; i++) {
        char dir[512]; struct lib *l;
        pthread_mutex_lock(&g_lib_mx);
        l = g_lib[i];
        int need = l && want != l->stems_read && (!want || now >= l->stems_at);
        if (need) memcpy(dir, l->dir, sizeof dir);
        pthread_mutex_unlock(&g_lib_mx);
        if (!need) continue;
        uint32_t *ids = NULL, n = 0; int sr = 0;
        if (want) sr = stm_index_ids(dir, &ids, &n);
        uint32_t marked = 0; int again = 0;
        pthread_mutex_lock(&g_lib_mx);
        if (g_lib[i] == l) {
            again = want && sr < 0 && l->stems_tries < STEMS_TRIES;
            if (again) { l->stems_tries++; l->stems_at = now + STEMS_AGAIN_MS; }
            else { l->stems_read = want; if (!want) { l->stems_tries = 0; l->stems_at = 0; } }
            free(l->stems); l->stems = ids; l->nstems = n; ids = NULL;
            if (want) for (uint32_t k = 0; k < l->n; k++) marked += brw_lib_has_stems(l, l->t[k].id);
            g_lib_gen++;
        }
        pthread_mutex_unlock(&g_lib_mx);
        free(ids);
        if (want && sr) rrm_log("BROWSE_STEMS %s: %s", dir, sr > 0 ? "index.json read" : again ? "index.json refused, tried again in 10 s" : "index.json refused (no stems marks)");
        if (want && sr > 0) rrm_log("BROWSE_STEMS %s: %u tracks have a stems bank listed", dir, marked);
    }
}

/* d34: the analysis file of the track the deck reads (source = the reader's absolute path, e.g.
 * /media/usb1/sdb1/Contents/...): the library whose stick holds it, the track with that file path,
 * its analyze path from the export. 0 = found (out = absolute ANLZ0000.DAT path); -1 = the stick's
 * library is read but has no analyze path for it (folder track); -2 = no library of that stick
 * (yet: the stick was just inserted, or it has no export). Any thread. */
int rrm_browse_anlz(const char *source, char *out, size_t cap)
{
    int rc = -1, pending = 0;
    if (!source || !out || !cap) return -1;
    pthread_mutex_lock(&g_lib_mx);
    for (int i = 0; i < MAX_LIBS && rc; i++) {
        const struct lib *l = g_lib[i];
        if (!l) continue;
        size_t dl = strlen(l->dir);
        if (!dl || strncmp(source, l->dir, dl) || source[dl] != '/') continue;
        const char *rel = source + dl;                       /* "/Contents/..." as in the export */
        for (uint32_t k = 0; k < l->n; k++) {
            if (strcmp(l->pool + l->t[k].path, rel)) continue;
            const char *a = l->pool + l->t[k].anlz;
            if (a[0] == '/' && snprintf(out, cap, "%s%s", l->dir, a) < (int)cap) rc = 0;
            break;
        }
    }
    if (rc) {                                                /* d35: an export on that stick not read yet? */
        int have = 0;
        for (int i = 0; i < MAX_LIBS; i++) {
            const struct lib *l = g_lib[i]; size_t dl = l ? strlen(l->dir) : 0;
            if (dl && !strncmp(source, l->dir, dl) && source[dl] == '/') have = 1;
        }
        for (int j = 0; !have && j < g_nfound; j++) {
            size_t dl = strlen(g_found[j]);
            if (dl && !strncmp(source, g_found[j], dl) && source[dl] == '/') pending = 1;
        }
        /* d39 (d38c run 1: two decks loaded when the stick went in; deck 1's 3-band asked before the
         * first stick scan, got "no library", walked the index for 9.0 s; deck 2 asked later: 18 ms):
         * before the first scan nothing is known yet, so a load under the media root waits too */
        size_t ml = strlen(rrp_media_root());
        if (!have && !g_scanned && ml && !strncmp(source, rrp_media_root(), ml) && source[ml] == '/') pending = 1;
    }
    pthread_mutex_unlock(&g_lib_mx);
    return rc && pending ? -2 : rc;
}

/* --------------------------------- module --------------------------------- */
static void *worker(void *arg)
{
    (void)arg;
    rrm_thread_tag("brw", "rrm-brw");                /* CPU log */
    rrm_thread_io_low();                             /* d30 step 12: the player reads a new stick first */
    rrm_thread_background("BROWSE");                /* d33: library reads only in cpu1's idle time */
    long last_scan = 0;
    for (;;) {
        long now = rrm_now_ms();
        if (now - last_scan >= 1000) { rrp_media_scan(&MEDIA); last_scan = rrm_now_ms(); }
        probe_decks_tick();
        probe_ui_tick();
        rrp_load_tick();
        probe_shot_tick();
        stems_follow(now);
        usleep(200 * 1000);
    }
    return NULL;
}

static int browse_init(void)
{
    if (!rrm_cfg_on("browse", 0)) return 0;                  /* d22: only "browse = on" starts it (before, any value did) */
    char m[128];
    if (rrm_cfg("browse_media", m, sizeof m) && m[0] == '/') rrp_media_set_root(m);
    if (rrm_cfg("browse_settle_ms", m, sizeof m)) {          /* bench; digits only (atol would bind to a glibc 2.38 symbol) */
        long v = 0; for (const char *q = m; *q >= '0' && *q <= '9' && v < 100000; q++) v = v * 10 + (*q - '0');
        if (v >= 100 && v <= 60000) rrp_media_set_settle(v);
    }
    pthread_t th; pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &at, worker, NULL) != 0) { rrm_log("BROWSE worker failed"); return -1; }
    g_running = 1;
    rrm_log("BROWSE on: libraries under %s (read only), deck load records, browser state; MODS browser and Screenshot in the MODS menu", rrp_media_root());
    return 0;
}

const rrm_module rrm_mod_browse = { "browse", 0, browse_init, NULL, 0 };
