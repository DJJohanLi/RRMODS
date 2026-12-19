/* library_host.c -- RRMODS Studio: the sticks. RRMODS' browse.c, browser.c,
 * probe.c and wave.c run unchanged; this file answers what they ask of a
 * stick: which exports are there (platform/media.h), what export.pdb holds
 * (XZ Mods' pdb.h), each track's analysis and which tracks have stems.
 *
 * JavaScript describes each stick once, before boot (sim/browser-library.js):
 *   studio_lib_begin(kind)                              2 = USB1, 3 = USB2
 *   studio_lib_track(id, bpm_x100, secs, rating, color), then for its texts:
 *     write UTF-8 to studio_lib_str(), studio_lib_track_text(field)
 *     (0 title, 1 artist, 2 album, 3 genre, 4 key, 5 path)
 *   studio_lib_playlist(id, parent, order, folder)      named by studio_lib_str()
 *   studio_lib_entry(playlist, track, order), studio_lib_stem(track)
 * All of it is Studio's own sample data: no rekordbox file is read.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
#include "player.h"
#include "../../source/src/platform/media.h"
#include "ui/layered_wave.h"
#include "ui/layered_wave_source.h"
/* XZ Mods' pdb reader (MIT) is used for its sort order only (index_compare):
 * its public functions, which parse a file, are answered below instead. */
#define pdb_open xz_pdb_open
#define pdb_each_track xz_pdb_each_track
#define pdb_each_playlist xz_pdb_each_playlist
#define pdb_each_history xz_pdb_each_history
#define pdb_playlist_entries xz_pdb_playlist_entries
#define pdb_build_index xz_pdb_build_index
#define pdb_search xz_pdb_search
#define pdb_mark xz_pdb_mark
#define pdb_reset xz_pdb_reset
#define pdb_memory_used xz_pdb_memory_used
#define pdb_get_stats xz_pdb_get_stats
#include "pdb/pdb.c"
#undef pdb_open
#undef pdb_each_track
#undef pdb_each_playlist
#undef pdb_each_history
#undef pdb_playlist_entries
#undef pdb_build_index
#undef pdb_search
#undef pdb_mark
#undef pdb_reset
#undef pdb_memory_used
#undef pdb_get_stats

#define N_TRACKS 256
#define N_LISTS 64
#define N_ENTRIES 1024
enum { TITLE, ARTIST, ALBUM, GENRE, KEY, PATH, N_TEXT };
typedef struct { uint32_t id, bpm_x100; int secs, rating, color, stems; const char *text[N_TEXT]; } track;
typedef struct { uint32_t id, parent, order; int folder; const char *name; } list;
typedef struct { uint32_t list, track, order; } entry;
static struct stick { int there; track t[N_TRACKS]; list l[N_LISTS]; entry e[N_ENTRIES]; uint32_t nt, nl, ne; } g_stick[2];
static struct stick *g_to;                         /* being described */
static char g_text[1024], g_pool[65536];
static size_t g_pooled;

static const char *keep(void)
{
    size_t n = strlen(g_text) + 1;
    if (g_pooled + n > sizeof g_pool) return "";
    char *at = g_pool + g_pooled;
    memcpy(at, g_text, n);
    g_pooled += n;
    return at;
}
EXPORT(studio_lib_str) char *studio_lib_str(void) { g_text[sizeof g_text - 1] = 0; return g_text; }
EXPORT(studio_lib_str_cap) unsigned studio_lib_str_cap(void) { return sizeof g_text; }
EXPORT(studio_lib_begin) int studio_lib_begin(int kind)
{
    if (kind != 2 && kind != 3) return -1;
    g_to = &g_stick[kind - 2];
    memset(g_to, 0, sizeof *g_to);
    g_to->there = 1;
    return 0;
}
EXPORT(studio_lib_track) int studio_lib_track(uint32_t id, uint32_t bpm_x100, int secs, int rating, int color)
{
    if (!g_to || g_to->nt == N_TRACKS) return -1;
    g_to->t[g_to->nt] = (track){ id, bpm_x100, secs, rating, color, 0, { "", "", "", "", "", "" } };
    return (int)g_to->nt++;
}
EXPORT(studio_lib_track_text) int studio_lib_track_text(int field)
{
    if (!g_to || !g_to->nt || field < 0 || field >= N_TEXT) return -1;
    g_to->t[g_to->nt - 1].text[field] = keep();
    return 0;
}
EXPORT(studio_lib_playlist) int studio_lib_playlist(uint32_t id, uint32_t parent, uint32_t order, int folder)
{
    if (!g_to || g_to->nl == N_LISTS) return -1;
    g_to->l[g_to->nl++] = (list){ id, parent, order, !!folder, keep() };
    return 0;
}
EXPORT(studio_lib_entry) int studio_lib_entry(uint32_t playlist, uint32_t id, uint32_t order)
{
    if (!g_to || g_to->ne == N_ENTRIES) return -1;
    g_to->e[g_to->ne++] = (entry){ playlist, id, order };
    return 0;
}
EXPORT(studio_lib_stem) int studio_lib_stem(uint32_t id)
{
    for (uint32_t i = 0; g_to && i < g_to->nt; i++) if (g_to->t[i].id == id) g_to->t[i].stems = 1;
    return 0;
}
/* The stick goes out or in (browse.c notices at its next scan, within a second). */
EXPORT(studio_lib_present) void studio_lib_present(int kind, int there) { if (kind == 2 || kind == 3) g_stick[kind - 2].there = there && g_stick[kind - 2].nt; }

static const track *find(int kind, uint32_t id)
{
    if (kind != 2 && kind != 3) return NULL;
    for (uint32_t i = 0; i < g_stick[kind - 2].nt; i++) if (g_stick[kind - 2].t[i].id == id) return &g_stick[kind - 2].t[i];
    return NULL;
}
const char *sim_track_key(int kind, uint32_t id) { const track *t = find(kind, id); return t ? t->text[KEY] : ""; }
int sim_track_stems(int kind, uint32_t id) { const track *t = find(kind, id); return t && t->stems; }
static void mount(int kind, char *out, size_t n) { snprintf(out, n, "/media/usb%d/sample", kind - 1); }
int sim_track_path(int kind, uint32_t id, char *out, size_t n)
{
    const track *t = find(kind, id);
    char dir[64];
    if (!t) { out[0] = 0; return -1; }
    mount(kind, dir, sizeof dir);
    snprintf(out, n, "%s%s%s", dir, t->text[PATH][0] == '/' ? "" : "/", t->text[PATH]);
    return 0;
}

/* ------------------------- platform/media.c's scan -------------------------- */
int rrp_media_kind(const char *dir) { return !strncmp(dir, "/media/usb1", 11) ? 2 : !strncmp(dir, "/media/usb2", 11) ? 3 : 0; }
const char *rrp_media_root(void) { return "/media"; }
int rrp_fst_same(const struct rrp_fst *a, const struct rrp_fst *b) { return a->size == b->size && a->ino == b->ino; }
/* export.pdb as the file the reader opens: one byte, its stick's number (the rows are above). */
static const char *const EXPORTS[2] = { "/media/usb1/sample/PIONEER/rekordbox/export.pdb", "/media/usb2/sample/PIONEER/rekordbox/export.pdb" };
int rrp_file_stat(const char *path, struct rrp_fst *o)
{
    for (int k = 0; k < 2; k++) if (g_stick[k].there && !strcmp(path, EXPORTS[k])) { *o = (struct rrp_fst){ 1, (uint64_t)k + 1, 1, 1 }; return 0; }
    return -1;
}
void rrp_media_scan(const rrp_media_client *c)
{
    static struct rrp_export found[2];
    int n = 0;
    for (int k = 0; k < 2; k++) {
        if (!g_stick[k].there) continue;
        mount(k + 2, found[n].dir, sizeof found[n].dir);
        snprintf(found[n].file, sizeof found[n].file, "%s", EXPORTS[k]);
        rrp_file_stat(found[n].file, &found[n].st);
        n++;
    }
    c->found(found, n);
    for (int i = 0; i < n; i++) {
        int changed = 0;
        if (!c->current(found[i].file, &found[i].st)) c->load(found[i].dir, found[i].file, &found[i].st, &changed);
    }
}
int stm_index_ids(const char *dir, uint32_t **ids, uint32_t *n);
int stm_index_ids(const char *dir, uint32_t **ids, uint32_t *n)         /* CDJMODS/index.json, sorted ids */
{
    int kind = rrp_media_kind(dir);
    *ids = NULL; *n = 0;
    if (!kind) return 0;
    const struct stick *s = &g_stick[kind - 2];
    uint32_t *out = malloc(s->nt * sizeof *out + 4), count = 0;
    if (!out) return -1;
    for (uint32_t i = 0; i < s->nt; i++) {
        if (!s->t[i].stems) continue;
        uint32_t at = count++;
        for (; at && out[at - 1] > s->t[i].id; at--) out[at] = out[at - 1];
        out[at] = s->t[i].id;
    }
    *ids = out; *n = count;
    return 1;
}

/* ------------------------------ the pdb reader ------------------------------- */
static struct stick *g_db;                         /* the open export; browse.c reads one at a time */
static pdb_index_entry g_index[N_TRACKS];
static pdb_entry g_rows[N_ENTRIES];
static pdb_text text(const char *s) { return (pdb_text){ s, strlen(s) }; }
static const char *analysis(const track *t)
{
    static char path[64];
    snprintf(path, sizeof path, "/PIONEER/USBANLZ/STUDIO/%08x/ANLZ0000.DAT", t->id);
    return path;
}
int pdb_open(pdb **out, pdb_read_fn read, void *user, uint64_t size, void *arena, size_t arena_size)
{
    (void)size; (void)arena_size;
    char which = 0;
    if (read(user, 0, &which, 1) || which < '1' || which > '2') return PDB_EFORMAT;
    g_db = &g_stick[which - '1'];
    *out = arena;
    return PDB_OK;
}
/* Artist ids: each new artist text gets the next one, an empty artist gets 0. */
static uint32_t artist_id(uint32_t i)
{
    uint32_t next = 0;
    for (uint32_t j = 0; j <= i; j++) {
        const char *name = g_db->t[j].text[ARTIST];
        uint32_t k = 0;
        while (k < j && strcmp(g_db->t[k].text[ARTIST], name)) k++;
        if (name[0] && k == j) next++;
        if (name[0] && !strcmp(name, g_db->t[i].text[ARTIST])) return next;
    }
    return 0;
}
int pdb_each_track(pdb *db, pdb_track_fn fn, void *user)
{
    (void)db;
    for (uint32_t i = 0; i < g_db->nt; i++) {
        const track *t = &g_db->t[i];
        pdb_track row;
        memset(&row, 0, sizeof row);
        row.id = t->id; row.artist_id = artist_id(i); row.bpm_x100 = t->bpm_x100; row.duration_seconds = (uint16_t)t->secs;
        row.rating = (uint8_t)t->rating; row.color_id = (uint8_t)t->color; row.sample_rate = 44100;
        row.title = text(t->text[TITLE]); row.artist = text(t->text[ARTIST]); row.album = text(t->text[ALBUM]);
        row.genre = text(t->text[GENRE]); row.key = text(t->text[KEY]); row.file_path = text(t->text[PATH]);
        row.label = row.color = row.artwork_path = row.date_added = text("");
        row.analyze_path = text(analysis(t));
        if (fn(user, &row)) return PDB_STOP;
    }
    return PDB_OK;
}
int pdb_each_playlist(pdb *db, pdb_playlist_fn fn, void *user)
{
    (void)db;
    for (uint32_t i = 0; i < g_db->nl; i++) {
        const list *l = &g_db->l[i];
        pdb_playlist row = { l->id, l->parent, l->order, l->folder, text(l->name) };
        if (fn(user, &row)) return PDB_STOP;
    }
    return PDB_OK;
}
int pdb_each_history(pdb *db, pdb_playlist_fn fn, void *user) { (void)db; (void)fn; (void)user; return PDB_OK; }
int pdb_playlist_entries(pdb *db, uint32_t id, int history, const pdb_entry **entries, size_t *count)
{
    (void)db;
    *count = 0; *entries = g_rows;
    for (uint32_t i = 0; !history && i < g_db->ne; i++) if (g_db->e[i].list == id) g_rows[(*count)++] = (pdb_entry){ g_db->e[i].track, g_db->e[i].order };
    return PDB_OK;
}
int pdb_build_index(pdb *db, pdb_category category, pdb_index *out)
{
    (void)db;
    for (uint32_t i = 0; i < g_db->nt; i++) {
        const track *t = &g_db->t[i];
        g_index[i] = (pdb_index_entry){ t->id, category == PDB_ARTIST ? artist_id(i) : t->id, text(t->text[category == PDB_ARTIST ? ARTIST : TITLE]), text(t->text[TITLE]) };
    }
    qsort(g_index, g_db->nt, sizeof *g_index, index_compare);
    *out = (pdb_index){ g_index, g_db->nt };
    return PDB_OK;
}
size_t pdb_mark(const pdb *db) { (void)db; return 0; }
int pdb_reset(pdb *db, size_t mark) { (void)db; (void)mark; return PDB_OK; }
size_t pdb_memory_used(const pdb *db) { (void)db; return 0; }
pdb_stats pdb_get_stats(const pdb *db) { (void)db; return (pdb_stats){ 0, 0, 0, 0 }; }

/* ------------------------ analysis files (3-band data) ------------------------ */
/* JavaScript gives each loaded deck's analysis: count entries of 3 bytes (low,
 * mid, high), like PWV7. A track on no deck has none to read. */
static struct { uint8_t *bands; uint32_t count, capacity, id; int kind; } g_wave[2];
EXPORT(studio_wave_bands) uint8_t *studio_wave_bands(int d, uint32_t count)
{
    if (d < 0 || d > 1) return NULL;
    g_wave[d].count = 0;
    if (count > g_wave[d].capacity) {
        free(g_wave[d].bands);
        g_wave[d].bands = malloc((size_t)count * 3);
        g_wave[d].capacity = g_wave[d].bands ? count : 0;
    }
    return g_wave[d].bands;
}
EXPORT(studio_wave_ready) void studio_wave_ready(int d, uint32_t count)      /* for the track now on deck d */
{
    if (d < 0 || d > 1 || count > g_wave[d].capacity) return;
    g_wave[d].count = count; g_wave[d].kind = sim_decks[d].kind; g_wave[d].id = sim_decks[d].id;
}
const uint8_t *sim_wave(int d, uint32_t *count) { *count = g_wave[d].count; return g_wave[d].bands; }
static int wave_of(int kind, uint32_t id) { for (int d = 0; d < 2; d++) if (g_wave[d].count && g_wave[d].kind == kind && g_wave[d].id == id) return d; return -1; }

/* Files on a stick, for host.c's open(): export.pdb, ANLZ0000.DAT (Studio's
 * holds only the track's path) and ANLZ0000.2EX (only the 3-band entries). */
int sim_stick_file(const char *path, const uint8_t **data, size_t *n)
{
    int kind = rrp_media_kind(path);
    const char *at = strstr(path, "/STUDIO/");
    if (!kind || !g_stick[kind - 2].there) return -1;
    if (!strcmp(path, EXPORTS[kind - 2])) { *data = (const uint8_t *)(kind == 2 ? "1" : "2"); *n = 1; return 0; }
    if (!at) return -1;
    uint32_t id = 0;
    for (at += 8; *at && *at != '/'; at++) id = id << 4 | (uint32_t)(*at <= '9' ? *at - '0' : *at - 'a' + 10);
    const track *t = find(kind, id);
    if (!t) return -1;
    if (!strcmp(at, "/ANLZ0000.DAT")) { *data = (const uint8_t *)t->text[PATH]; *n = strlen(t->text[PATH]); return 0; }
    int d = wave_of(kind, id);
    if (d < 0 || strcmp(at, "/ANLZ0000.2EX")) return -1;
    *data = g_wave[d].bands; *n = (size_t)g_wave[d].count * 3;
    return 0;
}
int xz_anlz_track_path(const uint8_t *file, size_t n, char *out, size_t capacity)
{
    if (n + 1 > capacity) return -1;
    memcpy(out, file, n); out[n] = 0;
    return 0;
}
int xz_anlz_section(const uint8_t *file, size_t n, const char tag[4], uint32_t size, size_t *entries, uint32_t *count)
{
    (void)file; (void)tag;
    *entries = 0; *count = (uint32_t)(n / size);
    return 0;
}
uint32_t xz_wave_normalization(const uint8_t *b, uint32_t count, unsigned kind)
{
    uint32_t most = 1;
    (void)kind;
    for (uint32_t i = 0; i < count; i++) { uint32_t sum = (uint32_t)b[3 * i] + b[3 * i + 1] + b[3 * i + 2]; if (sum > most) most = sum; }
    return most;
}
int xz_wave_load_three_band(const char *path, struct xz_wave_load *out)     /* browse off: found by the track's path */
{
    char at[600];
    for (int d = 0; d < 2; d++) {
        if (!g_wave[d].count || sim_track_path(g_wave[d].kind, g_wave[d].id, at, sizeof at) || strcmp(at, path)) continue;
        out->bands = malloc((size_t)g_wave[d].count * 3);
        if (!out->bands) return -1;
        memcpy(out->bands, g_wave[d].bands, (size_t)g_wave[d].count * 3);
        out->count = g_wave[d].count; out->kind = XZ_LAYERED_THREE_BAND;
        out->normalization = xz_wave_normalization(out->bands, out->count, out->kind);
        return 0;
    }
    return -1;
}
void xz_wave_load_free(struct xz_wave_load *l) { free(l->bands); memset(l, 0, sizeof *l); }
int xz_wave_index_prepare(const char *root, size_t *entries) { (void)root; *entries = 0; return 1; }
void xz_wave_index_drop(const char *root) { (void)root; }
