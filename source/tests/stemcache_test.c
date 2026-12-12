/* stemcache_test.c -- bench for the stems page cache (d30 step 3), ARM under qemu.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Builds real OverCue-style banks on /dev/shm (FLAC pages made by the host's ffmpeg, packed as
 * OVPGZ004 with real page PCM SHA-256s; a WAV bank with the same PCM), runs the bank lookup
 * (stembank.c) and the cache (stemcache.c) with stub core services, and checks:
 * the window around the play position, bit-exact reads across page edges, the last partial page,
 * moving and jumping, the transport fallback, the role mask, a reader thread racing the worker
 * (no torn block ever returned), a corrupt page (fail closed) and detach.
 * Step 7: the 12-page window, the play direction (reverse fills behind first) and the cue pages
 * (stc_set_cues: kept for the stem roles, read through the window miss, shared when two cues meet).
 *   gcc (arm) ... tests/stemcache_test.c src/mods/stems/stembank.c src/mods/stems/stemcache.c
 *       src/platform/media.c third_party/dr_libs/dr_flac_impl.c -lm -lpthread
 */
#include "../src/core/rrm.h"
#include "../src/platform/decks.h"
#include "../src/mods/stems/stembank.h"
#include "../src/mods/stems/stemcache.h"
#include "../src/mods/stems/sha256.h"
#include <math.h>
#include <stdarg.h>
#include <time.h>

/* ---- stub core services ---- */
static char g_log[64][300]; static int g_nlog;
static pthread_mutex_t g_lm = PTHREAD_MUTEX_INITIALIZER;
long rrm_now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000L + t.tv_nsec / 1000000L; }
void rrm_log(const char *fmt, ...)
{
    va_list a; va_start(a, fmt);
    pthread_mutex_lock(&g_lm);
    char *o = g_log[g_nlog % 64]; vsnprintf(o, 300, fmt, a); g_nlog++;
    printf("  log: %s\n", o);
    pthread_mutex_unlock(&g_lm);
    va_end(a);
}
static int g_tr_ms = -1;                 /* fake stock transport (elapsed ms), -1 = unavailable */
int rrp_deck_transport(int deck, struct rrp_transport *out, uint32_t *seen)
{
    if (g_tr_ms < 0) return RRP_TR_ARG;
    out->elapsed_ms = g_tr_ms; out->playing = 1; return 0;
}
static int log_has(const char *s) { int r = 0; pthread_mutex_lock(&g_lm); for (int i = 0; i < 64 && i < g_nlog; i++) if (strstr(g_log[i], s)) r = 1; pthread_mutex_unlock(&g_lm); return r; }

static int fails, checks;
#define CHECK(c, msg) do { checks++; if (c) printf("PASS %s\n", msg); else { fails++; printf("FAIL %s\n", msg); } } while (0)

/* ---- the bank ---- */
#define ROOT "/dev/shm/stc_test/media"
#define STICK ROOT "/usb1/sda1"
#define NPAGE 12
static const uint32_t FRAMES = NPAGE * 32768 + 1000;     /* 13 pages, the last one 1000 frames */
static const char *ROLEF[4] = { "vocal", "drums", "harmonics", "full-mix" };
static const char *ROLEK[4] = { "vocal", "drums", "harmonics", "full_mix" };
static int16_t *g_pcm[4];                /* expected PCM per role */

static int16_t smp(int r, uint32_t i, int ch)
{
    double v = 7000 * sin(i * (0.011 + 0.004 * r)) + 2500 * sin(i * 0.00071 * (r + 1)) + (int)((i * 2654435761u >> 24) & 63) - 32;
    return (int16_t)(ch ? v * 0.5 - 100 * r : v);
}
static void put_be32(uint8_t *b, uint32_t v) { b[0] = (uint8_t)(v >> 24); b[1] = (uint8_t)(v >> 16); b[2] = (uint8_t)(v >> 8); b[3] = (uint8_t)v; }
static void hex(const uint8_t d[32], char o[65]) { for (int i = 0; i < 32; i++) sprintf(o + 2 * i, "%02x", d[i]); }

static char g_tsha[2][4][65];            /* [0] FLAC, [1] WAV */
static int make_banks(void)
{
    system("rm -rf /dev/shm/stc_test; mkdir -p " STICK "/CDJMODS/stems/aaaaaaaaaaaaaaaa " STICK "/CDJMODS/stems/bbbbbbbbbbbbbbbb " STICK "/CDJMODS/stems/cccccccccccccccc " STICK "/Contents");
    uint32_t np = (FRAMES * 4 + 131071) / 131072;
    static uint8_t page[16][200000]; static uint32_t plen[16];
    for (int r = 0; r < 4; r++) {
        g_pcm[r] = malloc((size_t)FRAMES * 4);
        for (uint32_t i = 0; i < FRAMES; i++) { g_pcm[r][2 * i] = smp(r, i, 0); g_pcm[r][2 * i + 1] = smp(r, i, 1); }
        uint8_t *tbl = calloc(1, 24 + 48 * np);
        memcpy(tbl, "OVPGZ004", 8); put_be32(tbl + 8, 131072); put_be32(tbl + 12, np); put_be32(tbl + 16, 0); put_be32(tbl + 20, FRAMES * 4);
        uint64_t off = 24 + 48 * np;
        for (uint32_t p = 0; p < np; p++) {
            uint32_t exp = p + 1 < np ? 131072 : FRAMES * 4 - 131072 * p;
            FILE *o = fopen("/dev/shm/stc_test/pg.raw", "wb"); fwrite(g_pcm[r] + (size_t)p * 65536, 1, exp, o); fclose(o);
            if (system("ffmpeg -loglevel error -y -f s16le -ar 44100 -ac 2 -i /dev/shm/stc_test/pg.raw -c:a flac /dev/shm/stc_test/pg.flac")) return -1;
            FILE *i = fopen("/dev/shm/stc_test/pg.flac", "rb"); plen[p] = (uint32_t)fread(page[p], 1, sizeof page[p], i); fclose(i);
            uint8_t *e = tbl + 24 + 48 * p;
            put_be32(e, 0); put_be32(e + 4, (uint32_t)off); put_be32(e + 8, plen[p]); put_be32(e + 12, exp);
            stm_sha(g_pcm[r] + (size_t)p * 65536, exp, e + 16);
            off += plen[p];
        }
        char f[300];
        for (int b = 0; b < 2; b++) {        /* aaaa = good, cccc = drums page 2 corrupted */
            snprintf(f, sizeof f, STICK "/CDJMODS/stems/%s/stems-sidecar-%s.s16le.pgz", b ? "cccccccccccccccc" : "aaaaaaaaaaaaaaaa", ROLEF[r]);
            FILE *o = fopen(f, "wb"); fwrite(tbl, 1, 24 + 48 * np, o);
            for (uint32_t p = 0; p < np; p++) {
                if (b && r == 1 && p == 2) { page[p][plen[p] / 2] ^= 0x5a; fwrite(page[p], 1, plen[p], o); page[p][plen[p] / 2] ^= 0x5a; }
                else fwrite(page[p], 1, plen[p], o);
            }
            fclose(o);
        }
        uint8_t d[32]; stm_sha(tbl, 24 + 48 * np, d); hex(d, g_tsha[0][r]);
        free(tbl);
        /* WAV */
        snprintf(f, sizeof f, STICK "/CDJMODS/stems/bbbbbbbbbbbbbbbb/stems-sidecar-%s.s16le.wav", ROLEF[r]);
        uint32_t data = FRAMES * 4, rs = data + 36;
        uint8_t w[44] = { 'R','I','F','F', 0,0,0,0, 'W','A','V','E', 'f','m','t',' ', 16,0,0,0, 1,0, 2,0, 0x44,0xac,0,0, 0x10,0xb1,2,0, 4,0, 16,0, 'd','a','t','a' };
        memcpy(w + 4, &rs, 4); memcpy(w + 40, &data, 4);
        FILE *o = fopen(f, "wb"); fwrite(w, 1, 44, o); fwrite(g_pcm[r], 4, FRAMES, o); fclose(o);
        stm_sha(w, 44, d); hex(d, g_tsha[1][r]);
    }
    FILE *j = fopen(STICK "/CDJMODS/index.json", "wb");
    fprintf(j, "{\"schema\": \"overcue-index/1\", \"keyed_by\": \"export.pdb\", \"tracks\": {");
    const char *bund[3] = { "aaaaaaaaaaaaaaaa", "bbbbbbbbbbbbbbbb", "cccccccccccccccc" };
    const char *codec[3] = { "flac-44k1", "wav-44k1", "flac-44k1" };
    for (int t = 0; t < 3; t++) {
        fprintf(j, "%s\"%d\": {\"bundle\": \"%s\", \"file_path\": \"/Contents/t%d.flac\", \"frames\": %u, \"three_part\": 1, \"page_bytes\": 131072, \"sample_rate\": 44100, \"page_codec\": \"%s\"",
                t ? ", " : "", 100 + t, bund[t], t, FRAMES, codec[t]);
        for (int r = 0; r < 4; r++) fprintf(j, ", \"%s_page_table_sha256\": \"%s\"", ROLEK[r], g_tsha[t == 1][r]);
        fprintf(j, "}");
    }
    fprintf(j, "}}\n"); fclose(j);
    return 0;
}

/* read [f, f + n) of role r in chunks (25 / 64 frames as the player asks); 1 = all exact */
static int exact(int d, int r, uint32_t f, uint32_t n)
{
    static int16_t buf[64 * 2]; int k = 0;
    while (n) {
        uint32_t c = (k++ & 1) ? 64 : 25; if (c > n) c = n;
        if (stc_read(d, r, f, c, buf)) return 0;
        if (memcmp(buf, g_pcm[r] + 2 * (size_t)f, c * 4)) return 0;
        f += c; n -= c;
    }
    return 1;
}
static int drain(void) { int n = 0; while (stc_work()) n++; return n; }

/* reader thread: random reads while the worker moves; any returned block must be exact */
static volatile int g_run; static volatile uint32_t g_ok, g_miss, g_torn;
static void *reader(void *a)
{
    int16_t buf[64 * 2]; uint32_t x = 12345;
    while (g_run) {
        x = x * 1103515245u + 12345u;
        int r = (int)(x >> 8) % 4; uint32_t f = (x >> 4) % (FRAMES - 64);
        if (stc_read(0, r, f, 64, buf)) g_miss++;
        else if (memcmp(buf, g_pcm[r] + 2 * (size_t)f, 256)) g_torn++;
        else g_ok++;
    }
    return NULL;
}

int main(void)
{
    if (make_banks()) { printf("FAIL ffmpeg\n"); return 1; }
    static struct stm_bank b0, b1;
    char why[240];
    int rc = stm_bank_find(ROOT, 2, 100, STICK "/Contents/t0.flac", &b0, why, sizeof why);
    CHECK(rc == STM_FOUND && b0.fmt == STM_FMT_FLAC && b0.role[0].pages == 13, "C1 lookup: FLAC bank found, 13 pages (last 1000 frames)");
    if (rc != STM_FOUND) { printf("  why: %s\n", why); return 1; }

    CHECK(stc_read(0, 0, 0, 25, (int16_t[50]){0}) == -1 && !stc_live(0), "C2 before attach: not live, reads not ready");
    CHECK(stc_attach(0, &b0, why, sizeof why) == 0 && stc_live(0), "C3 attach: live");
    long t0 = rrm_now_ms(); int n = drain(); long ms = rrm_now_ms() - t0;
    struct stc_stats st; stc_get_stats(0, &st);
    printf("  window filled: %d pages in %ld ms (qemu), max %u ms per page\n", n, ms, st.max_ms);
    CHECK(n == 32 && st.pages == 32 && st.fails == 0, "C4 no position yet (no hint, no transport): window at page 0 = pages 0-7 x 4 roles = 32 pages");
    CHECK(log_has("STEMS_CACHE deck 1 ready: play page 0 in") && log_has("window (8 pages x 4 roles)") && log_has("0 cues known"), "C5 one ready line with the timings");
    int ok = 1;
    for (int r = 0; r < 4; r++) ok &= exact(0, r, 0, 8 * 32768);
    CHECK(ok, "C6 pages 0-7, all roles: bit-exact in 25 / 64-frame reads, across 7 page edges (FLAC decode + PCM SHA-256 checked)");
    CHECK(stc_read(0, 0, 8 * 32768 - 10, 25, (int16_t[50]){0}) == -1 && stc_read(0, 2, 9 * 32768, 25, (int16_t[50]){0}) == -1,
          "C7 a read reaching page 8 (not cached yet): not ready (caller plays stock)");

    /* the audio side moves on: hint at page 9 */
    stc_hint(0, 9 * 32768 + 500);
    n = drain(); stc_get_stats(0, &st);
    ok = 1; for (int r = 0; r < 4; r++) ok &= exact(0, r, 7 * 32768, FRAMES - 7 * 32768);
    CHECK(ok && n == 20, "C8 hint page 9: pages 8-12 filled (20 pages), the window 5-12 exact up to the end of the track (last partial page)");
    CHECK(stc_read(0, 0, 0, 25, (int16_t[50]){0}) == -1 && st.evicted == 4 && st.jumps == 1, "C9 page 12 took page 0's slot (direct-mapped, 12 slots: 4 replaced), page 0 not ready; one jump counted");
    CHECK(stc_read(0, 0, FRAMES - 10, 25, (int16_t[50]){0}) == -1 && stc_read(0, 0, FRAMES, 1, (int16_t[2]){0}) == -1, "C10 reads past the end of the track: not ready");
    ok = 1; for (int r = 0; r < 4; r++) ok &= exact(0, r, 1 * 32768, 7 * 32768);
    CHECK(ok, "C11 pages 1-7 (behind the window or still in their slots) exact");

    /* transport fallback: no fresh hint for 300 ms, stock elapsed = 5 s = page 6 */
    usleep(400000); g_tr_ms = 5000;
    drain();
    ok = 1; for (int r = 0; r < 4; r++) ok &= exact(0, r, 4 * 32768, 7 * 32768);
    CHECK(ok, "C12 no fresh hint: the stock elapsed time (5 s = page 6) moves the window to pages 2-12");
    g_tr_ms = -1;

    /* role mask: drop full-mix, jump back to the start */
    stc_roles(0, 7);
    stc_hint(0, 100);
    drain();
    ok = exact(0, 0, 0, 6 * 32768) && exact(0, 1, 0, 6 * 32768) && exact(0, 2, 0, 6 * 32768);
    CHECK(ok && stc_read(0, 3, 0, 25, (int16_t[50]){0}) == -1, "C13 role mask without full-mix: 3 roles cached at the start, full-mix not");
    stc_roles(0, 15);

    /* racing reader while the worker jumps around */
    pthread_t th; g_run = 1; pthread_create(&th, NULL, reader, NULL);
    uint32_t xs = 777;
    for (int i = 0; i < 40; i++) {
        xs = xs * 1103515245u + 12345u;
        stc_hint(0, (xs >> 8) % FRAMES);
        for (int k = 0; k < 6 && stc_work(); k++) usleep(1000);
    }
    drain(); usleep(100000); g_run = 0; pthread_join(th, NULL);
    printf("  reader: %u exact, %u not ready, %u torn\n", g_ok, g_miss, g_torn);
    CHECK(g_torn == 0 && g_ok > 100, "C14 a reader racing 40 jumps: every block it got was exact (none torn)");

    /* second deck: the WAV bank, both decks at once */
    rc = stm_bank_find(ROOT, 2, 101, STICK "/Contents/t1.flac", &b1, why, sizeof why);
    CHECK(rc == STM_FOUND && b1.fmt == STM_FMT_WAV, "C15 lookup: WAV bank found");
    stc_attach(1, &b1, why, sizeof why);
    stc_hint(1, 3 * 32768);
    drain();
    ok = stc_live(0); for (int r = 0; r < 4; r++) ok &= exact(1, r, 1 * 32768, 7 * 32768);
    CHECK(ok, "C16 deck 2 WAV: pages 1-8 exact (direct reads), deck 1 still live");

    /* corrupt page: drums page 2 of bank cccc */
    static struct stm_bank b2;
    rc = stm_bank_find(ROOT, 2, 102, STICK "/Contents/t2.flac", &b2, why, sizeof why);
    CHECK(rc == STM_FOUND, "C17 corrupt payload passes the lookup (only header + table are hashed there)");
    stc_detach(0, "new track"); stm_bank_free(&b0);
    CHECK(log_has("STEMS_CACHE deck 1 done (new track):"), "C18 detach logs the deck's page summary");
    stc_attach(0, &b2, why, sizeof why);
    stc_hint(0, 0);
    drain();
    CHECK(!stc_live(0) && stc_read(0, 0, 0, 25, (int16_t[50]){0}) == -1 && log_has("STEMS_CACHE deck 1 refused: drums page 2:"),
          "C19 drums page 2 fails its check (decode or PCM SHA-256): deck 1 not live, reads not ready, one log line");
    CHECK(stc_live(1) && exact(1, 2, 32768, 1000), "C20 deck 2 carries on");
    stc_detach(1, "unloaded");
    CHECK(!stc_live(1) && stc_read(1, 0, 32768, 25, (int16_t[50]){0}) == -1, "C21 unload: deck 2 not live");

    /* step 7: play direction. Deck 1 again with the good bank, jump to page 10, then play backwards */
    static struct stm_bank b3;
    rc = stm_bank_find(ROOT, 2, 100, STICK "/Contents/t0.flac", &b3, why, sizeof why);
    stc_detach(0, "new track"); stm_bank_free(&b2);
    stc_attach(0, &b3, why, sizeof why);
    stc_hint(0, 10 * 32768 + 30000); drain();
    for (uint32_t f = 10 * 32768 + 30000; f > 9 * 32768 + 20000; f -= 4096) { stc_hint(0, f); for (int k = 0; k < 3 && stc_work(); k++) {} }
    drain(); stc_get_stats(0, &st);
    ok = 1; for (int r = 0; r < 4; r++) ok &= exact(0, r, 2 * 32768, 10 * 32768);
    CHECK(ok && st.reverse >= 1, "C22 playing backwards from page 10 into 9: the window turns round (7 pages behind: 2-12 exact), page steps backwards counted");
    stc_hint(0, 4 * 32768); drain();
    for (uint32_t f = 4 * 32768; f < 4 * 32768 + 20000; f += 4096) { stc_hint(0, f); for (int k = 0; k < 3 && stc_work(); k++) {} }
    drain();
    ok = 1; for (int r = 0; r < 4; r++) ok &= exact(0, r, 0, 12 * 32768);
    CHECK(ok, "C23 forward again from page 4: pages 0-11 exact (4 behind, 7 ahead)");

    /* cue pages: a hot cue at 10:30000 (pages 10, 11) and the CUE point on the same page; play at page 0 */
    stc_hint(0, 0); drain();
    stc_get_stats(0, &st); uint32_t cp0 = st.cue_pages;
    uint32_t cues[STC_CUES]; for (int c = 0; c < STC_CUES; c++) cues[c] = STC_NOCUE;
    cues[0] = 10 * 32768 + 100; cues[1] = 10 * 32768 + 30000;
    stc_set_cues(0, cues); drain(); stc_get_stats(0, &st);
    CHECK(st.cue_pages - cp0 == 6, "C24 two cues on page 10: pages 10 and 11 x 3 stem roles read once (6 cue pages, the shared page not twice)");
    ok = exact(0, 0, 10 * 32768 + 30000, 4000) && exact(0, 1, 10 * 32768, 2 * 32768) && exact(0, 2, 10 * 32768 + 100, 32768);
    CHECK(ok, "C25 the cue pages read through (window or cue slot), exact across their page edge");
    stc_hint(0, 10 * 32768 + 30000);
    CHECK(exact(0, 0, 10 * 32768 + 30000, 2000) && exact(0, 2, 10 * 32768 + 30000, 2000), "C26 jump to the hot cue: its stems are there at once, before the worker has run");
    drain();
    stc_hint(0, 2 * 32768); drain();
    CHECK(exact(0, 1, 10 * 32768, 2 * 32768), "C27 back at page 2: the window moved on, the cue pages stay");
    cues[1] = STC_NOCUE; cues[0] = 3 * 32768; stc_set_cues(0, cues); drain(); stc_get_stats(0, &st);
    CHECK(st.cue_pages - cp0 == 12 && exact(0, 0, 3 * 32768, 2 * 32768), "C28 the CUE point moves to page 3: its two pages read for the 3 stem roles (kept even inside the window)");
    cues[2] = 12 * 32768 + 500; stc_set_cues(0, cues); drain();
    CHECK(exact(0, 2, 12 * 32768 + 500, FRAMES - 12 * 32768 - 500) && stc_read(0, 3, 12 * 32768 + 500, 25, (int16_t[50]){0}) == -1,
          "C28b hot cue B on page 12 (its window slot holds page 0): the stems come from the cue slot, the full mix is not kept there");
    /* step 8: the play-hint filter (stc_hint_play). Window at page 2; a reader parked at page 10
     * between the play reads must not pull the window there */
    for (int c = 0; c < STC_CUES; c++) cues[c] = STC_NOCUE;
    stc_set_cues(0, cues);
    stc_hint(0, 2 * 32768); drain();
    for (uint32_t i = 0; i < 2000; i++) { stc_hint_play(0, 2 * 32768 + i * 25, 25); stc_hint_play(0, 12 * 32768 + 7, 25); if (i % 50 == 0) stc_work(); }
    drain();
    CHECK(stc_read(0, 3, 12 * 32768 + 7, 25, (int16_t[50]){0}) == -1 && exact(0, 3, 3 * 32768, 32768),
          "C30 a reader parked at page 12 between the play reads (page 2-3): the window stays with the play reads (page 12 not read)");
    /* the far reader plays on (advancing) while the near one stands still: the window goes there */
    for (uint32_t i = 0; i < 2000; i++) { stc_hint_play(0, 3 * 32768 + 25000, 25); stc_hint_play(0, 11 * 32768 + i * 25, 25); if (i % 50 == 0) stc_work(); }
    drain();
    CHECK(exact(0, 3, 11 * 32768, FRAMES - 11 * 32768), "C31 the far reads play on while the near reader stands still (~0.19 s): the window moves to them");
    /* a plain jump: every read at page 3. Page 0's slot holds page 12 now (12 % 12) */
    int gone = stc_read(0, 3, 100, 25, (int16_t[50]){0}) == -1;
    for (uint32_t i = 0; i < 200; i++) { stc_hint_play(0, 3 * 32768 + i * 25, 25); if (i % 50 == 0) stc_work(); }
    drain();
    CHECK(gone && exact(0, 3, 0, 32768), "C32 a jump (all reads at page 3): the window follows after ~46 ms of reads (page 0 read again)");
    stc_detach(0, "unloaded");
    CHECK(log_has("for cues)") && log_has("pages played backwards") && log_has("reads elsewhere held back"), "C29 the summary line counts cue pages, jumps, backward page steps and held-back reads");

    /* step 9: a cue slot's page is not decoded again by the window */
    stc_attach(0, &b3, why, sizeof why);
    stc_hint(0, 0); drain();
    for (int c = 0; c < STC_CUES; c++) cues[c] = STC_NOCUE;
    cues[1] = 10 * 32768 + 100; stc_set_cues(0, cues); drain();
    stc_hint(0, 10 * 32768 + 200);
    stc_work(); stc_work();                                  /* deck 2 has no bank: both calls work on deck 1 */
    CHECK(exact(0, 3, 10 * 32768, 2 * 32768) && exact(0, 0, 10 * 32768, 2 * 32768),
          "C33 step 9: after the jump to the hot cue the first two decodes are the full mix of pages 10 and 11 (the stems are in the cue slots, not decoded again)");
    /* step 9: the audible stems first (stc_prio) */
    stc_detach(0, "new track");
    for (int c = 0; c < STC_CUES; c++) cues[c] = STC_NOCUE;
    stc_attach(0, &b3, why, sizeof why); stc_set_cues(0, cues);
    stc_prio(0, 6);                                          /* drums and harmonics audible (vocal muted) */
    stc_hint(0, 5 * 32768);
    for (int k = 0; k < 24; k++) stc_work();
    CHECK(exact(0, 1, 1 * 32768, FRAMES - 32768) && exact(0, 2, 1 * 32768, FRAMES - 32768) && stc_read(0, 0, 5 * 32768, 25, (int16_t[50]){0}) == -1,
          "C34 step 9: vocal muted: drums and harmonics fill the whole window (pages 1-12) before any vocal page");
    drain(); stc_prio(0, 0);
    CHECK(exact(0, 0, 1 * 32768, FRAMES - 32768), "C35 step 9: then the vocal pages follow");
    /* step 9: memory back to the system while no stems track is loaded */
    stc_detach(0, "unloaded");
    int rel1 = stc_release(0), rel2 = stc_release(0);
    stc_attach(0, &b3, why, sizeof why); stc_hint(0, 0); drain();
    CHECK(rel1 == 1 && rel2 == 0 && exact(0, 0, 0, 5 * 32768) && exact(0, 1, 2 * 32768, 32768) && stc_mem_bytes() > 0,
          "C36 step 9: unload gives the cache memory back once (madvise); the next track caches and reads exact again");
    stc_detach(0, "unloaded");

    printf("\n%d checks, RESULT %s (%d failures)\n", checks, fails ? "FAIL" : "ALL_PASS", fails);
    return fails ? 1 : 0;
}
