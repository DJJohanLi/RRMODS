/* host_keys_test.c -- XDJ-RR Mods: host test of src/mods/keys/keys.c (Unicode sharp / flat, browser rows filled late).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * The deck records and the browser's list lines are stand-ins with the player's layout (+8 kind,
 * +32 length, +34 UTF-16); frames run through the real frame hook. See tests/host.h.
 */
#include "host.h"
int rrm_cfg(const char *k, char *o, size_t n) { (void)k; (void)o; (void)n; return 0; }
int rrm_inline_hook(uint32_t a, uint32_t b, uint32_t c, void *f, void **o) { (void)a; (void)b; (void)c; (void)f; (void)o; return -1; }
int rrm_call_hook_plain(uint32_t a, uint32_t b, void *f) { (void)a; (void)b; (void)f; return -1; }
static uint16_t t_gui[2][274], t_line[2][274], t_brw[2][2474]; static uintptr_t t_flag; static int t_sem = 7;
static int t_busy, t_pol, t_sig, t_upd;
static uintptr_t t_mq(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d) { (void)a; (void)b; (void)c; (void)d; return 0; }
static int t_polf(int id) { (void)id; t_pol++; if (t_busy) { t_pol--; return -50; } return 0; }
static int t_sigf(int id) { (void)id; t_sig++; return 0; }
static void t_updf(int d) { (void)d; t_upd++; }
#undef KEYS_GUI_REC
#undef KEYS_LINE_REC
#undef KEYS_SEM_VAR
#undef KEYS_POL_SEM
#undef KEYS_SIG_SEM
#undef KEYS_DECK_UPDATE
#undef KEYS_FRAME_FN
#undef KEYS_BRW_LINE
#undef KEYS_BRW_FLAG
#define KEYS_GUI_REC ((uintptr_t)t_gui)
#define KEYS_LINE_REC ((uintptr_t)t_line)
#define KEYS_SEM_VAR ((uintptr_t)&t_sem)
#define KEYS_POL_SEM ((uintptr_t)t_polf)
#define KEYS_SIG_SEM ((uintptr_t)t_sigf)
#define KEYS_DECK_UPDATE ((uintptr_t)t_updf)
#define KEYS_FRAME_FN ((uintptr_t)t_mq)
#define KEYS_BRW_LINE ((uintptr_t)t_brw)
#define KEYS_BRW_FLAG ((uintptr_t)&t_flag)
#include "../src/mods/keys/keys.c"

static int u16(const char *s, uint16_t *w)          /* test text: '\x01' = U+266F, '\x02' = U+266D */
{ int i = 0; for (; s[i]; i++) w[i] = s[i] == 1 ? 0x266f : s[i] == 2 ? 0x266d : (uint8_t)s[i]; w[i] = 0; return i; }
static void put_rec(uint16_t *r, unsigned kind, const char *s) { memset(r, 0, 548); r[4] = (uint16_t)kind; r[16] = (uint16_t)u16(s, r + 17); }
static int is(const uint16_t *r, const char *s) { uint16_t w[64]; int n = u16(s, w); return r[16] == n && !memcmp(r + 17, w, (size_t)n * 2 + 2); }
#define ROW(sd, i) (t_brw[sd] + 274 * (i))
static void frames(int n) { while (n--) h_frame(0, 0, 0, 0); }
static const char *db(const char *s)                /* the text the player's key lookup hands on, as ASCII */
{ static uint16_t w[32]; static char o[16]; u16(s, w); uintptr_t p = (uintptr_t)w; int r = translate(&p); if (r || !p) return "unchanged"; const uint16_t *q = (const uint16_t *)p; int i = 0; for (; q[i] && i < 15; i++) o[i] = (char)q[i]; o[i] = 0; return o; }
static const char *lib(const char *s) { static char o[16]; rrm_keys_text(s, o, sizeof o); return o; }

int main(void)
{
    tables(); g_live = 1; g_mode = g_brw_mode = K_CAMELOT;
    /* Unicode signs */
    static const char *const P[][2] = { {"F\1m","11A"},{"E\2m","2A"},{"B\2","6B"},{"D\2 minor","12A"},{"g\1min","1A"},{"C\1","3B"},{"F#m","11A"},{"Ebm","2A"},{"Bbm","3A"},{"Am","8A"} };
    int ok = 1; for (unsigned i = 0; i < sizeof P / sizeof *P; i++) { const char *g = db(P[i][0]); if (strcmp(g, P[i][1])) { ok = 0; printf("     %s -> %s, want %s\n", P[i][0], g, P[i][1]); } }
    CHECK(ok, "K1 keys with the Unicode sharp / flat from the player's database are read (F\xe2\x99\xafm = 11A, E\xe2\x99\xadm = 2A ...)");
    static const char *const N[] = { "\2", "8\2", "\1m", "A\1\1", "H\2", "Am\2" };
    ok = 1; for (unsigned i = 0; i < sizeof N / sizeof *N; i++) if (strcmp(db(N[i]), "unchanged")) { ok = 0; printf("     text %u taken for a key\n", i); }
    CHECK(ok, "K2 a sign in any other place is not a key: left as it is");
    CHECK(!strcmp(lib("F\xe2\x99\xafm"), "11A") && !strcmp(lib("E\xe2\x99\xadm"), "2A") && !strcmp(lib("A\xe2\x99\xad"), "4B"), "K3 the MODS library reads them in UTF-8 too");
    CHECK(!strcmp(lib("\xe2\x99\xad"), "\xe2\x99\xad") && !strcmp(lib("Fm\xe2\x99"), "Fm\xe2\x99"), "K3 text that is not a key comes back unchanged, also when it is cut off");
    put_rec(t_gui[0], 15, "F\1m"); put_rec(t_line[0], 15, "F\1m"); frames(8);
    CHECK(is(t_gui[0], "11A") && is(t_line[0], "11A"), "K4 a loaded deck with F\xe2\x99\xafm shows 11A");
    g_mode = K_ASIS; frames(8);
    CHECK(is(t_gui[0], "F\1m") && is(t_line[0], "F\1m"), "K4 AS EXPORTED: the deck shows F\xe2\x99\xafm again, exactly as it came");
    for (int i = 0; i < h_nlog && i < 256; i++) for (const char *q = h_log[i]; *q; q++) if (*q < 32 && *q >= 0) ok = 0;
    CHECK(ok, "K4 the log stays printable");

    /* issue #1: CAMELOT first, the list is filled afterwards */
    g_mode = K_CAMELOT; frames(16); t_flag = 0; int p0 = t_pol, s0 = t_sig;
    put_rec(ROW(0, 0), 15, "F#m"); put_rec(ROW(0, 1), 4, "Am - Intro Mix"); put_rec(ROW(0, 2), 7, "Em - 128.0 bpm"); put_rec(ROW(1, 8), 13, "140.0 bpm - E\2m");
    t_busy = 1; frames(40); CHECK(is(ROW(0, 0), "F#m") && t_flag == 0, "B1 the draw semaphore is busy: nothing is written");
    t_busy = 0; frames(24);
    CHECK(is(ROW(0, 0), "11A") && is(ROW(0, 2), "9A - 128.0 bpm") && is(ROW(1, 8), "140.0 bpm - 2A") && t_flag == 1, "B2 rows filled after the choice follow it, the browser is asked to redraw");
    CHECK(is(ROW(0, 1), "Am - Intro Mix"), "B2 a title is left alone");
    CHECK(t_pol - p0 == t_sig - s0 && t_pol - p0 == 1, "B2 one rewrite under the semaphore, given back");
    t_flag = 0; frames(400); CHECK(t_flag == 0 && t_pol - p0 == 1, "B3 a list at rest costs no semaphore and no redraw");
    int n = 0; for (int i = 0; i < 40; i++) { put_rec(ROW(0, 0), 15, "F#m"); t_flag = 0; frames(32); n += t_flag != 0; }
    printf("     stock put the text back 40 times: %d rewrites\n", n);
    CHECK(n >= 1 && n <= 4, "B4 if stock keeps putting its text back: at most 3 rewrites in 5 s");
    later(6000); frames(32); CHECK(is(ROW(0, 0), "11A"), "B4 the same list is followed again after 5 s");
    put_rec(ROW(0, 0), 15, "Cm"); frames(32); CHECK(is(ROW(0, 0), "5A"), "B4 and another list at once");
    g_mode = K_ASIS; frames(8); t_flag = 0; put_rec(ROW(0, 0), 15, "Gm"); frames(64); CHECK(is(ROW(0, 0), "Gm") && t_flag == 0, "B5 AS EXPORTED: rows stay as stock fills them");
    RESULT();
}
