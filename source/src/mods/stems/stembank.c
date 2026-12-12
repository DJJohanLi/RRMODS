/* stembank.c -- XDJ-RR Mods: find and check a track's OverCue stems bank (build d30 step 2).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * At a track load (worker thread, never the audio thread):
 *   1. The deck's file path gives the stick: <root>/usbN/<part>/<file_path>. usbN must match the
 *      load record's device kind (usb1 = 2, usb2 = 3).
 *   2. <stick>/CDJMODS/index.json (schema `overcue-index/1`, keyed_by `export.pdb`): the entry
 *      under the decimal export.pdb track ID. The whole file is read once and kept until it
 *      changes (size, mtime, inode). index-v2 is not read yet (its layout is not public; we only
 *      note that it is there).
 *   3. The entry's `file_path` must equal the deck's path below the stick, byte for byte after
 *      JSON unescaping. `bundle` must be 16 lowercase hex digits (so it can never leave
 *      CDJMODS/stems/). `page_bytes` 131072, `frames` > 0, `three_part` 1 or 2.
 *   4. The four roles we use (vocal, drums, harmonics, full-mix) must all be there in one
 *      format: FLAC pages (`OVPGZ004`, the 44.1 kHz profile) or canonical WAV. For each role:
 *      FLAC = header (page bytes, page count, total = frames × 4), SHA-256 of header + table =
 *      `<role>_page_table_sha256`, entries back to back with the right expanded sizes, payloads
 *      ending at the end of the file; WAV = the canonical 44-byte header for 44.1 kHz s16 stereo
 *      with frames × 4 data bytes, SHA-256 of the header = `<role>_page_table_sha256`, file size
 *      44 + data. The page SHA-256s (of the decoded PCM) are checked later, page by page, as the
 *      worker decodes (step 3).
 *   5. (step 4) The bundle's overcue-manifest.json, when there: its top-level `headroom` (the
 *      full mix = the source × headroom), 0.05 … 1.0, else refused. No manifest: 1.0.
 * Anything odd: refused, and the deck plays stock. Nothing is written anywhere.
 */
#include "../../core/rrm.h"
#include "../../platform/media.h"
#include "stembank.h"
#include "sha256.h"

const char *const STM_ROLE_NAME[STM_NROLES] = { "vocal", "drums", "harmonics", "full-mix" };
static const char *const ROLE_KEY[STM_NROLES] = { "vocal", "drums", "harmonics", "full_mix" };

#define WHY(...) do { snprintf(why, wn, __VA_ARGS__); } while (0)

/* ------------------------------- small JSON ------------------------------- */

typedef struct { const char *p, *e; } js_t;

static void js_ws(js_t *j) { while (j->p < j->e && (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r')) j->p++; }

/* a string at j->p: [*s, *s + *n) = its raw content (escapes still in). 0 = ok */
static int js_str_raw(js_t *j, const char **s, size_t *n)
{
    if (j->p >= j->e || *j->p != '"') return -1;
    const char *a = ++j->p;
    while (j->p < j->e) {
        unsigned char c = (unsigned char)*j->p;
        if (c == '"') { *s = a; *n = (size_t)(j->p - a); j->p++; return 0; }
        if (c < 0x20) return -1;
        if (c == '\\') { if (++j->p >= j->e) return -1; }
        j->p++;
    }
    return -1;
}

static int js_obj_begin(js_t *j) { js_ws(j); if (j->p >= j->e || *j->p != '{') return -1; j->p++; return 0; }
/* next member: 1 = key in [*k, *k + *kn), j at its value; 0 = end of object; -1 = bad JSON */
static int js_obj_next(js_t *j, int *first, const char **k, size_t *kn)
{
    js_ws(j);
    if (j->p >= j->e) return -1;
    if (*j->p == '}') { j->p++; return 0; }
    if (!*first) { if (*j->p != ',') return -1; j->p++; js_ws(j); }
    *first = 0;
    if (js_str_raw(j, k, kn)) return -1;
    js_ws(j);
    if (j->p >= j->e || *j->p != ':') return -1;
    j->p++; js_ws(j);
    return 1;
}

static int js_skip(js_t *j, int depth)
{
    js_ws(j);
    if (j->p >= j->e || depth > 64) return -1;
    char c = *j->p;
    if (c == '"') { const char *s; size_t n; return js_str_raw(j, &s, &n); }
    if (c == '{') {
        int first = 1, r; const char *k; size_t kn;
        j->p++;
        while ((r = js_obj_next(j, &first, &k, &kn)) == 1) if (js_skip(j, depth + 1)) return -1;
        return r;
    }
    if (c == '[') {
        j->p++; js_ws(j);
        if (j->p < j->e && *j->p == ']') { j->p++; return 0; }
        for (;;) {
            if (js_skip(j, depth + 1)) return -1;
            js_ws(j);
            if (j->p >= j->e) return -1;
            if (*j->p == ',') { j->p++; continue; }
            if (*j->p == ']') { j->p++; return 0; }
            return -1;
        }
    }
    const char *a = j->p;
    if ((c >= 'a' && c <= 'z')) {
        while (j->p < j->e && *j->p >= 'a' && *j->p <= 'z') j->p++;
        size_t n = (size_t)(j->p - a);
        if (!((n == 4 && !memcmp(a, "true", 4)) || (n == 5 && !memcmp(a, "false", 5)) || (n == 4 && !memcmp(a, "null", 4)))) return -1;
        return 0;
    }
    while (j->p < j->e && ((*j->p >= '0' && *j->p <= '9') || *j->p == '-' || *j->p == '+' || *j->p == '.' || *j->p == 'e' || *j->p == 'E')) j->p++;
    return j->p == a ? -1 : 0;
}

/* a plain non-negative integer < 2^32 (no sign, fraction or exponent). 0 = ok */
static int js_uint(js_t *j, uint32_t *v)
{
    js_ws(j);
    const char *a = j->p; uint64_t x = 0;
    while (j->p < j->e && *j->p >= '0' && *j->p <= '9') { x = x * 10 + (uint64_t)(*j->p - '0'); if (x > 0xffffffffu) return -1; j->p++; }
    if (j->p == a) return -1;
    if (j->p < j->e && (*j->p == '.' || *j->p == 'e' || *j->p == 'E')) return -1;
    *v = (uint32_t)x;
    return 0;
}

int stm_json_number(const char *s, size_t n, double *v, size_t *used)
{
    /* -? digits [. digits] [(e|E) [+-] digits]; by hand (no strtod: host headers may bind newer
     * symbols than the unit's glibc 2.13) */
    size_t i = 0; int neg = 0, nd = 0; double x = 0;
    if (i < n && s[i] == '-') { neg = 1; i++; }
    while (i < n && s[i] >= '0' && s[i] <= '9') { x = x * 10 + (s[i] - '0'); i++; nd++; }
    if (!nd) return -1;
    if (i < n && s[i] == '.') {
        double f = 0.1; int nf = 0; i++;
        while (i < n && s[i] >= '0' && s[i] <= '9') { x += (s[i] - '0') * f; f *= 0.1; i++; nf++; }
        if (!nf) return -1;
    }
    if (i < n && (s[i] == 'e' || s[i] == 'E')) {
        int en = 0, e = 0, ne = 0; i++;
        if (i < n && (s[i] == '+' || s[i] == '-')) { en = s[i] == '-'; i++; }
        while (i < n && s[i] >= '0' && s[i] <= '9') { if (e < 400) e = e * 10 + (s[i] - '0'); i++; ne++; }
        if (!ne) return -1;
        while (e-- > 0) x = en ? x / 10 : x * 10;
    }
    *v = neg ? -x : x; *used = i;
    return 0;
}

static int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

int stm_json_unescape(const char *in, size_t n, char *out, size_t cap)
{
    size_t o = 0;
    #define PUT(ch) do { if (o + 1 >= cap) return -1; out[o++] = (char)(ch); } while (0)
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c != '\\') { PUT(c); continue; }
        if (++i >= n) return -1;
        switch (in[i]) {
        case '"': PUT('"'); break;   case '\\': PUT('\\'); break; case '/': PUT('/'); break;
        case 'b': PUT('\b'); break;  case 'f': PUT('\f'); break;  case 'n': PUT('\n'); break;
        case 'r': PUT('\r'); break;  case 't': PUT('\t'); break;
        case 'u': {
            uint32_t u = 0;
            if (i + 4 >= n) return -1;                           /* need in[i+1..i+4] */
            for (int k = 1; k <= 4; k++) { int h = hexv(in[i + k]); if (h < 0) return -1; u = u << 4 | (uint32_t)h; }
            i += 4;
            if (u >= 0xd800 && u <= 0xdbff) {                    /* surrogate pair */
                if (i + 6 >= n || in[i + 1] != '\\' || in[i + 2] != 'u') return -1;
                uint32_t l = 0;
                for (int k = 3; k <= 6; k++) { int h = hexv(in[i + k]); if (h < 0) return -1; l = l << 4 | (uint32_t)h; }
                if (l < 0xdc00 || l > 0xdfff) return -1;
                i += 6;
                u = 0x10000 + ((u - 0xd800) << 10) + (l - 0xdc00);
            } else if (u >= 0xdc00 && u <= 0xdfff) return -1;
            if (u == 0) return -1;                               /* no NUL inside a path */
            if (u < 0x80) PUT(u);
            else if (u < 0x800) { PUT(0xc0 | u >> 6); PUT(0x80 | (u & 0x3f)); }
            else if (u < 0x10000) { PUT(0xe0 | u >> 12); PUT(0x80 | ((u >> 6) & 0x3f)); PUT(0x80 | (u & 0x3f)); }
            else { PUT(0xf0 | u >> 18); PUT(0x80 | ((u >> 12) & 0x3f)); PUT(0x80 | ((u >> 6) & 0x3f)); PUT(0x80 | (u & 0x3f)); }
            break;
        }
        default: return -1;
        }
    }
    out[o] = 0;
    return 0;
    #undef PUT
}

static int key_is(const char *k, size_t kn, const char *want) { size_t l = strlen(want); return kn == l && !memcmp(k, want, l); }
static int js_string(js_t *j, char *out, size_t cap)
{
    const char *s; size_t n;
    if (js_str_raw(j, &s, &n)) return -1;
    return stm_json_unescape(s, n, out, cap);
}
static int hex32(const char *s, uint8_t out[32])
{
    if (strlen(s) != 64) return -1;
    for (int i = 0; i < 32; i++) {
        int a = hexv(s[2 * i]), b = hexv(s[2 * i + 1]);
        if (a < 0 || b < 0 || (s[2 * i] >= 'A' && s[2 * i] <= 'F') || (s[2 * i + 1] >= 'A' && s[2 * i + 1] <= 'F')) return -1;
        out[i] = (uint8_t)(a << 4 | b);
    }
    return 0;
}

/* -------------------------------- files ---------------------------------- */

static int read_at(int fd, uint64_t off, void *b, size_t n)
{
    if (lseek(fd, (off_t)off, SEEK_SET) != (off_t)off) return -1;
    size_t got = 0;
    while (got < n) { ssize_t r = read(fd, (char *)b + got, n - got); if (r <= 0) return -1; got += (size_t)r; }
    return 0;
}
static int64_t fd_size(int fd) { off_t e = lseek(fd, 0, SEEK_END); return e < 0 ? -1 : (int64_t)e; }
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint64_t be64(const uint8_t *p) { return (uint64_t)be32(p) << 32 | be32(p + 4); }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

/* index.json cache: one file (the last one asked for), kept until it changes */
static char g_ix_file[700];
static struct rrp_fst g_ix_st;
static char *g_ix_buf;
static size_t g_ix_n;

void stm_index_forget(void) { free(g_ix_buf); g_ix_buf = NULL; g_ix_n = 0; g_ix_file[0] = 0; }

/* 1 = loaded (or cached), 0 = no file, -1 = refused (why set) */
static int index_load(const char *file, struct stm_bank *b, char *why, size_t wn)
{
    struct rrp_fst st;
    if (rrp_file_stat(file, &st)) return 0;
    if (g_ix_buf && !strcmp(g_ix_file, file) && rrp_fst_same(&st, &g_ix_st)) { b->index_cached = 1; b->index_bytes = (uint32_t)g_ix_n; return 1; }
    stm_index_forget();
    if (st.size <= 0 || st.size > (int64_t)STM_INDEX_MAX) { WHY("index.json size %lld (cap %u)", (long long)st.size, STM_INDEX_MAX); return -1; }
    long t0 = rrm_now_ms();
    int fd = open(file, O_RDONLY);
    if (fd < 0) { WHY("index.json open"); return -1; }
    char *buf = malloc((size_t)st.size + 1);
    int ok = buf && !read_at(fd, 0, buf, (size_t)st.size);
    struct rrp_fst st2;
    if (ok && (rrp_file_stat(file, &st2) || !rrp_fst_same(&st, &st2))) ok = 0;   /* changed while read */
    close(fd);
    if (!ok) { free(buf); WHY("index.json read"); return -1; }
    buf[st.size] = 0;
    g_ix_buf = buf; g_ix_n = (size_t)st.size; g_ix_st = st;
    snprintf(g_ix_file, sizeof g_ix_file, "%s", file);
    b->index_bytes = (uint32_t)st.size; b->index_ms = rrm_now_ms() - t0; b->index_cached = 0;
    return 1;
}

/* --------------------------------- entry ---------------------------------- */

struct entry {
    char bundle[40], file_path[1024];
    char page_codec[24];
    uint32_t frames, page_bytes, three_part, sample_rate;
    int have_frames, have_pb, have_tp, have_bundle, have_path, have_sr, have_codec;
    uint8_t tsha[STM_NROLES][32]; int have_tsha[STM_NROLES];
};

/* find tracks[idstr] in the index. 1 = found ([*s, *e) = its value), 0 = not there, -1 = refused */
static int index_lookup(const char *buf, size_t n, const char *idstr, const char **vs, const char **ve, char *why, size_t wn)
{
    js_t j = { buf, buf + n };
    int first = 1, r, found = 0, schema = 0, tracks = 0;
    const char *k; size_t kn;
    if (n >= 3 && (unsigned char)buf[0] == 0xef && (unsigned char)buf[1] == 0xbb && (unsigned char)buf[2] == 0xbf) j.p += 3;   /* UTF-8 BOM */
    if (js_obj_begin(&j)) { WHY("index.json: not a JSON object"); return -1; }
    while ((r = js_obj_next(&j, &first, &k, &kn)) == 1) {
        if (key_is(k, kn, "schema")) {
            char s[64];
            if (js_string(&j, s, sizeof s) || strcmp(s, "overcue-index/1")) { WHY("index.json: schema is not overcue-index/1"); return -1; }
            schema = 1;
        } else if (key_is(k, kn, "keyed_by")) {
            char s[64];
            if (js_string(&j, s, sizeof s) || strcmp(s, "export.pdb")) { WHY("index.json: keyed_by is not export.pdb"); return -1; }
        } else if (key_is(k, kn, "tracks")) {
            if (tracks++) { WHY("index.json: two tracks objects"); return -1; }
            int f2 = 1, r2; const char *k2; size_t kn2;
            if (js_obj_begin(&j)) { WHY("index.json: tracks is not an object"); return -1; }
            while ((r2 = js_obj_next(&j, &f2, &k2, &kn2)) == 1) {
                js_ws(&j);
                const char *a = j.p;
                if (js_skip(&j, 1)) { WHY("index.json: bad JSON in tracks"); return -1; }
                if (key_is(k2, kn2, idstr)) {
                    if (found) { WHY("index.json: track %s listed twice", idstr); return -1; }
                    found = 1; *vs = a; *ve = j.p;
                }
            }
            if (r2 < 0) { WHY("index.json: bad JSON in tracks"); return -1; }
        } else if (js_skip(&j, 1)) { WHY("index.json: bad JSON"); return -1; }
    }
    if (r < 0) { WHY("index.json: bad JSON"); return -1; }
    js_ws(&j);
    if (j.p != j.e) { WHY("index.json: data after the object"); return -1; }
    if (!schema) { WHY("index.json: no schema"); return -1; }
    if (!tracks) { WHY("index.json: no tracks"); return -1; }
    return found;
}

static int entry_parse(const char *s, const char *e, struct entry *en, char *why, size_t wn)
{
    memset(en, 0, sizeof *en);
    js_t j = { s, e };
    int first = 1, r; const char *k; size_t kn;
    if (js_obj_begin(&j)) { WHY("entry is not an object"); return -1; }
    while ((r = js_obj_next(&j, &first, &k, &kn)) == 1) {
        int done = 0;
        if (key_is(k, kn, "bundle")) { if (en->have_bundle++ || js_string(&j, en->bundle, sizeof en->bundle)) { WHY("entry: bad bundle"); return -1; } done = 1; }
        else if (key_is(k, kn, "file_path")) { if (en->have_path++ || js_string(&j, en->file_path, sizeof en->file_path)) { WHY("entry: bad file_path"); return -1; } done = 1; }
        else if (key_is(k, kn, "frames")) { if (en->have_frames++ || js_uint(&j, &en->frames)) { WHY("entry: bad frames"); return -1; } done = 1; }
        else if (key_is(k, kn, "page_bytes")) { if (en->have_pb++ || js_uint(&j, &en->page_bytes)) { WHY("entry: bad page_bytes"); return -1; } done = 1; }
        else if (key_is(k, kn, "sample_rate")) { if (en->have_sr++ || js_uint(&j, &en->sample_rate)) { WHY("entry: bad sample_rate"); return -1; } done = 1; }
        else if (key_is(k, kn, "page_codec")) { if (en->have_codec++ || js_string(&j, en->page_codec, sizeof en->page_codec)) { WHY("entry: bad page_codec"); return -1; } done = 1; }
        else if (key_is(k, kn, "three_part")) { if (en->have_tp++ || js_uint(&j, &en->three_part)) { WHY("entry: bad three_part"); return -1; } done = 1; }
        else for (int i = 0; i < STM_NROLES && !done; i++) {
            char want[48]; snprintf(want, sizeof want, "%s_page_table_sha256", ROLE_KEY[i]);
            if (key_is(k, kn, want)) {
                char h[80];
                if (en->have_tsha[i]++ || js_string(&j, h, sizeof h) || hex32(h, en->tsha[i])) { WHY("entry: bad %s", want); return -1; }
                done = 1;
            }
        }
        if (!done && js_skip(&j, 2)) { WHY("entry: bad JSON"); return -1; }
    }
    if (r < 0) { WHY("entry: bad JSON"); return -1; }
    return 0;
}

/* --------------------------------- roles ---------------------------------- */

static int check_flac(struct stm_bank *b, int r, const uint8_t want[32], char *why, size_t wn)
{
    struct stm_role *ro = &b->role[r];
    int fd = open(ro->file, O_RDONLY);
    if (fd < 0) { WHY("%s: no .pgz file", STM_ROLE_NAME[r]); return -1; }
    uint8_t h[24]; int rc = -1; uint8_t *t = NULL;
    int64_t fsz = fd_size(fd);
    uint64_t total = (uint64_t)b->frames * 4;
    uint32_t pages = (uint32_t)((total + STM_PAGE_BYTES - 1) / STM_PAGE_BYTES);
    if (read_at(fd, 0, h, 24)) { WHY("%s: short header", STM_ROLE_NAME[r]); goto out; }
    if (!memcmp(h, "OVPGZ003", 8)) { WHY("%s: 96 kHz profile (OVPGZ003), not read yet", STM_ROLE_NAME[r]); goto out; }
    if (memcmp(h, "OVPGZ004", 8)) { WHY("%s: magic %.8s", STM_ROLE_NAME[r], h[0] >= 0x20 && h[0] < 0x7f ? (char *)h : "?"); goto out; }
    if (be32(h + 8) != STM_PAGE_BYTES || be32(h + 12) != pages || be64(h + 16) != total) {
        WHY("%s: header %u bytes x %u pages, total %llu (index: %u frames)", STM_ROLE_NAME[r], be32(h + 8), be32(h + 12), (unsigned long long)be64(h + 16), b->frames); goto out;
    }
    size_t tb = 48u * pages;
    t = malloc(tb);
    if (!t) { WHY("%s: memory", STM_ROLE_NAME[r]); goto out; }
    if (read_at(fd, 24, t, tb)) { WHY("%s: table past the end of the file", STM_ROLE_NAME[r]); goto out; }
    stm_sha256 s; uint8_t d[32];
    stm_sha_init(&s); stm_sha_add(&s, h, 24); stm_sha_add(&s, t, tb); stm_sha_end(&s, d);
    if (memcmp(d, want, 32)) { WHY("%s: page table SHA-256 differs from index.json", STM_ROLE_NAME[r]); goto out; }
    uint64_t off = 24 + (uint64_t)tb;
    for (uint32_t i = 0; i < pages; i++) {
        const uint8_t *e = t + 48 * (size_t)i;
        uint32_t exp = i + 1 < pages ? STM_PAGE_BYTES : (uint32_t)(total - (uint64_t)STM_PAGE_BYTES * i);
        if (be64(e) != off || !be32(e + 8) || be32(e + 8) > exp + 65536u || be32(e + 12) != exp) { WHY("%s: page %u entry", STM_ROLE_NAME[r], i); goto out; }
        off += be32(e + 8);
    }
    if (fsz < 0 || (uint64_t)fsz != off) { WHY("%s: pages end at %llu, file %lld", STM_ROLE_NAME[r], (unsigned long long)off, (long long)fsz); goto out; }
    ro->pages = pages; ro->table = t; t = NULL;
    rc = 0;
out:
    free(t); close(fd);
    return rc;
}

static int check_wav(struct stm_bank *b, int r, const uint8_t want[32], char *why, size_t wn)
{
    struct stm_role *ro = &b->role[r];
    int fd = open(ro->file, O_RDONLY);
    if (fd < 0) { WHY("%s: no .wav file", STM_ROLE_NAME[r]); return -1; }
    uint8_t h[44]; int rc = -1;
    int64_t fsz = fd_size(fd);
    uint32_t data = b->frames * 4;
    if (read_at(fd, 0, h, 44)) { WHY("%s: short header", STM_ROLE_NAME[r]); goto out; }
    if (memcmp(h, "RIFF", 4) || le32(h + 4) != data + 36 || memcmp(h + 8, "WAVEfmt ", 8) || le32(h + 16) != 16 ||
        le16(h + 20) != 1 || le16(h + 22) != 2 || le32(h + 24) != 44100 || le32(h + 28) != 176400 ||
        le16(h + 32) != 4 || le16(h + 34) != 16 || memcmp(h + 36, "data", 4) || le32(h + 40) != data) {
        WHY("%s: not the canonical 44.1 kHz s16 stereo header for %u frames", STM_ROLE_NAME[r], b->frames); goto out;
    }
    uint8_t d[32]; stm_sha(h, 44, d);
    if (memcmp(d, want, 32)) { WHY("%s: header SHA-256 differs from index.json", STM_ROLE_NAME[r]); goto out; }
    if (fsz != 44 + (int64_t)data) { WHY("%s: file %lld bytes, want %lld", STM_ROLE_NAME[r], (long long)fsz, 44 + (long long)data); goto out; }
    rc = 0;
out:
    close(fd);
    return rc;
}

/* -------------------------------- manifest -------------------------------- */

/* <dir>/overcue-manifest.json: top-level `headroom`. 1 = read, 0 = no file, -1 = refused */
static int manifest_headroom(struct stm_bank *b, char *why, size_t wn)
{
    char f[700]; snprintf(f, sizeof f, "%s/overcue-manifest.json", b->dir);
    struct rrp_fst st;
    if (rrp_file_stat(f, &st)) return 0;
    if (st.size <= 0 || st.size > (1 << 20)) { WHY("manifest size %lld", (long long)st.size); return -1; }
    int fd = open(f, O_RDONLY);
    if (fd < 0) { WHY("manifest open"); return -1; }
    char *buf = malloc((size_t)st.size + 1);
    int ok = buf && !read_at(fd, 0, buf, (size_t)st.size);
    close(fd);
    if (!ok) { free(buf); WHY("manifest read"); return -1; }
    js_t j = { buf, buf + st.size };
    if (st.size >= 3 && (unsigned char)buf[0] == 0xef && (unsigned char)buf[1] == 0xbb && (unsigned char)buf[2] == 0xbf) j.p += 3;
    int first = 1, r, have = 0, rc = -1; const char *k; size_t kn; double h = 0;
    if (js_obj_begin(&j)) { WHY("manifest: not a JSON object"); goto out; }
    while ((r = js_obj_next(&j, &first, &k, &kn)) == 1) {
        if (key_is(k, kn, "headroom")) {
            size_t used;
            if (have++ || stm_json_number(j.p, (size_t)(j.e - j.p), &h, &used)) { WHY("manifest: bad headroom"); goto out; }
            j.p += used;
        } else if (js_skip(&j, 1)) { WHY("manifest: bad JSON"); goto out; }
    }
    if (r < 0) { WHY("manifest: bad JSON"); goto out; }
    if (!have) { WHY("manifest: no headroom"); goto out; }
    if (!(h >= 0.05 && h <= 1.0)) { WHY("manifest: headroom %.4f outside 0.05 ... 1", h); goto out; }
    b->headroom = (float)h;
    rc = 1;
out:
    free(buf);
    return rc;
}

/* --------------------------------- find ----------------------------------- */

void stm_bank_free(struct stm_bank *b)
{
    for (int r = 0; r < STM_NROLES; r++) free(b->role[r].table);
    memset(b->role, 0, sizeof b->role);
    b->fmt = STM_FMT_NONE;
}

static int cmp_u32(const void *a, const void *b) { uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return x < y ? -1 : x > y; }
int stm_index_ids(const char *mount, uint32_t **ids, uint32_t *n)
{
    *ids = NULL; *n = 0;
    char f[700]; struct rrp_fst st;
    snprintf(f, sizeof f, "%s/CDJMODS/index.json", mount);
    if (rrp_file_stat(f, &st)) return 0;
    if (st.size <= 0 || st.size > (int64_t)STM_INDEX_MAX) return -1;
    int fd = open(f, O_RDONLY);
    if (fd < 0) return -1;
    char *buf = malloc((size_t)st.size + 1);
    int ok = buf && !read_at(fd, 0, buf, (size_t)st.size);
    close(fd);
    if (!ok) { free(buf); return -1; }
    buf[st.size] = 0;
    js_t j = { buf, buf + st.size };
    if (st.size >= 3 && (unsigned char)buf[0] == 0xef && (unsigned char)buf[1] == 0xbb && (unsigned char)buf[2] == 0xbf) j.p += 3;
    uint32_t *v = NULL, nv = 0, cap = 0; int first = 1, r, schema = 0, bad = 0; const char *k; size_t kn;
    if (js_obj_begin(&j)) bad = 1;
    while (!bad && (r = js_obj_next(&j, &first, &k, &kn)) == 1) {
        if (key_is(k, kn, "schema")) { char s[64]; schema = !js_string(&j, s, sizeof s) && !strcmp(s, "overcue-index/1"); if (!schema) bad = 1; }
        else if (key_is(k, kn, "tracks")) {
            int f2 = 1, r2; const char *k2; size_t kn2;
            if (js_obj_begin(&j)) { bad = 1; break; }
            while ((r2 = js_obj_next(&j, &f2, &k2, &kn2)) == 1) {
                uint64_t x = 0; size_t i = 0;
                for (; i < kn2 && k2[i] >= '0' && k2[i] <= '9' && x <= 0xffffffffu; i++) x = x * 10 + (uint64_t)(k2[i] - '0');
                if (kn2 && i == kn2 && x <= 0xffffffffu) {
                    if (nv == cap) { uint32_t *nw = realloc(v, (cap = cap ? cap * 2 : 256) * sizeof *v); if (!nw) { bad = 1; break; } v = nw; }
                    v[nv++] = (uint32_t)x;
                }
                if (js_skip(&j, 1)) { bad = 1; break; }
            }
            if (r2 < 0) bad = 1;
        } else if (js_skip(&j, 1)) bad = 1;
    }
    free(buf);
    if (bad || !schema) { free(v); return -1; }
    if (nv) qsort(v, nv, sizeof *v, cmp_u32);
    *ids = v; *n = nv;
    return 1;
}

int stm_bank_find(const char *root, int kind, uint32_t id, const char *path, struct stm_bank *b, char *why, size_t wn)
{
    memset(b, 0, sizeof *b);
    why[0] = 0;
    b->id = id;
    /* 1. the stick: <root>/usbN/<part>/... */
    size_t rl = strlen(root);
    if (!path || strncmp(path, root, rl) || path[rl] != '/' || strncmp(path + rl + 1, "usb", 3)) { WHY("not on a stick"); return STM_NONE; }
    const char *q = path + rl + 4;
    int n = *q == '1' ? 2 : *q == '2' ? 3 : 0;
    if (!n || q[1] != '/') { WHY("not on a stick"); return STM_NONE; }
    const char *part = q + 2, *rel = strchr(part, '/');
    if (!rel || rel == part || part[0] == '.') { WHY("not on a stick"); return STM_NONE; }
    if (n != kind) { WHY("device kind %d but the file is on usb%c", kind, *q); return STM_REFUSED; }
    char mount[512];
    if ((size_t)(rel - path) >= sizeof mount) { WHY("path too long"); return STM_REFUSED; }
    memcpy(mount, path, (size_t)(rel - path)); mount[rel - path] = 0;

    /* 2. index.json */
    char f[700];
    struct rrp_fst st;
    snprintf(f, sizeof f, "%s/CDJMODS/index-v2/current", mount);
    b->has_v2 = !rrp_file_stat(f, &st);
    snprintf(f, sizeof f, "%s/CDJMODS/index.json", mount);
    int r = index_load(f, b, why, wn);
    if (r == 0) { WHY("no CDJMODS/index.json on this stick"); return STM_NONE; }
    if (r < 0) return STM_REFUSED;
    char idstr[16]; snprintf(idstr, sizeof idstr, "%u", id);
    const char *vs = NULL, *ve = NULL;
    r = index_lookup(g_ix_buf, g_ix_n, idstr, &vs, &ve, why, wn);
    if (r == 0) { WHY("track %u not in index.json", id); return STM_NONE; }
    if (r < 0) return STM_REFUSED;

    /* 3. the entry */
    static struct entry en;                    /* worker thread only; 1.3 KB off the stack */
    if (entry_parse(vs, ve, &en, why, wn)) return STM_REFUSED;
    if (!en.have_bundle || !en.have_path || !en.have_frames || !en.have_pb || !en.have_tp) { WHY("entry: a field is missing (bundle, file_path, frames, page_bytes, three_part)"); return STM_REFUSED; }
    if (strlen(en.bundle) != 16) { WHY("entry: bundle is not 16 hex digits"); return STM_REFUSED; }
    for (int i = 0; i < 16; i++) if (!((en.bundle[i] >= '0' && en.bundle[i] <= '9') || (en.bundle[i] >= 'a' && en.bundle[i] <= 'f'))) { WHY("entry: bundle is not 16 hex digits"); return STM_REFUSED; }
    if (strcmp(en.file_path, rel)) { WHY("file_path %.120s is not the deck's %.120s", en.file_path, rel); return STM_REFUSED; }
    if (en.page_bytes != STM_PAGE_BYTES) { WHY("page_bytes %u", en.page_bytes); return STM_REFUSED; }
    if (!en.frames || en.frames > STM_MAX_PAGES * STM_PAGE_FRAMES) { WHY("frames %u", en.frames); return STM_REFUSED; }
    if (en.three_part != 1 && en.three_part != 2) { WHY("three_part %u", en.three_part); return STM_REFUSED; }
    if (en.have_sr && en.sample_rate != 44100) { WHY("sample_rate %u: 44.1 kHz banks only for now", en.sample_rate); return STM_REFUSED; }
    int want_fmt = STM_FMT_NONE;
    if (en.have_codec) {
        if (!strcmp(en.page_codec, "flac-44k1")) want_fmt = STM_FMT_FLAC;
        else if (!strcmp(en.page_codec, "wav-44k1")) want_fmt = STM_FMT_WAV;
        else { WHY("page_codec %s: 44.1 kHz FLAC or WAV banks only for now", en.page_codec); return STM_REFUSED; }
    }
    for (int i = 0; i < STM_NROLES; i++) if (!en.have_tsha[i]) { WHY("entry: no %s_page_table_sha256", ROLE_KEY[i]); return STM_REFUSED; }
    memcpy(b->bundle, en.bundle, 17);
    b->frames = en.frames; b->three_part = (int)en.three_part;
    snprintf(b->dir, sizeof b->dir, "%.480s/CDJMODS/stems/%s", mount, b->bundle);

    /* 4. the role files: all FLAC pages or all WAV */
    char pgz[700], wav[700];
    snprintf(pgz, sizeof pgz, "%s/stems-sidecar-%s.s16le.pgz", b->dir, STM_ROLE_NAME[0]);
    snprintf(wav, sizeof wav, "%s/stems-sidecar-%s.s16le.wav", b->dir, STM_ROLE_NAME[0]);
    b->fmt = !rrp_file_stat(pgz, &st) ? STM_FMT_FLAC : !rrp_file_stat(wav, &st) ? STM_FMT_WAV : STM_FMT_NONE;
    if (b->fmt == STM_FMT_NONE) { WHY("bundle %s: no vocal role file (.pgz or .wav)", b->bundle); stm_bank_free(b); return STM_REFUSED; }
    if (want_fmt && b->fmt != want_fmt) { WHY("bundle %s: page_codec %s but the role files are %s", b->bundle, en.page_codec, b->fmt == STM_FMT_FLAC ? ".pgz" : ".wav"); stm_bank_free(b); return STM_REFUSED; }
    for (int i = 0; i < STM_NROLES; i++) {
        snprintf(b->role[i].file, sizeof b->role[i].file, "%s/stems-sidecar-%s.s16le.%s", b->dir, STM_ROLE_NAME[i], b->fmt == STM_FMT_FLAC ? "pgz" : "wav");
        if ((b->fmt == STM_FMT_FLAC ? check_flac : check_wav)(b, i, en.tsha[i], why, wn)) {
            char w2[200]; snprintf(w2, sizeof w2, "bundle %s %s", b->bundle, why);
            stm_bank_free(b);
            WHY("%s", w2);
            return STM_REFUSED;
        }
    }
    /* 5. the manifest's headroom (step 4: our mix undoes it) */
    b->headroom = 1.0f;
    int m = manifest_headroom(b, why, wn);
    if (m < 0) { char w2[200]; snprintf(w2, sizeof w2, "bundle %s %s", b->bundle, why); stm_bank_free(b); WHY("%s", w2); return STM_REFUSED; }
    b->manifest = m;
    why[0] = 0;
    return STM_FOUND;
}
