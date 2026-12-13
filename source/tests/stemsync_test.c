/* stemsync_test.c -- bench for the stems timing check (d30 step 5), ARM under qemu.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * 1. ssy_correlate on its own: music-like test signals (filtered noise and kick-like bursts), the
 *    shift found exactly anywhere in ± 4,096 frames, scaled and noisy copies, silence, a held tone
 *    (unclear), another track and a shift out of range (no match).
 * 2. The whole path with a WAV bank on /dev/shm (stembank.c, stemcache.c, stemmix.c, stemsync.c)
 *    and stub core services, calls as the unit makes them (64 frames, three overlapping reads per
 *    block): stock while unconfirmed, the measured shift replaces a wrong prediction, the stems
 *    mix at the measured shift afterwards, the full mix dropped from the cache, a quiet intro
 *    (retried), a jump while capturing, a stop while capturing, a bank that does not match the
 *    track (three misses, then stock until the next load).
 *   gcc (arm) ... tests/stemsync_test.c src/mods/stems/stembank.c src/mods/stems/stemcache.c
 *       src/mods/stems/stemmix.c src/mods/stems/stemsync.c src/platform/media.c
 *       third_party/dr_libs/dr_flac_impl.c -lm -lpthread
 */
#include "../src/core/rrm.h"
#include "../src/platform/decks.h"
#include "../src/mods/stems/stembank.h"
#include "../src/mods/stems/stemcache.h"
#include "../src/mods/stems/stemmix.h"
#include "../src/mods/stems/stemsync.h"
#include "../src/mods/stems/sha256.h"
#include <math.h>
#include <stdarg.h>
#include <time.h>

/* ---- stub core services; the log is kept for the checks ---- */
static char g_log[65536]; static size_t g_logn;
long rrm_now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000L + t.tv_nsec / 1000000L; }
void rrm_log(const char *fmt, ...)
{
    char l[600]; va_list a; va_start(a, fmt); vsnprintf(l, sizeof l, fmt, a); va_end(a);
    printf("  log: %s\n", l);
    if (g_logn + strlen(l) + 2 < sizeof g_log) { g_logn += (size_t)sprintf(g_log + g_logn, "%s\n", l); }
}
int rrp_deck_transport(int deck, struct rrp_transport *out, uint32_t *seen) { return RRP_TR_ARG; }
static int logged(const char *s) { return strstr(g_log, s) != NULL; }

static int fails, checks;
#define CHECK(c, msg) do { checks++; if (c) printf("PASS %s\n", msg); else { fails++; printf("FAIL %s\n", msg); } } while (0)

#define ROOT "/dev/shm/ssy_test/media"
#define STICK ROOT "/usb1/sda1"
static const uint32_t FRAMES = 14 * 32768 + 300;
static const char *ROLEF[4] = { "vocal", "drums", "harmonics", "full-mix" };
static const char *ROLEK[4] = { "vocal", "drums", "harmonics", "full_mix" };
static int16_t *g_pcm[2][4];                     /* [bank][role], stereo */

/* music-like: low-passed noise (a "pad"), brighter noise (a "vocal"), kicks every 20,672 frames
 * (128 BPM) with noise hats in between; seed picks the track */
static uint32_t g_rs;
static float rnd(void) { g_rs = g_rs * 1664525u + 1013904223u; return (float)(int32_t)g_rs / 2147483648.0f; }
static void make_track(int bank, uint32_t seed)
{
    for (int r = 0; r < 4; r++) g_pcm[bank][r] = calloc((size_t)FRAMES * 2, 2);
    g_rs = seed;
    float lp = 0, bp = 0;
    for (uint32_t i = 0; i < FRAMES; i++) {
        lp += 0.02f * (rnd() - lp);
        bp += 0.3f * (rnd() - bp);
        uint32_t b = i % 20672, h = i % 5168;
        float kick = b < 4000 ? sinf((float)b * 0.012f) * expf(-(float)b / 900.0f) : 0.0f;
        float hat = h < 300 ? rnd() * expf(-(float)h / 60.0f) : 0.0f;
        float voc = bp * (0.5f + 0.5f * sinf((float)i * 0.00007f));
        float v[3] = { 9000 * voc, 14000 * kick + 5000 * hat, 30000 * lp };
        for (int ch = 0; ch < 2; ch++) {
            float sum = 0;
            for (int r = 0; r < 3; r++) { float x = ch ? v[r] * 0.8f : v[r]; g_pcm[bank][r][2 * i + ch] = (int16_t)x; sum += (int16_t)x; }
            g_pcm[bank][3][2 * i + ch] = (int16_t)lrintf(sum * 0.8f);   /* the full mix = source × headroom 0.8 */
        }
    }
}

static void hex(const uint8_t d[32], char o[65]) { for (int i = 0; i < 32; i++) sprintf(o + 2 * i, "%02x", d[i]); }
/* aaaa = track 1 (headroom 0.8), bbbb = track 2 (another track; headroom 0.8). Tracks 300, 301. */
static void make_bank(void)
{
    system("rm -rf /dev/shm/ssy_test; mkdir -p " STICK "/Contents");
    const char *bund[2] = { "aaaaaaaaaaaaaaaa", "bbbbbbbbbbbbbbbb" };
    static char tsha[2][4][65];
    for (int b = 0; b < 2; b++) {
        char dir[200], f[300], cmd[300];
        snprintf(dir, sizeof dir, STICK "/CDJMODS/stems/%s", bund[b]); snprintf(cmd, sizeof cmd, "mkdir -p %s", dir); system(cmd);
        for (int r = 0; r < 4; r++) {
            snprintf(f, sizeof f, "%s/stems-sidecar-%s.s16le.wav", dir, ROLEF[r]);
            uint32_t data = FRAMES * 4, rs = data + 36;
            uint8_t w[44] = { 'R','I','F','F', 0,0,0,0, 'W','A','V','E', 'f','m','t',' ', 16,0,0,0, 1,0, 2,0, 0x44,0xac,0,0, 0x10,0xb1,2,0, 4,0, 16,0, 'd','a','t','a' };
            memcpy(w + 4, &rs, 4); memcpy(w + 40, &data, 4);
            FILE *o = fopen(f, "wb"); fwrite(w, 1, 44, o); fwrite(g_pcm[b][r], 4, FRAMES, o); fclose(o);
            uint8_t d[32]; stm_sha(w, 44, d); hex(d, tsha[b][r]);
        }
        snprintf(f, sizeof f, "%s/overcue-manifest.json", dir); FILE *o = fopen(f, "wb"); fputs("{\"headroom\": 0.8}", o); fclose(o);
    }
    FILE *j = fopen(STICK "/CDJMODS/index.json", "wb");
    fprintf(j, "{\"schema\": \"overcue-index/1\", \"tracks\": {");
    for (int t = 0; t < 2; t++) {
        fprintf(j, "%s\"%d\": {\"bundle\": \"%s\", \"file_path\": \"/Contents/t%d.wav\", \"frames\": %u, \"three_part\": 1, \"page_bytes\": 131072", t ? ", " : "", 300 + t, bund[t], t, FRAMES);
        for (int r = 0; r < 4; r++) fprintf(j, ", \"%s_page_table_sha256\": \"%s\"", ROLEK[r], tsha[t][r]);
        fprintf(j, "}");
    }
    fprintf(j, "}}\n"); fclose(j);
}

/* ---- the plain correlation ---- */
static float g_x[SSY_CAP], g_y[SSY_CAP + 2 * SSY_RANGE];
/* capture of track `tb` at RR pos start with true shift ts; y = full mix of bank yb around start − pred */
static int corr_case(int tb, int yb, uint32_t start, int32_t ts, int32_t pred, float gain, float noise, int32_t *got, struct ssy_res *res)
{
    g_rs = 777;
    for (uint32_t i = 0; i < SSY_CAP; i++) {
        int64_t f = (int64_t)start + i - ts;
        float v = f >= 0 && f < FRAMES ? (float)g_pcm[tb][3][2 * f] / 32768.0f / 0.8f : 0.0f;
        g_x[i] = v * gain + noise * rnd();
    }
    int64_t ylo = (int64_t)start - pred - SSY_RANGE, yhi = (int64_t)start - pred + SSY_CAP + SSY_RANGE;
    if (ylo < 0) ylo = 0;
    if (yhi > FRAMES) yhi = FRAMES;
    for (int64_t f = ylo; f < yhi; f++) g_y[f - ylo] = (float)g_pcm[yb][3][2 * f] / 32768.0f;
    int rc = ssy_correlate(g_x, SSY_CAP, g_y, (uint32_t)(yhi - ylo), res);
    *got = (int32_t)((int64_t)start - (ylo + res->o));
    return rc;
}

/* ---- the whole path ---- */
static void drain(void) { for (int i = 0; i < 400; i++) { int a = stc_work(), b = ssy_work(); if (!a && !b) break; } }
static int g_tb[2] = { 0, 0 };                    /* which track each deck "plays" */
static int32_t g_ts[2] = { 0, 0 };                /* the true shift of each deck */
static int g_quiet_until[2];                      /* stock is silent before this RR position */
static float g_out[64 * 2];
static void stock(int d, uint32_t pos, float *out, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        int64_t f = (int64_t)pos + i - g_ts[d];
        float l = 0, r = 0;
        if (f >= 0 && f < FRAMES && pos + i >= (uint32_t)g_quiet_until[d]) { l = (float)g_pcm[g_tb[d]][3][2 * f] / 32768.0f / 0.8f; r = (float)g_pcm[g_tb[d]][3][2 * f + 1] / 32768.0f / 0.8f; }
        out[2 * i] = l; out[2 * i + 1] = r;
    }
}
/* one getStreamAt call as stems.c does it */
static int call(int d, uint32_t pos, uint32_t n)
{
    stock(d, pos, g_out, n);
    int64_t f = smx_frame(d, pos);
    stc_hint(d, f < 0 ? 0 : (uint32_t)f);
    ssy_feed(d, pos, g_out, n);
    return smx_process(d, pos, g_out, n);
}
/* play from pos for frames: 64-frame blocks, three overlapping reads per block (time-stretch);
 * the worker runs every 16 blocks */
static uint32_t play(int d, uint32_t pos, uint32_t frames)
{
    for (uint32_t k = 0; k < frames; k += 64) {
        for (int c = 0; c < 3; c++) call(d, pos + c * 8, 64);
        pos += 64;
        if ((k / 64) % 16 == 15) drain();
    }
    drain();
    return pos;
}
/* mix check: g_out after a call at pos = (drums + harmonics) at pos − shift / 32768 / 0.8 */
static double mix_err(int d, uint32_t pos, int bank, int32_t sh)
{
    double e = 0;
    for (int i = 0; i < 64; i++)
        for (int ch = 0; ch < 2; ch++) {
            uint32_t f = pos + i - sh;
            double w = ((double)g_pcm[bank][1][2 * f + ch] + g_pcm[bank][2][2 * f + ch]) / 32768.0 / 0.8;
            double x = fabs(w - g_out[2 * i + ch]); if (x > e) e = x;
        }
    return e;
}

int main(void)
{
    make_track(0, 12345); make_track(1, 999);
    struct ssy_res res; int32_t got; int rc;

    /* ---------------- 1. the plain correlation ---------------- */
    int ok = 1;
    static const int32_t D[] = { 0, 1, -1, 37, -300, 1105, 2257, 4000, -4000, 4096, -4096 };
    for (unsigned i = 0; i < sizeof D / sizeof D[0]; i++) {
        rc = corr_case(0, 0, 5 * 32768 + 1234, 1105 + D[i], 1105, 1, 0, &got, &res);
        printf("  delta %+5d: rc %d shift %d corr %.5f second %.3f\n", (int)D[i], rc, (int)got, (double)res.corr, (double)res.second);
        if (rc != SSY_OK || got != 1105 + D[i] || res.corr < 0.999f) ok = 0;
    }
    CHECK(ok, "C1 the true shift found to the frame anywhere in +-4,096 frames of the prediction (corr >= 0.999)");
    rc = corr_case(0, 0, 9 * 32768, 2257, 2257, 0.37f, 0.003f, &got, &res);
    CHECK(rc == SSY_OK && got == 2257 && res.corr > 0.95f, "C2 a quieter copy (x 0.37) with noise at -50 dB: found");
    rc = corr_case(0, 0, 9 * 32768, 2257 + 5000, 2257, 1, 0, &got, &res);
    CHECK(rc == SSY_NOMATCH && res.corr < 0.8f, "C3 the true shift 5,000 frames off the prediction (outside the range): no match");
    rc = corr_case(1, 0, 6 * 32768, 0, 0, 1, 0, &got, &res);
    CHECK(rc == SSY_NOMATCH && res.corr < 0.5f, "C4 another track: no match");
    rc = corr_case(0, 0, 6 * 32768, 0, 0, 0.0005f, 0, &got, &res);
    CHECK(rc == SSY_QUIET, "C5 the capture nearly silent (-66 dB): quiet (retry later)");
    for (uint32_t i = 0; i < SSY_CAP; i++) g_x[i] = 0.3f * sinf((float)i * 0.05f);
    for (uint32_t i = 0; i < SSY_CAP + 2 * SSY_RANGE; i++) g_y[i] = 0.0f;
    CHECK(ssy_correlate(g_x, SSY_CAP, g_y, SSY_CAP + 2 * SSY_RANGE, &res) == SSY_QUIET, "C6 the full mix silent there: quiet");
    for (uint32_t i = 0; i < SSY_CAP + 2 * SSY_RANGE; i++) g_y[i] = 0.3f * sinf((float)i * 0.05f);
    CHECK(ssy_correlate(g_x, SSY_CAP, g_y, SSY_CAP + 2 * SSY_RANGE, &res) == SSY_AMBIG, "C7 a held tone (peaks every 126 frames): unclear, not confirmed");
    rc = corr_case(0, 0, 3000, 1105, 1105, 1, 0, &got, &res);
    CHECK(rc == SSY_OK && got == 1105, "C8 near the track start (the search window clipped at frame 0): found");
    long t0 = rrm_now_ms(); int nc = 0;
    while (rrm_now_ms() - t0 < 1000) { corr_case(0, 0, 7 * 32768, 1105, 1105, 1, 0, &got, &res); nc++; }
    printf("  speed: %.1f ms per check under qemu (incl. the test's own setup)\n", 1000.0 / nc);

    /* ---------------- 2. the whole path ---------------- */
    make_bank();
    static struct stm_bank b0, b1;
    char why[240];
    CHECK(stm_bank_find(ROOT, 2, 300, STICK "/Contents/t0.wav", &b0, why, sizeof why) == STM_FOUND &&
          stm_bank_find(ROOT, 2, 301, STICK "/Contents/t1.wav", &b1, why, sizeof why) == STM_FOUND, "P1 both banks found");

    /* deck 1: predicted 1105 (an ffmpeg MP3), true 1142; vocal muted from the load on */
    g_tb[0] = 0; g_ts[0] = 1142;
    smx_mode(SMX_SUM);                                        /* the step 4-9 mix (step 10: stems_mix = sum); P6 checks its samples */
    smx_attach(0, 1105, b0.headroom); stc_roles(0, 15);
    CHECK(stc_attach(0, &b0, why, sizeof why) == 0, "P2 deck 1 attached");
    smx_clear_stats(0); ssy_arm(0, 1105, b0.frames);
    smx_audible(0, 6);
    uint32_t pos = 2 * 32768;
    stc_hint(0, pos - 1105); drain();
    stock(0, pos, g_out, 64); float ref[128]; memcpy(ref, g_out, sizeof ref);
    call(0, pos, 64);
    CHECK(!memcmp(ref, g_out, sizeof ref) && !smx_confirmed(0), "P3 vocal muted, timing not confirmed yet: the stock block");
    pos = play(0, pos, 44100);
    struct ssy_stats ys; ssy_get_stats(0, &ys);
    CHECK(ys.confirmed && ys.shift == 1142 && smx_confirmed(0) && logged("STEMS_SYNC deck 1 confirmed: shift 1142 frames (predicted 1105, +37 frames from the prediction)"),
          "P4 confirmed within 1 s of play: the measured shift 1142 replaces the predicted 1105 (logged)");
    struct smx_stats ms; smx_get_stats(0, &ms);
    CHECK(ms.waiting > 0 && ms.mixed > 0, "P5 calls before the confirmation played stock (waiting), calls after it mixed");
    for (int i = 0; i < 6; i++) call(0, pos + 64 * i, 64);         /* past any fade */
    double e = mix_err(0, pos + 320, 0, 1142);
    CHECK(e < 2e-6, "P6 after the confirmation: out = drums + harmonics at pos - 1142 (the measured shift), not at the predicted one");
    pos = play(0, pos + 6 * 32768, 32768);                         /* pages 9-10: cached after the confirmation */
    int16_t tmp[64 * 2];
    uint32_t sf = pos - 1142;
    CHECK(stc_read(0, STM_FULL, sf, 64, tmp) == -1 && stc_read(0, STM_DRUMS, sf, 64, tmp) == 0, "P7 the full mix is no longer cached (drums still are)");

    /* deck 1 again: a quiet intro (the first 2 s of stock silent), then music */
    stc_detach(0, "new track"); ssy_stop(0);
    g_quiet_until[0] = 2 * 44100;
    smx_attach(0, 0, b0.headroom); stc_roles(0, 15); stc_attach(0, &b0, why, sizeof why); g_ts[0] = 0; ssy_arm(0, 0, b0.frames);
    pos = 0;
    for (int s = 0; s < 6 && !smx_confirmed(0); s++) { pos = play(0, pos, 22050); usleep(300000); drain(); }
    ssy_get_stats(0, &ys);
    CHECK(ys.confirmed && ys.shift == 0 && ys.quiet >= 1, "P8 a silent intro: quiet captures retried, then confirmed once the music starts");

    /* a jump while capturing: the capture restarts at the new place */
    stc_detach(0, "new track"); ssy_stop(0); g_quiet_until[0] = 0;
    smx_attach(0, 2257, b0.headroom); stc_roles(0, 15); stc_attach(0, &b0, why, sizeof why); g_ts[0] = 2257; ssy_arm(0, 2257, b0.frames);
    stc_hint(0, 32768); drain();
    for (int k = 0; k < 40; k++) call(0, 32768 + 64 * k, 64);     /* part of a window */
    ssy_get_stats(0, &ys);
    int before = ys.captures;
    stc_hint(0, 8 * 32768); drain();
    play(0, 8 * 32768, 22050);
    ssy_get_stats(0, &ys);
    CHECK(before == 0 && ys.confirmed && ys.shift == 2257 && ys.captures == 1, "P9 a jump (hot cue) during a capture: it restarts at the new place, one capture, confirmed");

    /* a stop while capturing, then a new load: the old capture never counts */
    stc_detach(0, "new track"); ssy_stop(0);
    smx_attach(0, 0, b0.headroom); stc_roles(0, 15); stc_attach(0, &b0, why, sizeof why); g_ts[0] = 0; ssy_arm(0, 0, b0.frames);
    for (int k = 0; k < 40; k++) call(0, 32768 + 64 * k, 64);
    ssy_stop(0);
    for (int k = 40; k < 200; k++) call(0, 32768 + 64 * k, 64);
    drain();
    ssy_get_stats(0, &ys);
    CHECK(ys.captures == 0 && !smx_confirmed(0), "P10 stopped (unload) during a capture: the capture is dropped, nothing confirmed");

    /* deck 2: the bank belongs to another track: three loud misses, then stock until the next load */
    g_tb[1] = 0; g_ts[1] = 0;
    smx_attach(1, 0, b1.headroom); stc_roles(1, 15); stc_attach(1, &b1, why, sizeof why); smx_clear_stats(1); ssy_arm(1, 0, b1.frames);
    smx_audible(1, 1);
    pos = 3 * 32768;
    for (int s = 0; s < 8; s++) { pos = play(1, pos, 22050); usleep(250000); drain(); }
    ssy_get_stats(1, &ys);
    CHECK(ys.refused && !ys.confirmed && ys.miss == 0 && logged("STEMS_SYNC deck 2 no match in 3 loud captures (round 1): stock for now, trying again every 5 s") &&
          logged("STEMS_SYNC deck 2 no match at"), "P11 a bank that does not match the track: 3 misses logged, then stock (step 12: for now)");
    stock(1, pos, g_out, 64); memcpy(ref, g_out, sizeof ref);
    call(1, pos, 64);
    smx_get_stats(1, &ms);
    CHECK(!memcmp(ref, g_out, sizeof ref) && ms.mixed == 0 && ms.waiting > 0, "P12 after the refusal: stock with drums and harmonics muted (never the wrong stems)");
    {   uint32_t c1 = ys.captures;
        usleep(5300000);
        for (int s = 0; s < 3; s++) { pos = play(1, pos, 22050); usleep(250000); drain(); }
        ssy_get_stats(1, &ys);
        CHECK(ys.captures > c1 && !ys.confirmed, "P13 step 12: after 5 s the next round of captures starts (no more \"stock until the next load\")");
        ssy_stop(1); ssy_arm(1, 2257, b1.frames);
        for (int s = 0; s < 3; s++) { play(1, 0, 22050); usleep(250000); drain(); }
        ssy_get_stats(1, &ys);
        CHECK(ys.captures >= 1 && ys.miss == 0 && ys.quiet >= 1, "P14 step 12: a no-match at the track's start (search window cut, the MP3 priming) is retried, not a miss");
    }
    stc_detach(0, "unloaded"); stc_detach(1, "unloaded"); ssy_stop(0); ssy_stop(1);

    printf("\n%d checks, RESULT %s (%d failures)\n", checks, fails ? "FAIL" : "ALL_PASS", fails);
    return fails ? 1 : 0;
}
