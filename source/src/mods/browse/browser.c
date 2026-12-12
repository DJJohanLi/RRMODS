/* browser.c -- XDJ-RR Mods: the MODS browser (d18, read only).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * An XZ-style "modern" library browser on the RR's own screen, drawn by the
 * menu module on fb1 (800 x 310 from the top-left corner, opaque, so the deck
 * strip below stays visible). Opened with BROWSE when the MODS menu's
 * "Browser" is set to MODS. Everything here runs on the menu thread.
 *
 * Levels: source (USB1 / USB2) -> category (TRACK, PLAYLIST, ARTIST) ->
 * list (playlist folders and playlists, or artists) -> tracks.
 * Columns: TITLE | ARTIST | BPM | KEY | TIME, and "1" / "2" in front of a
 * track that is on deck 1 / 2.
 *
 * Data: the library snapshots made by browse.c (browse_int.h). The current
 * list is copied out under g_lib_mx (titles turned into the font's Latin-1;
 * anything else shows as '?'), so drawing and loading need no lock. When a
 * library is re-read (the player rewrites export.pdb after each load) the list
 * is built again and the cursor stays on the same item by id; if the playlist
 * or artist is gone, the view steps up a level.
 *
 * Loading: LOAD 1 / 2 on a track loads it through the player's own
 * load-by-id path (platform/decks.c rrp_load_id, proven in d17), so the player's own
 * checks (playing deck, LOAD LOCK) still apply and show their stock message.
 */
#include "browse_int.h"
#include "ui/pixel_font.h"              /* XZ Mods, build/xz (third_party/xz) */

enum { L_SRC, L_CAT, L_LIST, L_TRK };
enum { C_TRACK, C_PLAYLIST, C_ARTIST, C_N };
static const char *const CAT_NAME[C_N] = { "TRACK", "PLAYLIST", "ARTIST" };
enum { I_SRC, I_CAT, I_FOLDER, I_PLAYLIST, I_ARTIST, I_TRACK };

#define MAXFOLD 8
static struct {
    int opened;                      /* opened at least once (keep the place between opens) */
    int lvl, src, cat;               /* src = device kind 2 / 3 */
    uint32_t fold[MAXFOLD]; int nfold;           /* playlist folder path (ids) */
    char crumb[MAXFOLD][28];         /* their names (Latin-1) */
    uint32_t ctx; char ctxname[28];  /* tracks of: playlist id / artist group id (TRACK: 0) */
    int cur, top;
} V;

struct item {
    uint8_t type;
    uint32_t key;                    /* src kind / category / playlist id / artist id / track id */
    uint32_t name, artist;           /* offsets into g_sp (Latin-1) */
    uint32_t bpm_x100, cnt;          /* cnt: tracks or children */
    uint16_t secs;
    char keyt[6];
    uint8_t stems;                   /* d30 step 10 (d): the stick's CDJMODS/index.json lists the track */
};
static struct item *g_it; static uint32_t g_nit, g_itcap;
static char *g_sp; static size_t g_spu, g_spc;
static unsigned g_seen_gen; static int g_seen_keys = -1;
static char g_msg[48]; static long g_msg_ms; static uint16_t g_msg_c;
static uint32_t g_mark[2]; static int g_mark_kind[2];   /* deck 1/2: id loaded (kind 0 = none) */
static long g_mark_ms;
static int g_dirty;

/* ------------------------------- strings ---------------------------------- */
/* UTF-8 -> the pixel font's Latin-1 (0xC0..0xFF fold to their base letter); else '?' */
static int sp_add(const char *u8, size_t n)
{
    if (g_spu + n + 1 > g_spc) {
        size_t c = g_spc ? g_spc * 2 : 65536;
        while (c < g_spu + n + 1) c *= 2;
        char *p = realloc(g_sp, c);
        if (!p) return 0;
        g_sp = p; g_spc = c;
    }
    size_t at = g_spu, o = at;
    const unsigned char *s = (const unsigned char *)u8, *e = s + n;
    while (s < e && *s) {
        unsigned cp; int k;
        if (*s < 0x80) { cp = *s; k = 1; }
        else if ((*s & 0xe0) == 0xc0) { cp = *s & 31; k = 2; }
        else if ((*s & 0xf0) == 0xe0) { cp = *s & 15; k = 3; }
        else if ((*s & 0xf8) == 0xf0) { cp = 0x110000; k = 4; }
        else { cp = '?'; k = 1; }
        for (int i = 1; i < k; i++) { if (s + i >= e || (s[i] & 0xc0) != 0x80) { cp = '?'; k = i; break; } if (cp < 0x110000) cp = cp << 6 | (s[i] & 63); }
        s += k;
        g_sp[o++] = (char)(cp < 32 ? ' ' : cp < 0x7f ? cp : cp >= 0xc0 && cp <= 0xff ? cp : '?');
    }
    g_sp[o++] = 0;
    g_spu = o;
    return (int)at;
}
/* ------------------------------- the list --------------------------------- */
static struct item *it_new(int type, uint32_t key)
{
    if (g_nit + 1 > g_itcap) {
        uint32_t c = g_itcap ? g_itcap * 2 : 256;
        struct item *p = realloc(g_it, c * sizeof *p);
        if (!p) return NULL;
        g_it = p; g_itcap = c;
    }
    struct item *it = &g_it[g_nit++];
    memset(it, 0, sizeof *it);
    it->type = (uint8_t)type; it->key = key;
    return it;
}
static void add_track(const struct lib *l, uint32_t ti)
{
    const struct trk *t = &l->t[ti];
    struct item *it = it_new(I_TRACK, t->id);
    if (!it) return;
    it->name = (uint32_t)sp_add(l->pool + t->title, strlen(l->pool + t->title));
    it->artist = (uint32_t)sp_add(l->pool + t->artist, strlen(l->pool + t->artist));
    it->bpm_x100 = t->bpm_x100; it->secs = t->secs;
    it->stems = (uint8_t)brw_lib_has_stems(l, t->id);
    rrm_keys_text(l->pool + t->key, it->keyt, sizeof it->keyt);
}
static const struct lib *lib_of(int kind)
{
    for (int i = 0; i < MAX_LIBS; i++) if (g_lib[i] && g_lib[i]->kind == kind) return g_lib[i];
    return NULL;
}
static const struct pls *pl_find(const struct lib *l, uint32_t id)
{
    for (uint32_t i = 0; i < l->np; i++) if (l->pl[i].id == id) return &l->pl[i];
    return NULL;
}

/* build the current level's list; keep the cursor on item `want` when it is still there */
static void rebuild(int have_want, uint32_t want)
{
    g_nit = 0; g_spu = 0;
    pthread_mutex_lock(&g_lib_mx);
    g_seen_gen = g_lib_gen;
    int k; rrm_keys_info(&k); g_seen_keys = k;
    const struct lib *l = V.lvl > L_SRC ? lib_of(V.src) : NULL;
    if (V.lvl > L_SRC && !l) { V.lvl = L_SRC; have_want = 1; want = (uint32_t)V.src; }      /* stick gone */
    for (int again = 1; again; ) {
        again = 0;
        if (V.lvl == L_LIST && V.cat == C_PLAYLIST)                  /* folders still there? */
            while (V.nfold && !pl_find(l, V.fold[V.nfold - 1])) { V.nfold--; have_want = 0; }
        if (V.lvl == L_TRK && V.cat != C_TRACK) {                    /* playlist / artist still there? */
            int ok = 0;
            if (V.cat == C_PLAYLIST) { const struct pls *p = pl_find(l, V.ctx); ok = p && !p->folder; }
            else for (uint32_t i = 0; i < l->na; i++) if (l->art[i].gid == V.ctx) ok = 1;
            if (!ok) { V.lvl = L_LIST; have_want = 1; want = V.ctx; again = 1; }
        }
    }
    switch (V.lvl) {
    case L_SRC:
        for (int kind = 2; kind <= 3; kind++) {
            const struct lib *s = lib_of(kind);
            if (!s) continue;
            struct item *it = it_new(I_SRC, (uint32_t)kind);
            if (it) { it->name = (uint32_t)sp_add(kind == 2 ? "USB1" : "USB2", 4); it->cnt = s->n; }
        }
        break;
    case L_CAT:
        for (int c = 0; c < C_N; c++) {
            struct item *it = it_new(I_CAT, (uint32_t)c);
            if (!it) break;
            it->name = (uint32_t)sp_add(CAT_NAME[c], strlen(CAT_NAME[c]));
            if (c == C_TRACK) it->cnt = l->n;
            else if (c == C_ARTIST) it->cnt = l->na;
            else for (uint32_t i = 0; i < l->np; i++) it->cnt += !l->pl[i].folder;
        }
        break;
    case L_LIST:
        if (V.cat == C_PLAYLIST) {
            uint32_t parent = V.nfold ? V.fold[V.nfold - 1] : 0;
            for (uint32_t i = 0; i < l->np; i++) {
                const struct pls *p = &l->pl[i];
                if (p->parent != parent) continue;
                struct item *it = it_new(p->folder ? I_FOLDER : I_PLAYLIST, p->id);
                if (!it) break;
                it->name = (uint32_t)sp_add(l->pool + p->name, strlen(l->pool + p->name));
                it->cnt = p->folder ? p->kids : p->cnt;
            }
        } else {
            for (uint32_t i = 0; i < l->na; i++) {
                const struct grp *g = &l->art[i];
                struct item *it = it_new(I_ARTIST, g->gid);
                if (!it) break;
                const char *nm = l->pool + g->name;
                it->name = (uint32_t)(nm[0] ? sp_add(nm, strlen(nm)) : sp_add("(no artist)", 11));
                it->cnt = g->cnt;
            }
        }
        break;
    case L_TRK:
        if (V.cat == C_TRACK) for (uint32_t i = 0; i < l->n; i++) add_track(l, l->by_title[i]);
        else if (V.cat == C_PLAYLIST) {
            const struct pls *p = pl_find(l, V.ctx);
            for (uint32_t i = 0; p && i < p->cnt; i++) add_track(l, l->pl_trk[p->first + i]);
        } else
            for (uint32_t a = 0; a < l->na; a++) if (l->art[a].gid == V.ctx)
                for (uint32_t i = 0; i < l->art[a].cnt; i++) add_track(l, l->art_trk[l->art[a].first + i]);
        break;
    }
    pthread_mutex_unlock(&g_lib_mx);
    if (have_want) for (uint32_t i = 0; i < g_nit; i++) if (g_it[i].key == want) { V.cur = (int)i; have_want = 2; break; }
    if (have_want != 2 && !have_want) V.cur = 0;
    if (V.cur >= (int)g_nit) V.cur = g_nit ? (int)g_nit - 1 : 0;
    if (V.cur < 0) V.cur = 0;
    g_dirty = 1;
    rrm_log("BRW_VIEW level=%d src=%d cat=%d n=%u cur=%d '%.40s'", V.lvl, V.src, V.cat, g_nit, V.cur, g_nit ? g_sp + g_it[V.cur].name : "");
}

#define ROWS 8
static void scroll(void)
{
    if (V.cur < V.top) V.top = V.cur;
    if (V.cur >= V.top + ROWS) V.top = V.cur - ROWS + 1;
    if (V.top > (int)g_nit - ROWS) V.top = (int)g_nit - ROWS;
    if (V.top < 0) V.top = 0;
}
static void say(uint16_t c, const char *fmt, int a)
{
    snprintf(g_msg, sizeof g_msg, fmt, a);
    g_msg_ms = rrm_now_ms(); g_msg_c = c; g_dirty = 1;
}
static uint32_t cur_key(int *ok) { *ok = V.cur < (int)g_nit; return *ok ? g_it[V.cur].key : 0; }

/* --------------------------------- API ------------------------------------ */
#define RGB565(r, g, b) (uint16_t)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3))
#define C_BG     RGB565(8, 11, 20)
#define C_BAR    RGB565(16, 24, 44)
#define C_EDGE   RGB565(0, 150, 230)
#define C_TITLE  RGB565(255, 255, 255)
#define C_TEXT   RGB565(220, 228, 240)
#define C_DIM    RGB565(110, 120, 140)
#define C_SEL    RGB565(0, 80, 150)
#define C_ALT    RGB565(12, 16, 28)
#define C_VAL    RGB565(120, 210, 255)
#define C_ON     RGB565(90, 230, 120)
#define C_STEMS  RGB565(63, 208, 176)        /* d30 step 10 (d): the stems glyph (teal) */
#define C_WARN   RGB565(255, 205, 60)
#define C_OFF    RGB565(240, 110, 90)
#define C_D1     RGB565(0, 170, 255)
#define C_D2     RGB565(255, 140, 0)

void rrm_brw_open(void)
{
    int ok; uint32_t k = cur_key(&ok);
    if (!V.opened) { memset(&V, 0, sizeof V); V.opened = 1; V.lvl = L_SRC; ok = 0; }
    rebuild(ok, k);
    if (V.lvl == L_SRC && g_nit == 1) { V.src = (int)g_it[0].key; V.lvl = L_CAT; rebuild(0, 0); }   /* one stick: straight in */
    g_msg[0] = 0; g_mark_ms = 0;
    { uint32_t x; rrp_load_result(0, &x); rrp_load_result(1, &x); }   /* d18c: results from before this open are stale */
    scroll();
    rrm_log("BRW_OPEN level %d, %u items, cursor %d", V.lvl, g_nit, V.cur);
}

void rrm_brw_turn(int d)
{
    if (!g_nit || !d) return;
    int c = V.cur + d;
    if (c < 0) c = 0;
    if (c >= (int)g_nit) c = (int)g_nit - 1;
    if (c != V.cur) { V.cur = c; scroll(); g_dirty = 1; }
}

void rrm_brw_push(void)
{
    if (V.cur >= (int)g_nit) return;
    const struct item *it = &g_it[V.cur];
    const char *nm = g_sp + it->name;
    switch (it->type) {
    case I_SRC: V.src = (int)it->key; V.lvl = L_CAT; break;
    case I_CAT:
        V.cat = (int)it->key; V.nfold = 0; V.ctx = 0;
        V.lvl = V.cat == C_TRACK ? L_TRK : L_LIST;
        break;
    case I_FOLDER:
        if (V.nfold >= MAXFOLD) { say(C_WARN, "FOLDERS TOO DEEP", 0); return; }
        snprintf(V.crumb[V.nfold], sizeof V.crumb[0], "%s", nm);
        V.fold[V.nfold++] = it->key;
        break;
    case I_PLAYLIST: case I_ARTIST:
        V.ctx = it->key; snprintf(V.ctxname, sizeof V.ctxname, "%s", nm); V.lvl = L_TRK;
        break;
    case I_TRACK: say(C_VAL, "LOAD 1 OR 2 TO LOAD", 0); return;
    }
    V.top = 0;
    rebuild(0, 0);
    scroll();
}

int rrm_brw_back(void)
{
    uint32_t want = 0;
    switch (V.lvl) {
    case L_SRC: return 1;
    case L_CAT: V.lvl = L_SRC; want = (uint32_t)V.src; break;
    case L_LIST:
        if (V.cat == C_PLAYLIST && V.nfold) { want = V.fold[--V.nfold]; break; }
        V.lvl = L_CAT; want = (uint32_t)V.cat; break;
    case L_TRK:
        if (V.cat == C_TRACK) { V.lvl = L_CAT; want = C_TRACK; }
        else { V.lvl = L_LIST; want = V.ctx; }
        break;
    }
    V.top = 0;
    rebuild(1, want);
    V.top = V.cur - ROWS / 2;            /* the item we came from, in the middle */
    scroll();
    return 0;
}

void rrm_brw_load(int deck)
{
    if (deck < 0 || deck > 1) return;
    if (V.lvl != L_TRK || V.cur >= (int)g_nit) { say(C_WARN, "PICK A TRACK, THEN LOAD %d", deck + 1); return; }
    const struct item *it = &g_it[V.cur];
    int rc = rrp_load_id(deck, V.src, it->key, g_sp + it->name);
    if (rc == 1) say(C_ON, "LOADING TO DECK %d", deck + 1);
    else if (rc == 0) say(C_OFF, "DECK %d DID NOT TAKE IT", deck + 1);
    else if (rc == -4) say(C_WARN, "DECK %d IS STILL LOADING", deck + 1);
    else say(C_OFF, "LOAD NOT AVAILABLE (%d)", rc);
    g_mark_ms = 0;
}

int rrm_brw_tick(void)
{
    long now = rrm_now_ms();
    int k; rrm_keys_info(&k);
    if (g_seen_gen != g_lib_gen || k != g_seen_keys) {
        int ok; uint32_t want = cur_key(&ok);
        unsigned was = g_seen_gen;
        rebuild(ok, want); scroll();
        if (was != g_seen_gen) rrm_log("BRW_RELOAD library changed: level %d, %u items, cursor %d", V.lvl, g_nit, V.cur);
    }
    for (int d = 0; d < 2; d++) {                /* d18c: report each deck's load result */
        uint32_t lid = 0; int r = rrp_load_result(d, &lid);
        if (r == 1) say(C_ON, "LOADED ON DECK %d", d + 1);
        else if (r == 2) say(C_WARN, "DECK %d DID NOT LOAD (PLAYING?)", d + 1);
    }
    if (now - g_mark_ms >= 200) {
        g_mark_ms = now;
        for (int d = 0; d < 2; d++) {
            uint32_t st = 0, id = 0; int kind = 0;
            if (rrp_deck_rec(d, &st, &kind, &id) || !id || st == 1 || st == 6) kind = 0, id = 0;      /* 1 empty, 6 unloaded */
            if (kind != g_mark_kind[d] || id != g_mark[d]) { g_mark_kind[d] = kind; g_mark[d] = id; g_dirty = 1; }
        }
    }
    if (g_msg[0] && now - g_msg_ms > 4000) { g_msg[0] = 0; g_dirty = 1; }
    int d = g_dirty; g_dirty = 0;
    return d;
}

/* --------------------------------- drawing -------------------------------- */
static uint16_t *P;
static void rect(int x, int y, int w, int h, uint16_t c)
{
    for (int j = y < 0 ? 0 : y; j < y + h && j < BRW_H; j++)
        for (int i = x < 0 ? 0 : x; i < x + w && i < BRW_W; i++) P[j * BRW_W + i] = c;
}
/* at most max characters; a longer text ends in '.' */
static int text(int x, int y, const char *t, int max, uint16_t c)
{
    int n = (int)strlen(t);
    for (int i = 0; i < n && i < max; i++, x += 12) {
        unsigned ch = (unsigned char)t[i];
        if (i == max - 1 && n > max) ch = '.';
        for (unsigned r = 0; r < 7; r++) {
            uint8_t bits = xz_pixel_font_row(ch, r);
            for (int k = 0; k < 5; k++) if (bits & (16 >> k)) rect(x + k * 2, y + (int)r * 2, 2, 2, c);
        }
    }
    return x;
}
static int tw(const char *t, int max) { int n = (int)strlen(t); if (n > max) n = max; return n ? n * 12 - 2 : 0; }

void rrm_brw_draw(uint16_t *px)
{
    P = px;
    rect(0, 0, BRW_W, BRW_H, C_BG);
    /* title bar: where we are, and a message or the position */
    rect(0, 0, BRW_W, 30, C_BAR); rect(0, 30, BRW_W, 2, C_EDGE);
    char path[200]; int o = 0;
    o += snprintf(path + o, sizeof path - o, "MODS");
    if (V.lvl > L_SRC) o += snprintf(path + o, sizeof path - o, " > USB%d", V.src - 1);
    if (V.lvl > L_CAT) o += snprintf(path + o, sizeof path - o, " > %s", CAT_NAME[V.cat]);
    for (int i = 0; V.lvl >= L_LIST && V.cat == C_PLAYLIST && i < V.nfold && o < (int)sizeof path - 1; i++)
        o += snprintf(path + o, sizeof path - o, " > %s", V.crumb[i]);
    if (V.lvl == L_TRK && V.cat != C_TRACK && o < (int)sizeof path - 1) o += snprintf(path + o, sizeof path - o, " > %s", V.ctxname);
    char right[48];
    uint16_t rc = C_DIM;
    if (g_msg[0]) { snprintf(right, sizeof right, "%s", g_msg); rc = g_msg_c; }
    else if (g_nit) snprintf(right, sizeof right, "%d/%u", V.cur + 1, g_nit);
    else right[0] = 0;
    int rw = tw(right, 30), room = (BRW_W - 24 - rw - 16) / 12;
    const char *pp = path; int pl = (int)strlen(path);
    if (pl > room && room > 3) { pp = path + pl - (room - 2); text(8, 8, "..", 2, C_DIM); text(32, 8, pp, room - 2, C_TITLE); }
    else text(8, 8, pp, room, C_TITLE);
    text(BRW_W - 8 - rw, 8, right, 30, rc);

    /* column header */
    int trk = V.lvl == L_TRK;
    if (trk) {
        text(32, 36, "TITLE", 5, C_DIM); text(368, 36, "ARTIST", 6, C_DIM);
        text(660 - tw("BPM", 3), 36, "BPM", 3, C_DIM); text(676, 36, "KEY", 3, C_DIM); text(790 - tw("TIME", 4), 36, "TIME", 4, C_DIM);
    } else {
        text(32, 36, V.lvl == L_SRC ? "SOURCE" : V.lvl == L_CAT ? "CATEGORY" : V.cat == C_ARTIST ? "ARTIST" : "PLAYLIST", 10, C_DIM);
        text(790 - tw("TRACKS", 6), 36, "TRACKS", 6, C_DIM);
    }
    rect(0, 51, BRW_W, 1, C_EDGE);

    if (!g_nit) {
        const char *e = V.lvl == L_SRC ? "NO LIBRARY: INSERT A STICK WITH A REKORDBOX EXPORT" : "EMPTY";
        text((BRW_W - tw(e, 60)) / 2, 150, e, 60, C_DIM);
        return;
    }
    for (int r = 0; r < ROWS; r++) {
        int i = V.top + r;
        if (i >= (int)g_nit) break;
        const struct item *it = &g_it[i];
        int y = 54 + r * 32, ty = y + 9;
        rect(0, y, BRW_W, 31, i == V.cur ? C_SEL : (r & 1) ? C_ALT : C_BG);
        if (it->type == I_TRACK) {
            for (int d = 0; d < 2; d++)
                if (g_mark_kind[d] == V.src && g_mark[d] == it->key) { rect(4 + d * 13, y + 6, 11, 19, d ? C_D2 : C_D1); text(4 + d * 13, ty, d ? "2" : "1", 1, C_BG); }
            if (it->stems) {                           /* d30 step 10 (d): a teal four-bar glyph after the title */
                int x = text(32, ty, g_sp + it->name, 25, C_TEXT) + 6;
                static const int H[4] = { 6, 12, 8, 10 };
                for (int b = 0; b < 4; b++) rect(x + b * 5, ty + 14 - H[b], 3, H[b], C_STEMS);
            } else text(32, ty, g_sp + it->name, 27, C_TEXT);
            text(368, ty, g_sp + it->artist, 18, i == V.cur ? C_TEXT : C_VAL);
            char b[16];
            if (it->bpm_x100) { snprintf(b, sizeof b, "%u.%u", it->bpm_x100 / 100, it->bpm_x100 % 100 / 10); text(660 - tw(b, 6), ty, b, 6, C_TEXT); }
            text(676, ty, it->keyt, 4, C_ON);
            snprintf(b, sizeof b, "%u:%02u", it->secs / 60, it->secs % 60); text(790 - tw(b, 6), ty, b, 6, C_TEXT);
        } else {
            const char *mark = it->type == I_FOLDER ? "+" : it->type == I_SRC ? ">" : "";
            text(8, ty, mark, 1, C_VAL);
            text(32, ty, g_sp + it->name, 50, it->type == I_FOLDER ? C_VAL : C_TEXT);
            char b[16]; snprintf(b, sizeof b, "%u", it->cnt);
            if (it->type != I_FOLDER) text(790 - tw(b, 8), ty, b, 8, C_DIM);
        }
    }
    if ((int)g_nit > ROWS) {                       /* scroll bar */
        int h = 256 * ROWS / (int)g_nit; if (h < 8) h = 8;
        int y = 54 + (256 - h) * V.top / ((int)g_nit - ROWS);
        rect(796, 54, 4, 256, C_ALT); rect(796, y, 4, h, C_EDGE);
    }
}
