/* keys.c -- XDJ-RR Mods: musical key names (d11: watch only).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Camelot / alphanumeric keys (1A, 2A...) instead of
 * classic (Abm, B...). The player already has both name sets
 * (DBCommon_GetKeyName 0xfff50: table 0x4b7018 of {classic, Camelot} UTF-16
 * pairs, style 1 = Camelot), but on the RR the display style is fixed
 * (CmnFunc_CmnInfo_GetDevSetKeyCategoryDispStyle returns 1) and the deck /
 * browser may take the name straight from the rekordbox database
 * (DsqlKey_GetName 0x11c6cc, a database string object).
 *
 * d11 probe on hardware: the deck and browser key text comes from
 * DsqlKey_GetName (one caller, 0x153f2c), *out = the database's own UTF-16
 * text, exactly as rekordbox exported it (the user's export already holds
 * Camelot "5A", "12B"; others hold classic "Abm").
 *
 * d12: keys = camelot | classic | openkey translates that text after the
 * original ran: *out is pointed at our own constant UTF-16 string for the same
 * key. Anything not recognised is left as it is. keys = probe only logs.
 * d13: the notation can be switched live in the MODS menu (Keys). So the hook
 * is installed whenever keys is not "off" -- with no keys line it shows the
 * names as exported (the original runs, nothing is changed) until the menu
 * picks a notation. The browser shows a new choice as soon as it redraws a
 * row; the deck may keep the loaded track's key until the next load.
 *
 * d35: a watch-only probe logged where a deck's key text sits after a load (KEYS_DECK).
 *
 * d36 (d35 run 1: keys FAIL): the notation reaches every place that shows a key.
 *  - Decks: stock copies the key text at the load (ConvInfoListToDeckList -> key line 0x1e2f220,
 *    ConvertPlayTitle2Gui -> ui_PlayKeyData 0x1e2ab18: +8 kind 15, +32 length, +34 UTF-16), and
 *    the deck panel draws it once (ui_Deck_Update). A call-site hook on the GUI thread's frame loop
 *    (bl On_NS_MessageQueue 0x145b4c, before the screen update) looks at both decks every
 *    4th frame (d36-d39 and d39c; d39b every frame). When a deck shows a key in another notation than the chosen one (a new load, or a
 *    menu change) it rewrites both records under the player's own semaphore (0x1e2ab14, the one
 *    Ui_CycleTask takes for the copy; pol_sem: never waits) and calls ui_Deck_Update(deck). The
 *    original text is kept per deck for AS EXPORTED. Setting keys_live = off leaves the decks stock.
 *  - KEY category: Dsql_getNewKeyName reads the classic name word of each of the 24 pairs in the
 *    key table 0x4b7018 (.data). Those 24 words point at our strings for the chosen notation (all
 *    24 stock-checked first; AS EXPORTED puts the stock words back).
 *  - Parser: "Ebmin", "Ebmaj", "C major", "A minor", lower-case notes, up to 9 characters.
 *
 * Settings: keys = exported (default) | camelot | classic | openkey | off
 *           (off: not hooked at all) | probe (test builds); keys_live = on (default) | off.
 */
#include "../../core/rrm.h"
#include "../keys/keys.h"


typedef uint32_t (*fn_gkn)(int key, int style);
typedef int (*fn_dkn)(int id, uint32_t *out);
static fn_gkn g_gkn;
static fn_dkn g_dkn;

static int g_pipe[2] = { -1, -1 };
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_rmx = PTHREAD_MUTEX_INITIALIZER;     /* d39b review: one pipe, several threads (GUI frame, DB) */
static int safe_read(uint32_t a, void *out, size_t n)          /* EFAULT instead of a crash */
{
    if (a < 0x1000) return -1;
    int r = -1;
    pthread_mutex_lock(&g_rmx);
    if (g_pipe[0] >= 0 || pipe(g_pipe) == 0) {
        if (write(g_pipe[1], (const void *)(uintptr_t)a, n) == (ssize_t)n) r = read(g_pipe[0], out, n) == (ssize_t)n ? 0 : -1;
    }
    pthread_mutex_unlock(&g_rmx);
    return r;
}

#define SEEN 160
static struct { uint32_t lr, arg; uint8_t fn; } g_seen[SEEN];
static int g_nseen;
static volatile uint32_t g_calls[2];

/* first call from this caller with this argument? (mutex: several threads) */
static int first(int fn, uint32_t lr, uint32_t arg)
{
    int r = 0;
    pthread_mutex_lock(&g_mx);
    int i;
    for (i = 0; i < g_nseen; i++) if (g_seen[i].fn == fn && g_seen[i].lr == lr && g_seen[i].arg == arg) break;
    if (i == g_nseen && g_nseen < SEEN) { g_seen[g_nseen].fn = (uint8_t)fn; g_seen[g_nseen].lr = lr; g_seen[g_nseen].arg = arg; g_nseen++; r = 1; }
    pthread_mutex_unlock(&g_mx);
    return r;
}

static void describe(uint32_t p, char *o, size_t cap)
{
    uint8_t b[24];
    if (safe_read(p, b, sizeof b)) { snprintf(o, cap, "unreadable"); return; }
    char asc[16] = ""; int k = 0;                                 /* UTF-16LE guess */
    for (int i = 0; i + 1 < (int)sizeof b && k < 15; i += 2) { if (!b[i]) break; asc[k++] = b[i] >= 32 && b[i] < 127 ? (char)b[i] : '?'; }
    asc[k] = 0;
    char a8[16] = ""; k = 0;                                      /* ASCII guess */
    for (int i = 0; i < (int)sizeof b && k < 15; i++) { if (!b[i]) break; a8[k++] = b[i] >= 32 && b[i] < 127 ? (char)b[i] : '?'; }
    a8[k] = 0;
    snprintf(o, cap, "%02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x utf16='%s' ascii='%s'",
             b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15], asc, a8);
}

/* -------------------------------- translate -------------------------------- */
/* index 0..23 = Camelot 1A,1B,2A,2B,...,12A,12B */
static const char *const CLASSIC[24] = { "Abm","B","Ebm","F#","Bbm","Db","Fm","Ab","Cm","Eb","Gm","Bb",
                                         "Dm","F","Am","C","Em","G","Bm","D","F#m","A","Dbm","E" };
static const char *const ALIAS[][2] = {      /* other spellings -> CLASSIC entry */
    {"G#m","Abm"},{"D#m","Ebm"},{"A#m","Bbm"},{"Gb","F#"},{"C#","Db"},{"G#","Ab"},{"D#","Eb"},{"A#","Bb"},
    {"Gbm","F#m"},{"C#m","Dbm"},{"Cb","B"},{"Fb","E"},{"E#","F"},{"B#","C"} };
enum { K_OFF, K_PROBE, K_ASIS, K_CAMELOT, K_CLASSIC, K_OPENKEY };
static volatile int g_mode;
static uint16_t g_text[3][24][5];              /* [notation][key] UTF-16, NUL-terminated */
static volatile uint32_t g_trans, g_unknown;

/* Some exports write the Unicode signs: U+266F sharp, U+266D flat. In our char texts each is one code
 * below the printable range, so a text goes back to the player exactly as it came (AS EXPORTED). */
#define CH_SHARP 1
#define CH_FLAT  2
static int ch_in(uint16_t w) { return w == 0x266f ? CH_SHARP : w == 0x266d ? CH_FLAT : w < 32 || w > 126 ? -1 : w; }
static uint16_t ch_out(char c) { return c == CH_SHARP ? 0x266f : c == CH_FLAT ? 0x266d : (uint8_t)c; }
static const char *vis(const char *s)              /* for the log: '#' and 'b'; GUI thread only, 4 texts per line */
{
    static char b[4][48]; static unsigned at; char *o = b[at++ & 3]; int i = 0;
    for (; s[i] && i < 47; i++) o[i] = s[i] == CH_SHARP ? '#' : s[i] == CH_FLAT ? 'b' : s[i];
    o[i] = 0;
    return o;
}
/* d36: classic names in any common spelling: note A-G (either case), '#' or 'b' (or the Unicode signs, as
 * our codes or in UTF-8), then nothing / "maj" / "major" (major) or "m" / "min" / "minor" (minor),
 * case-insensitive, spaces ignored. */
static int lc(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int sfx(const char *p, const char *w) { while (*w) if (lc(*p++) != *w++) return 0; return *p == 0; }
static int parse(const char *in)
{
    char t[12]; int n = 0;
    for (const char *q = in; *q; q++) { if (*q == ' ') continue; if (n == 11) return -1; t[n++] = *q; }
    t[n] = 0;
    if (!n) return -1;
    int num = 0; const char *p = t;
    while (*p >= '0' && *p <= '9' && num < 100) num = num * 10 + (*p++ - '0');
    if (p != t) {
        if (num < 1 || num > 12 || !p[0] || p[1]) return -1;
        if (lc(p[0]) == 'a' || lc(p[0]) == 'b') return (num - 1) * 2 + (lc(p[0]) == 'b');      /* Camelot */
        if (p[0] == 'm' || p[0] == 'd') { int c = (num - 1 + 7) % 12 + 1; return (c - 1) * 2 + (p[0] == 'd'); }   /* Open Key: 1m = 8A */
        return -1;
    }
    char c[4]; int i = 0;
    c[i++] = (char)(t[0] >= 'a' && t[0] <= 'g' ? t[0] - 32 : t[0]);
    if (c[0] < 'A' || c[0] > 'G') return -1;
    p = t + 1;
    if (*p == '#' || *p == 'b') c[i++] = *p++;
    else if (*p == CH_SHARP || *p == CH_FLAT) c[i++] = *p++ == CH_SHARP ? '#' : 'b';
    else if (!strncmp(p, "\xe2\x99\xaf", 3) || !strncmp(p, "\xe2\x99\xad", 3)) { c[i++] = (uint8_t)p[2] == 0xaf ? '#' : 'b'; p += 3; }
    int minor;
    if (!*p || sfx(p, "maj") || sfx(p, "major")) minor = 0;
    else if (sfx(p, "m") || sfx(p, "min") || sfx(p, "minor")) minor = 1;
    else return -1;
    if (minor) c[i++] = 'm';
    c[i] = 0;
    const char *k = c;
    for (unsigned j = 0; j < sizeof ALIAS / sizeof *ALIAS; j++) if (!strcmp(k, ALIAS[j][0])) { k = ALIAS[j][1]; break; }
    for (int j = 0; j < 24; j++) if (!strcmp(k, CLASSIC[j])) return j;
    return -1;
}
static void put(uint16_t *d, const char *s) { int i = 0; for (; s[i] && i < 4; i++) d[i] = (uint8_t)s[i]; d[i] = 0; }
static void tables(void)
{
    for (int k = 0; k < 24; k++) {
        char b[8]; int n = k / 2 + 1, B = k & 1;
        snprintf(b, sizeof b, "%d%c", n, B ? 'B' : 'A'); put(g_text[0][k], b);       /* Camelot */
        put(g_text[1][k], CLASSIC[k]);                                                 /* classic */
        snprintf(b, sizeof b, "%d%c", (n - 8 + 12) % 12 + 1, B ? 'd' : 'm'); put(g_text[2][k], b);   /* Open Key */
    }
}
#define KS_NAME 12
static char g_last_orig[24][KS_NAME];          /* d36: the export's own text, last seen per key */
/* UTF-16 at p (up to KS_NAME - 1 characters, see ch_in) -> t; length, or -1 */
static int u16_ascii(uint32_t p, char *t)
{
    uint16_t w[KS_NAME]; int i;
    if (!p || safe_read(p, w, sizeof w)) return -1;
    for (i = 0; i < KS_NAME && w[i]; i++) { int c = ch_in(w[i]); if (c < 0) return -1; t[i] = (char)c; }
    if (i == 0 || i == KS_NAME) return -1;
    t[i] = 0;
    return i;
}
/* *out -> our text for the same key in the chosen notation (0 = changed) */
static int translate(uint32_t *out)
{
    char t[KS_NAME];
    if (!out || u16_ascii(*out, t) < 0) return -1;
    int k = parse(t);
    if (k < 0) { g_unknown++; return -1; }
    memcpy(g_last_orig[k], t, sizeof t);
    int m = g_mode;
    if (m < K_CAMELOT) return -1;
    *out = (uint32_t)(uintptr_t)g_text[m - K_CAMELOT][k];
    g_trans++;
    return 0;
}

static uint32_t h_gkn(int key, int style)
{
    uint32_t lr = (uint32_t)(uintptr_t)__builtin_return_address(0);
    uint32_t r = g_gkn(key, style);
    g_calls[0]++;
    if (first(0, lr, (uint32_t)(key << 8 | (style & 0xff)))) {
        char d[160]; describe(r, d, sizeof d);
        rrm_log("KEYS GetKeyName(key=%d, style=%d) from 0x%x -> 0x%x %s", key, style, lr, r, d);
    }
    return r;
}

static int h_dkn(int id, uint32_t *out)
{
    uint32_t lr = (uint32_t)(uintptr_t)__builtin_return_address(0);
    int r = g_dkn(id, out);
    g_calls[1]++;
    if (g_mode == K_ASIS) return r;
    if (g_mode >= K_CAMELOT) {
        if (r == 0) {
            uint32_t before = out ? *out : 0;
            int ok = translate(out);
            if (first(2, lr, (uint32_t)id)) {
                char a[64], b[64]; describe(before, a, sizeof a); describe(ok ? before : *out, b, sizeof b);
                rrm_log("KEYS id=%d %s -> %s", id, strstr(a, "utf16="), strstr(b, "utf16="));
            }
        }
        return r;
    }
    if (first(1, lr, (uint32_t)id)) {
        uint32_t v = 0; char d[160] = "";
        if (out && !safe_read((uint32_t)(uintptr_t)out, &v, 4)) {
            describe(v, d, sizeof d);
            /* a DB string object may hold a pointer to the text: show what the first word points at too */
            uint32_t inner = 0; char d2[160] = "";
            if (!safe_read(v, &inner, 4) && inner > 0x1000) { describe(inner, d2, sizeof d2); rrm_log("KEYS   ...*(0x%x) = 0x%x: %s", v, inner, d2); }
        }
        rrm_log("KEYS DsqlKey_GetName(id=%d) from 0x%x -> rc=%d *out=0x%x %s", id, lr, r, v, d);
    }
    return r;
}

/* ---------------------------- d36: KEY category ----------------------------- */
static int g_tab_ok;
static void keytab_apply(int m)
{
    if (!g_tab_ok) return;
    volatile uint32_t *t = (volatile uint32_t *)(uintptr_t)KEYTAB_ADDR;
    for (int i = 0; i < 24; i++)
        __atomic_store_n(&t[2 * i], m >= K_CAMELOT ? (uint32_t)(uintptr_t)g_text[m - K_CAMELOT][i] : KEYTAB_STOCK(i), __ATOMIC_SEQ_CST);
}
static int keytab_init(void)
{
    uint32_t t[48];
    if (safe_read(KEYTAB_ADDR, t, sizeof t)) { rrm_log("KEYS_REFUSED KEY category: table 0x%x unreadable", KEYTAB_ADDR); return -1; }
    for (int i = 0; i < 24; i++)
        if (t[2 * i] != KEYTAB_STOCK(i) || t[2 * i + 1] != KEYTAB_STOCK_CAM(i)) {
            rrm_log("KEYS_REFUSED KEY category: table word %d holds %08x %08x, expected %08x %08x -- KEY category stays classic",
                    i, t[2 * i], t[2 * i + 1], KEYTAB_STOCK(i), KEYTAB_STOCK_CAM(i));
            return -1;
        }
    g_tab_ok = 1;
    return 0;
}

/* ------------------------- d36: loaded decks follow ------------------------- */
typedef int (*fn_sem)(int id);
typedef void (*fn_deck)(int deck);
typedef uint32_t (*fn_mq)(uint32_t, uint32_t, uint32_t, uint32_t);
static int g_live;
static volatile uint32_t g_rewrites, g_frames;
static struct { int have, mode; char orig[KS_NAME], shown[KS_NAME]; } g_deck[2];

/* a deck record's key text: kind 15, length 1..KS_NAME-1, printable ASCII or the Unicode sharp / flat in UTF-16 */
static int rec_text(uint32_t rec, char *t)
{
    uint8_t h[34]; uint16_t w[KS_NAME];
    if (safe_read(rec, h, sizeof h)) return -1;
    unsigned kind = h[8] | h[9] << 8, len = h[32] | h[33] << 8;
    if (kind != 15 || len == 0 || len >= KS_NAME || safe_read(rec + 34, w, len * 2)) return -1;
    for (unsigned i = 0; i < len; i++) { int c = ch_in(w[i]); if (c < 0) return -1; t[i] = (char)c; }
    t[len] = 0;
    return (int)len;
}
static void rec_write(uint32_t rec, const char *s, unsigned old_len)
{
    uint16_t *w = (uint16_t *)(uintptr_t)(rec + 34);
    unsigned n = (unsigned)strlen(s), clear = (old_len > n ? old_len : n) + 1;
    for (unsigned i = 0; i < clear && i < 256; i++) w[i] = 0;
    for (unsigned i = 0; i < n; i++) w[i] = ch_out(s[i]);
    *(volatile uint16_t *)(uintptr_t)(rec + 32) = (uint16_t)n;
}
static const char *notation_text(int m, int k, char *buf)
{
    const uint16_t *w = g_text[m - K_CAMELOT][k]; int i = 0;
    for (; w[i] && i < KS_NAME - 1; i++) buf[i] = (char)w[i];
    buf[i] = 0;
    return buf;
}
static void deck_sync(int d)
{
    uint32_t gui = KEYS_GUI_REC + (uint32_t)d * KEYS_REC_N, line = KEYS_LINE_REC + (uint32_t)d * KEYS_REC_N;
    char cur[KS_NAME], want_b[KS_NAME];
    int m = g_mode, n = rec_text(gui, cur);
    if (n <= 0) { g_deck[d].have = 0; return; }
    if (g_deck[d].have && g_deck[d].mode == m && !strcmp(cur, g_deck[d].shown)) return;
    int fresh = !g_deck[d].have || strcmp(cur, g_deck[d].shown);
    if (fresh) {                                   /* stock put new text there: a load */
        int k = parse(cur); char tb[KS_NAME];
        const char *o = cur;
        /* already translated at the load (h_dkn): the export's own text is the one seen last for that key */
        if (k >= 0 && m >= K_CAMELOT && !strcmp(cur, notation_text(m, k, tb)) && g_last_orig[k][0]) o = g_last_orig[k];
        snprintf(g_deck[d].orig, KS_NAME, "%s", o);
        g_deck[d].have = 1;
    }
    int k = parse(g_deck[d].orig);
    const char *want = k < 0 ? cur : m >= K_CAMELOT ? notation_text(m, k, want_b) : g_deck[d].orig;
    if (!strcmp(want, cur)) { snprintf(g_deck[d].shown, KS_NAME, "%s", cur); g_deck[d].mode = m; return; }
    int sem = *(volatile int *)(uintptr_t)KEYS_SEM_VAR;
    if (sem <= 0 || CALL(fn_sem, KEYS_POL_SEM)(sem) != 0) return;          /* busy: next look */
    char lt[KS_NAME];
    if (rec_text(line, lt) > 0 && !strcmp(lt, cur)) rec_write(line, want, (unsigned)strlen(lt));
    rec_write(gui, want, (unsigned)n);
    CALL(fn_sem, KEYS_SIG_SEM)(sem);
    CALL(fn_deck, KEYS_DECK_UPDATE)(d);
    g_rewrites++;
    static long last_log; static int burst;
    long now = rrm_now_ms();
    if (now - last_log > 2000) burst = 0;
    if (burst++ < 6) rrm_log("KEYS_DECK deck %d '%s' -> '%s' (%s, export '%s')", d + 1, vis(cur), vis(want), fresh ? "load" : "notation", vis(g_deck[d].orig));
    last_log = now;
    snprintf(g_deck[d].shown, KS_NAME, "%s", want); g_deck[d].mode = m;
}
/* d39: an open browser list follows a notation change (before: only after leaving the browser). On the
 * GUI thread, once per change: under the draw semaphore every list line of kind 15 (a key) whose text is a
 * key gets the chosen notation (d39b: AS EXPORTED classic, as the key table), and every line of any kind that
 * is exactly "key - BPM bpm" its leading key (d39b; a title of exactly that form would be changed too: rare,
 * *unconfirmed*; the column's kind is logged so a later build can keep to it), then
 * the browse flag asks Ui_CycleTask to copy the lines to the screen and redraw, as Ui_BrowseCommTask does
 * after a list change. Each change logs one line; the first 3 with short list lines on show also log those
 * lines (kind, second column, text; up to 18): what the KEY category and a track list with a KEY column hold is *unconfirmed* until a run. */
static const char *KNAME_(int m);
static int g_brw_mode = -1, g_brw_logged;
static volatile uint32_t g_brw_rows, g_brw_flags;
#define KS_LINE 40                                         /* d39b: browser lines up to 39 characters ("9A - 128.0 bpm") */
static int brw_line(uint32_t rec, char *t, unsigned *kind, unsigned *sub)
{
    uint8_t h[34]; uint16_t w[KS_LINE];
    if (safe_read(rec, h, sizeof h)) return -1;
    *kind = h[8] | h[9] << 8; *sub = h[10] | h[11] << 8;
    unsigned len = h[32] | h[33] << 8;
    if (len == 0 || len >= KS_LINE || safe_read(rec + 34, w, len * 2)) return 0;
    for (unsigned i = 0; i < len; i++) { int c = ch_in(w[i]); if (c < 0) return 0; t[i] = (char)c; }
    t[len] = 0;
    return (int)len;
}
/* a BPM text "128.0 bpm" (1-3 digits, an optional decimal part, " bpm" or " BPM") at q; its length, or 0 */
static int bpm_text(const char *q)
{
    const char *q0 = q; int dig = 0;
    while (*q >= '0' && *q <= '9') { q++; dig++; }
    if (!dig || dig > 3) return 0;
    if (*q == '.') { q++; if (*q < '0' || *q > '9') return 0; while (*q >= '0' && *q <= '9') q++; }
    if (strncmp(q, " bpm", 4) && strncmp(q, " BPM", 4)) return 0;
    return (int)(q + 4 - q0);
}
/* d39b: a track list's KEY column line is one text, key + BPM: "9A - 128.0 bpm" (d39 run 1 screenshot; sorted by KEY).
 * d39c: sorted by BPM it is BPM first, "140.0 bpm - 8A" (d39b run 1, HW: kinds 13 and 52). 1 = one of the two: the key's
 * offset in *ko, its length in *klen and its index in *k. */
static int key_bpm(const char *t, int *ko, int *klen, int *k)
{
    const char *sep = strstr(t, " - ");
    if (!sep || sep == t) return 0;
    char key[KS_NAME];
    int n = bpm_text(t);
    if (n && t + n == sep) {                               /* BPM first */
        const char *kt = sep + 3; size_t kl = strlen(kt);
        if (!kl || kl >= KS_NAME) return 0;
        memcpy(key, kt, kl + 1);
        if ((*k = parse(key)) < 0) return 0;
        *ko = (int)(kt - t); *klen = (int)kl;
        return 1;
    }
    if (sep - t >= KS_NAME) return 0;                      /* key first */
    memcpy(key, t, (size_t)(sep - t)); key[sep - t] = 0;
    n = bpm_text(sep + 3);
    if (!n || sep[3 + n]) return 0;
    if ((*k = parse(key)) < 0) return 0;
    *ko = 0; *klen = (int)(sep - t);
    return 1;
}
static int g_brw_ok;                                       /* the list lines and the flag were readable once (they are .bss) */
/* every list line that holds a key in another notation than m; write 0: only count them. Detail lines for
 * the log while *shown >= 0. With write the caller holds the draw semaphore. */
static int brw_pass(int m, int write, int *shown)
{
    int n = 0;
    for (int sd = 0; sd < 2; sd++)
        for (int row = 0; row < KEYS_BRW_ROWS; row++) {
            uint32_t rec = KEYS_BRW_LINE + (uint32_t)sd * KEYS_BRW_SIDE + (uint32_t)row * KEYS_REC_N;
            char t[KS_LINE], tb[KS_NAME], wb[KS_LINE]; unsigned kind = 0, sub = 0;
            int len = brw_line(rec, t, &kind, &sub), klen = 0, ko = 0, k = -1;
            if (len <= 0) continue;
            const char *want = NULL;
            /* d39b: the KEY category (kind 15, a key alone, HW d39) shows stock's classic names for AS EXPORTED, as the
             * key table does (d39 run 1: the export's mixed spellings). A KEY column line "9A - 128.0 bpm" or (d39c, sorted
             * by BPM) "140.0 bpm - 8A", any kind, gets its key in the chosen notation; AS EXPORTED: the export's text last
             * seen for that key, else classic. */
            if (len < KS_NAME && kind == 15 && (k = parse(t)) >= 0)
                want = m >= K_CAMELOT ? notation_text(m, k, tb) : notation_text(K_CLASSIC, k, tb);
            else if (key_bpm(t, &ko, &klen, &k)) {
                const char *nk = m >= K_CAMELOT ? notation_text(m, k, tb) : g_last_orig[k][0] ? g_last_orig[k] : notation_text(K_CLASSIC, k, tb);
                snprintf(wb, sizeof wb, "%.*s%s%s", ko, t, nk, t + ko + klen);   /* d39c: the key in front or at the end */
                want = wb;
            }
            if (want && !strcmp(want, t)) want = NULL;
            if (*shown >= 0 && (*shown)++ < 18) rrm_log("KEYS_BRW side %d row %d kind %u second %u '%s'%s%s%s", sd, row, kind, sub, vis(t),
                                                        want ? " -> '" : "", want ? vis(want) : "", want ? "'" : "");
            if (!want) continue;
            if (!write) { n++; continue; }
            char t2[KS_LINE]; unsigned k2 = 0, s2 = 0;     /* d39 review: the browse task writes these lines without this lock: */
            if (brw_line(rec, t2, &k2, &s2) == len && k2 == kind && !strcmp(t2, t)) { rec_write(rec, want, (unsigned)len); n++; }   /* read again right before the write (a tiny window stays) */
        }
    return n;
}
static int brw_rewrite(int m, int *shown)                  /* lines rewritten, or -1: the semaphore is busy */
{
    int sem = *(volatile int *)(uintptr_t)KEYS_SEM_VAR;
    if (sem <= 0 || CALL(fn_sem, KEYS_POL_SEM)(sem) != 0) return -1;
    int n = brw_pass(m, 1, shown);
    if (n) { *(volatile uint32_t *)(uintptr_t)KEYS_BRW_FLAG = 1; g_brw_flags++; }
    CALL(fn_sem, KEYS_SIG_SEM)(sem);
    g_brw_rows += (uint32_t)n;
    return n;
}
static void brw_sync(void)
{
    int m = g_mode;
    if (m == g_brw_mode) return;
    uint32_t flag = 0;
    if (safe_read(KEYS_BRW_FLAG, &flag, 4) || safe_read(KEYS_BRW_LINE + KEYS_BRW_SIDE * 2 - 4, &flag, 4)) { g_brw_mode = m; return; }
    int shown = g_brw_logged < 3 ? 0 : -1, n = brw_rewrite(m, &shown);
    if (n < 0) return;                                     /* busy: next look */
    if (shown > 0) g_brw_logged++;                         /* the 3 detailed logs: changes with list text on show */
    { rrm_log("KEYS_BRW notation %s: %d list line(s) rewritten%s", m >= K_ASIS ? KNAME_(m) : "?", n, n ? ", browse flag set (redraw)" : ""); }
    g_brw_mode = m;
}
/* Issue #1: the notation was chosen first (RRMODS.txt, or the menu before the stick went in), and rows that
 * stock fills later from a place our DsqlKey_GetName hook does not see stayed classic: brw_sync only runs once
 * per choice. So while a notation is on, the list lines get a checksum every 8th frame (plain reads, no system
 * call). When they changed and then stayed the same for two looks, rows that still hold a key in another
 * notation are rewritten as above. Not in AS EXPORTED: there stock's text is right. Should stock put the same
 * text back after our rewrite, that happens at most 3 times in 5 s (no flicker, no load). */
static uint32_t brw_sum(void)
{
    uint32_t s = 2166136261u;
    for (int sd = 0; sd < 2; sd++)
        for (int row = 0; row < KEYS_BRW_ROWS; row++) {
            const uint16_t *r = (const uint16_t *)(uintptr_t)(KEYS_BRW_LINE + (uint32_t)sd * KEYS_BRW_SIDE + (uint32_t)row * KEYS_REC_N);
            unsigned len = r[16];
            s = (s ^ r[4]) * 16777619u; s = (s ^ len) * 16777619u;
            for (unsigned i = 0; i < len && i < KS_LINE; i++) s = (s ^ r[17 + i]) * 16777619u;
        }
    return s;
}
static void brw_late(void)
{
    static uint32_t seen, done, raw; static int again, still; static long at; static unsigned lists;
    int m = g_mode, none = -1;
    uint32_t w;
    if (m < K_CAMELOT || m != g_brw_mode) return;
    if (!g_brw_ok) g_brw_ok = safe_read(KEYS_BRW_FLAG, &w, 4) || safe_read(KEYS_BRW_LINE, &w, 4) || safe_read(KEYS_BRW_LINE + KEYS_BRW_SIDE * 2 - 4, &w, 4) ? -1 : 1;
    if (g_brw_ok < 0) return;
    uint32_t s = brw_sum();
    if (s != seen) { seen = s; still = 0; return; }        /* still being filled */
    if (++still < 2) return;                               /* the same for two looks (16 frames): the browse task, which writes
                                                              these rows without the semaphore, has most likely finished */
    if (s == done) return;
    long now = rrm_now_ms();
    if (s != raw || now - at > 5000) again = 0;
    if (again >= 3) return;
    if (!brw_pass(m, 0, &none)) { done = s; return; }
    int n = brw_rewrite(m, &none);
    if (n < 0) return;                                     /* busy: next look */
    again++; raw = s; at = now; seen = done = brw_sum(); still = 0;
    if (lists++ < 5 || lists % 50 == 0) rrm_log("KEYS_BRW a list filled after %s was chosen: %d line(s) rewritten, browse flag set (list %u)", KNAME_(m), n, lists);
}
/* GUI thread, once per frame, before the screen update */
static uint32_t h_frame(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    uint32_t r = CALL(fn_mq, KEYS_FRAME_FN)(a, b, c, d);
    ++g_frames;
    /* decks every 4th frame (d36-d39; d39b looked every frame and a new load flickered more
     * on the unit); the browser list once per notation change (it returns at once otherwise), and every
     * 8th frame a look at rows that came in later */
    if (g_mode >= K_ASIS) { if (!(g_frames & 3)) { deck_sync(0); deck_sync(1); } brw_sync(); if (!(g_frames & 7)) brw_late(); }
    return r;
}
static int live_init(void)
{
    uint32_t du[2] = { 0, 0 }, ps[2] = { 0, 0 }, ss[2] = { 0, 0 }, sv;
    safe_read(KEYS_DECK_UPDATE, du, 8); safe_read(KEYS_POL_SEM, ps, 8); safe_read(KEYS_SIG_SEM, ss, 8);
    if (safe_read(KEYS_SEM_VAR, &sv, 4) || safe_read(KEYS_GUI_REC, &sv, 4) || safe_read(KEYS_LINE_REC + KEYS_REC_N * 2 - 4, &sv, 4)) {
        rrm_log("KEYS_REFUSED live decks: the deck records are unreadable -- decks change at the next load only");
        return -1;
    }
    if (du[0] != KEYS_DU_W0 || du[1] != KEYS_DU_W1 || ps[0] != KEYS_PS_W0 || ps[1] != KEYS_PS_W1 || ss[0] != KEYS_SS_W0 || ss[1] != KEYS_SS_W1) {
        rrm_log("KEYS_REFUSED live decks: ui_Deck_Update %08x %08x, pol_sem %08x %08x, sig_sem %08x %08x not stock -- decks change at the next load only",
                du[0], du[1], ps[0], ps[1], ss[0], ss[1]);
        return -1;
    }
    if (rrm_call_hook_plain(KEYS_FRAME_SITE, KEYS_FRAME_FN, (void *)h_frame) != 0) {
        rrm_log("KEYS_REFUSED live decks: frame call site 0x%x not stock -- decks change at the next load only", KEYS_FRAME_SITE);
        return -1;
    }
    g_live = 1;
    g_brw_mode = g_mode;                                   /* d39 review: the browser follows changes, not the start */
    return 0;
}
static long g_ms; static uint32_t g_prev[2];
static void keys_poll(void)
{
    long now = rrm_now_ms();
    if (!g_dkn || now - g_ms < 15000) return;
    g_ms = now;
    uint32_t a = g_calls[0] - g_prev[0], b = g_calls[1] - g_prev[1];
    g_prev[0] = g_calls[0]; g_prev[1] = g_calls[1];
    if (a || b) rrm_log("KEYS_STAT last 15 s: GetKeyName %u calls, DsqlKey_GetName %u calls, %d logged, translated %u, unknown text %u, deck rewrites %u, browser lines %u (%u redraws)",
                        a, b, g_nseen, g_trans, g_unknown, g_rewrites, g_brw_rows, g_brw_flags);
}

/* MODS menu: 0 as exported, 1 Camelot, 2 classic, 3 Open Key */
static const char *const KNAME[4] = { "AS EXPORTED", "CAMELOT", "CLASSIC", "OPEN KEY" };
const char *rrm_keys_name(int k) { return k >= 0 && k <= 3 ? KNAME[k] : "?"; }
static const char *KNAME_(int m) { return rrm_keys_name(m - K_ASIS); }
int rrm_keys_info(int *k)
{
    int m = g_mode;
    *k = m >= K_ASIS ? m - K_ASIS : 0;
    return g_dkn && m >= K_ASIS ? 0 : -1;
}
int rrm_keys_set(int k)
{
    if (!g_dkn || g_mode < K_ASIS || k < 0 || k > 3) return -1;
    g_mode = K_ASIS + k;
    keytab_apply(g_mode);
    rrm_log("KEYS notation -> %s", KNAME[k]);
    return 0;
}

/* d18 browser: key text from the export in the notation picked here (as exported
 * when keys is off/exported or the text is not a key). Plain ASCII out. */
void rrm_keys_text(const char *in, char *out, size_t cap)
{
    int m = g_mode, k = in && in[0] ? parse(in) : -1;
    if (!cap) return;
    if (k < 0 || m < K_CAMELOT || !g_text[0][0][0]) { snprintf(out, cap, "%s", in ? in : ""); return; }
    const uint16_t *w = g_text[m - K_CAMELOT][k]; size_t i = 0;
    for (; w[i] && i + 1 < cap; i++) out[i] = (char)w[i];
    out[i] = 0;
}

static int keys_init(void)
{
    char v[16] = "exported";
    rrm_cfg("keys", v, sizeof v);
    g_mode = !strcmp(v, "probe") ? K_PROBE : !strcmp(v, "camelot") ? K_CAMELOT : !strcmp(v, "classic") ? K_CLASSIC
           : !strcmp(v, "openkey") ? K_OPENKEY : !strcmp(v, "off") ? K_OFF : K_ASIS;
    if (g_mode == K_OFF) return 0;
    tables();
    if (g_mode == K_PROBE && rrm_inline_hook(GKN_ADDR, GKN_W0, GKN_W1, (void *)h_gkn, (void **)&g_gkn) != 0) return -1;
    if (rrm_inline_hook(DKN_ADDR, DKN_W0, DKN_W1, (void *)h_dkn, (void **)&g_dkn) != 0) {
        rrm_log("KEYS DsqlKey_GetName not hooked -- key names stay as exported");
        return g_mode == K_PROBE ? 0 : -1;
    }
    if (g_mode != K_PROBE) {
        if (keytab_init() == 0) keytab_apply(g_mode);
        char lv[8] = "on";
        rrm_cfg("keys_live", lv, sizeof lv);
        if (strcmp(lv, "off")) live_init();
        else rrm_log("KEYS live decks off (keys_live = off): a loaded deck keeps its text until the next load");
        rrm_log("KEYS d36: KEY category %s, loaded decks %s", g_tab_ok ? "follows" : "stays classic", g_live ? "follow (GUI frame hook)" : "stock");
    }
    rrm_log("KEYS %s", g_mode == K_PROBE ? "probe: watching key names (nothing changed)"
                     : g_mode == K_ASIS ? "as exported (switch in the MODS menu: Keys)"
                     : g_mode == K_CAMELOT ? "camelot: key names shown as 1A..12B" : g_mode == K_CLASSIC ? "classic: key names shown as Abm, B..."
                     : "openkey: key names shown as 1m..12d");
    return 0;
}

const rrm_module rrm_mod_keys = { "keys", 1, keys_init, keys_poll, 1 };
