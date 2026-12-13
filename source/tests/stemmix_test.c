/* stemmix_test.c -- bench for the stems mix (d30 step 4), ARM under qemu.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * A WAV bank with known PCM and an overcue-manifest.json on /dev/shm, the bank lookup
 * (stembank.c), the page cache (stemcache.c) and the mix (stemmix.c) with stub core services:
 * stock passes untouched while every stem is audible, the mix of the audible stems × 1 / headroom
 * at pos − shift, the fades, a page not ready (stock, then a fade in), the role mask, deck 2.
 * Then the source kinds (stemsrc.c) on synthetic file heads: MP3 LAME / ffmpeg / untagged / VBRI /
 * other encoder / 48 kHz, WAV, AIFF, FLAC with an ID3 tag, AAC, unknown types.
 *   gcc (arm) ... tests/stemmix_test.c src/mods/stems/stembank.c src/mods/stems/stemcache.c
 *       src/mods/stems/stemmix.c src/mods/stems/stemsrc.c src/platform/media.c
 *       third_party/dr_libs/dr_flac_impl.c -lm -lpthread
 */
#include "../src/core/rrm.h"
#include "../src/platform/decks.h"
#include "../src/mods/stems/stembank.h"
#include "../src/mods/stems/stemcache.h"
#include "../src/mods/stems/stemmix.h"
#include "../src/mods/stems/stemsrc.h"
#include "../src/mods/stems/sha256.h"
#include <math.h>
#include <stdarg.h>
#include <time.h>

/* ---- stub core services ---- */
long rrm_now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000L + t.tv_nsec / 1000000L; }
void rrm_log(const char *fmt, ...) { va_list a; va_start(a, fmt); printf("  log: "); vprintf(fmt, a); printf("\n"); va_end(a); }
int rrp_deck_transport(int deck, struct rrp_transport *out, uint32_t *seen) { return RRP_TR_ARG; }

static int fails, checks;
#define CHECK(c, msg) do { checks++; if (c) printf("PASS %s\n", msg); else { fails++; printf("FAIL %s\n", msg); } } while (0)

#define ROOT "/dev/shm/smx_test/media"
#define STICK ROOT "/usb1/sda1"
static const uint32_t FRAMES = 24 * 32768 + 500;       /* 25 pages: room past the 12-page window (d30 step 7) */
static const char *ROLEF[4] = { "vocal", "drums", "harmonics", "full-mix" };
static const char *ROLEK[4] = { "vocal", "drums", "harmonics", "full_mix" };
static int16_t *g_pcm[4];
static void hex(const uint8_t d[32], char o[65]) { for (int i = 0; i < 32; i++) sprintf(o + 2 * i, "%02x", d[i]); }

static int16_t smp(int r, uint32_t i, int ch)
{
    double v = 6000 * sin(i * (0.013 + 0.005 * r)) + 2000 * sin(i * 0.0009 * (r + 1)) + (r == 3 ? 3000 * sin(i * 0.002) : 0);
    return (int16_t)(ch ? v * 0.6 + 50 * r : v);
}

/* bundles: aaaa = WAV + manifest headroom 0.8; bbbb = WAV, no manifest; cccc = headroom 1.5;
 * dddd = manifest without headroom. Tracks 200..203. */
static void make_bank(void)
{
    system("rm -rf /dev/shm/smx_test; mkdir -p " STICK "/Contents");
    const char *bund[4] = { "aaaaaaaaaaaaaaaa", "bbbbbbbbbbbbbbbb", "cccccccccccccccc", "dddddddddddddddd" };
    const char *man[4] = { "{\"schema\": \"overcue-manifest/2\", \"roles\": {\"vocal\": {\"loudness_gain\": 1.0}}, \"headroom\": 0.8, \"x\": [1e-3]}", NULL,
                           "{\"headroom\": 1.5}", "{\"roles\": {}}" };
    static char tsha[4][65];
    for (int r = 0; r < 4; r++) {
        g_pcm[r] = malloc((size_t)FRAMES * 4);
        for (uint32_t i = 0; i < FRAMES; i++) { g_pcm[r][2 * i] = smp(r, i, 0); g_pcm[r][2 * i + 1] = smp(r, i, 1); }
    }
    for (int b = 0; b < 4; b++) {
        char dir[200], f[300], cmd[300];
        snprintf(dir, sizeof dir, STICK "/CDJMODS/stems/%s", bund[b]); snprintf(cmd, sizeof cmd, "mkdir -p %s", dir); system(cmd);
        for (int r = 0; r < 4; r++) {
            snprintf(f, sizeof f, "%s/stems-sidecar-%s.s16le.wav", dir, ROLEF[r]);
            uint32_t data = FRAMES * 4, rs = data + 36;
            uint8_t w[44] = { 'R','I','F','F', 0,0,0,0, 'W','A','V','E', 'f','m','t',' ', 16,0,0,0, 1,0, 2,0, 0x44,0xac,0,0, 0x10,0xb1,2,0, 4,0, 16,0, 'd','a','t','a' };
            memcpy(w + 4, &rs, 4); memcpy(w + 40, &data, 4);
            FILE *o = fopen(f, "wb"); fwrite(w, 1, 44, o); fwrite(g_pcm[r], 4, FRAMES, o); fclose(o);
            uint8_t d[32]; stm_sha(w, 44, d); hex(d, tsha[r]);
        }
        if (man[b]) { snprintf(f, sizeof f, "%s/overcue-manifest.json", dir); FILE *o = fopen(f, "wb"); fputs(man[b], o); fclose(o); }
    }
    FILE *j = fopen(STICK "/CDJMODS/index.json", "wb");
    fprintf(j, "{\"schema\": \"overcue-index/1\", \"tracks\": {");
    for (int t = 0; t < 4; t++) {
        fprintf(j, "%s\"%d\": {\"bundle\": \"%s\", \"file_path\": \"/Contents/t%d.wav\", \"frames\": %u, \"three_part\": 1, \"page_bytes\": 131072", t ? ", " : "", 200 + t, bund[t], t, FRAMES);
        for (int r = 0; r < 4; r++) fprintf(j, ", \"%s_page_table_sha256\": \"%s\"", ROLEK[r], tsha[r]);
        fprintf(j, "}");
    }
    fprintf(j, "}}\n"); fclose(j);
}
static void drain(void) { while (stc_work()) {} }

/* the stock block: a known signal per pos */
static void stock(uint32_t pos, float *out, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) { float v = (float)(((pos + i) * 7u) % 20000) / 32768.0f - 0.3f; out[2 * i] = v; out[2 * i + 1] = 0.5f * v; }
}
/* expected sum of the stems in mask at stems frame f, × scale */
static double want_mix(unsigned mask, uint32_t f, int ch, double scale)
{
    double s = 0;
    for (int r = 0; r < 3; r++) if (mask >> r & 1) s += g_pcm[r][2 * (size_t)f + ch];
    return s * scale;
}
static float g_out[2048 * 2], g_ref[2048 * 2];

/* ------------------------------ source kinds ------------------------------ */
static uint8_t g_f[200000];
static size_t mp3(int id3, int rate48, const char *tag, const char *enc, int vbri)
{
    size_t o = 0;
    memset(g_f, 0, sizeof g_f);
    if (id3) { memcpy(g_f, "ID3\x03\x00\x00\x00\x00\x07\x68", 10); o = 10 + 1000; }      /* syncsafe 0x3e8 = 1000 */
    for (int k = 0; k < 40; k++) {
        uint8_t *h = g_f + o;
        h[0] = 0xff; h[1] = 0xfb; h[2] = rate48 ? 0x94 : 0x90; h[3] = 0x64;               /* MPEG1 L3 128k, joint stereo */
        uint32_t len = rate48 ? 144u * 128000 / 48000 : 144u * 128000 / 44100;
        if (k == 0 && tag) {
            memcpy(h + 36, tag, 4); h[36 + 7] = 0x0f;                                          /* flags: frames, bytes, toc, quality */
            if (enc) memcpy(h + 36 + 8 + 4 + 4 + 100 + 4, enc, strlen(enc));
        }
        if (k == 0 && vbri) memcpy(h + 36, "VBRI", 4);
        o += len;
    }
    return o;
}

int main(void)
{
    make_bank();
    static struct stm_bank b0, b1, bx;
    char why[240];
    int rc = stm_bank_find(ROOT, 2, 200, STICK "/Contents/t0.wav", &b0, why, sizeof why);
    CHECK(rc == STM_FOUND && b0.manifest == 1 && fabsf(b0.headroom - 0.8f) < 1e-6f, "M1 manifest: headroom 0.8 read (top-level key after nested objects)");
    rc = stm_bank_find(ROOT, 2, 201, STICK "/Contents/t1.wav", &b1, why, sizeof why);
    CHECK(rc == STM_FOUND && b1.manifest == 0 && b1.headroom == 1.0f, "M2 no manifest: headroom 1.0");
    rc = stm_bank_find(ROOT, 2, 202, STICK "/Contents/t2.wav", &bx, why, sizeof why);
    CHECK(rc == STM_REFUSED && strstr(why, "headroom 1.5000 outside"), "M3 headroom 1.5: refused");
    rc = stm_bank_find(ROOT, 2, 203, STICK "/Contents/t3.wav", &bx, why, sizeof why);
    CHECK(rc == STM_REFUSED && strstr(why, "manifest: no headroom"), "M4 manifest without headroom: refused");
    double v; size_t u;
    CHECK(!stm_json_number("0.74134755,", 11, &v, &u) && fabs(v - 0.74134755) < 1e-12 && u == 10 && !stm_json_number("1e-3", 4, &v, &u) && fabs(v - 0.001) < 1e-15 &&
          stm_json_number("-.5", 3, &v, &u) && stm_json_number("1.", 2, &v, &u), "M5 JSON numbers by hand (fraction, exponent; bad forms refused)");

    /* deck 1: bank aaaa, shift 1105 (an ffmpeg MP3), headroom 0.8 */
    const int32_t SH = 1105; const double SC = 1.0 / 32768 / 0.8;
    smx_mode(SMX_SUM);                                         /* M7-M21: the step 4-9 mix (step 10: stems_mix = sum) */
    smx_attach(0, SH, b0.headroom);
    CHECK(stc_attach(0, &b0, why, sizeof why) == 0, "M6 attach deck 1");
    uint32_t pos = 3 * 32768 + 7000;                           /* stems frame pos − 1105, page 3 */
    stc_hint(0, pos - SH); drain();

    stock(pos, g_out, 64); memcpy(g_ref, g_out, 64 * 8);
    int r1 = smx_process(0, pos, g_out, 64);
    struct smx_stats st; smx_get_stats(0, &st);
    CHECK(r1 == 0 && !memcmp(g_out, g_ref, 64 * 8) && st.mixed == 0 && st.notready == 0, "M7 every stem audible: the stock block untouched (bit-exact), nothing read");

    /* step 5: a stem muted before the timing check confirms = stock, counted as waiting */
    smx_audible(0, 6);
    stock(pos, g_out, 64); memcpy(g_ref, g_out, 64 * 8);
    r1 = smx_process(0, pos, g_out, 64); smx_get_stats(0, &st);
    CHECK(r1 == 0 && !memcmp(g_out, g_ref, 64 * 8) && st.mixed == 0 && st.waiting == 1 && !smx_confirmed(0),
          "M7b vocal muted but the timing not confirmed yet: the stock block, counted as waiting");
    smx_audible(0, SMX_ALL); stock(pos, g_out, 64); smx_process(0, pos, g_out, 64);   /* back to the start state */
    smx_confirm(0, SH);
    smx_audible(0, 6);

    /* mute vocal: the first 256 frames fade from stock to drums + harmonics */
    double emax = 0; int mono = 1; double lastw = 2;
    for (int c = 0; c < 4; c++) {                              /* 4 calls x 64 = 256 frames of fade */
        uint32_t p = pos + 64 * c;
        stock(p, g_out, 64); memcpy(g_ref, g_out, 64 * 8);
        smx_process(0, p, g_out, 64);
        for (int i = 0; i < 64; i++) {
            double w = 1.0 - (64.0 * c + i + 1) / 256.0, gv = w;  /* w and the vocal gain both fall */
            for (int ch = 0; ch < 2; ch++) {
                double e = w * g_ref[2 * i + ch] + (1 - w) * (want_mix(6, p + i - SH, ch, SC) + gv * want_mix(1, p + i - SH, ch, SC));
                double d = fabs(e - g_out[2 * i + ch]); if (d > emax) emax = d;
            }
            if (w > lastw) mono = 0;
            lastw = w;
        }
    }
    CHECK(emax < 2e-5 && mono, "M8 mute vocal: a linear 256-frame fade from stock to the stems (vocal fading out with it)");
    printf("  fade max error %.2e\n", emax);
    emax = 0;
    for (int c = 0; c < 20; c++) {
        uint32_t p = pos + 256 + 25 * c;
        stock(p, g_out, 25); smx_process(0, p, g_out, 25);
        for (int i = 0; i < 25; i++) for (int ch = 0; ch < 2; ch++) { double d = fabs(want_mix(6, p + i - SH, ch, SC) - g_out[2 * i + ch]); if (d > emax) emax = d; }
    }
    CHECK(emax < 2e-6, "M9 after the fade: out = (drums + harmonics) / 32768 / headroom at pos - shift, in 25-frame calls");
    printf("  mix max error %.2e\n", emax);

    /* time-stretch pattern: three overlapping calls per block, also backwards */
    emax = 0;
    for (int c = 0; c < 30; c++) {
        uint32_t p = pos + 2000 - 300 * (c % 7) + 8 * (c % 3);
        stock(p, g_out, 64); smx_process(0, p, g_out, 64);
        for (int i = 0; i < 64; i++) for (int ch = 0; ch < 2; ch++) { double d = fabs(want_mix(6, p + i - SH, ch, SC) - g_out[2 * i + ch]); if (d > emax) emax = d; }
    }
    CHECK(emax < 2e-6, "M10 overlapping and backward reads (Master Tempo, reverse): every block at its own pos - shift");

    /* mute drums too, then all three: silence */
    smx_audible(0, 0);
    for (int c = 0; c < 8; c++) { stock(pos + 64 * c, g_out, 64); smx_process(0, pos + 64 * c, g_out, 64); }
    float mx = 0; for (int i = 0; i < 128; i++) if (fabsf(g_out[i]) > mx) mx = fabsf(g_out[i]);
    CHECK(mx < 1e-7f, "M11 all three muted: silence after the fade");

    /* back to all audible: fades to stock, then untouched again */
    smx_audible(0, SMX_ALL);
    for (int c = 0; c < 4; c++) { stock(pos + 64 * c, g_out, 64); smx_process(0, pos + 64 * c, g_out, 64); }
    stock(pos, g_out, 64); memcpy(g_ref, g_out, 64 * 8);
    r1 = smx_process(0, pos, g_out, 64);
    CHECK(r1 == 0 && !memcmp(g_out, g_ref, 64 * 8), "M12 all audible again: after the 256-frame fade the stock block passes untouched");

    /* page not ready: a jump to page 20 before the worker moves */
    smx_audible(0, 6);
    for (int c = 0; c < 4; c++) { stock(pos + 64 * c, g_out, 64); smx_process(0, pos + 64 * c, g_out, 64); }
    smx_get_stats(0, &st); uint32_t nr0 = st.notready;
    uint32_t far = 20 * 32768 + 100 + SH;
    stock(far, g_out, 64); memcpy(g_ref, g_out, 64 * 8);
    r1 = smx_process(0, far, g_out, 64);
    smx_get_stats(0, &st);
    {   /* step 8: no hard cut. Stock fades in over 256 frames from the last stems sample put out */
        double held = want_mix(6, pos + 255 - SH, 0, SC), w1 = 1.0 / 256;
        double e = w1 * g_ref[0] + (1 - w1) * held;
        CHECK(r1 == 1 && fabs(e - g_out[0]) < 2e-5 && st.notready == nr0 + 1,
              "M13 a jump past the cached pages: counted; stock fades in from the held stems sample (step 8: no hard cut, never silence)");
    }
    for (int c = 1; c < 4; c++) { stock(far, g_out, 64); smx_process(0, far, g_out, 64); }
    stock(far, g_out, 64); memcpy(g_ref, g_out, 64 * 8);
    r1 = smx_process(0, far, g_out, 64);
    CHECK(r1 == 0 && !memcmp(g_out, g_ref, 64 * 8), "M13b after the 256-frame fade: the stock block untouched");
    stc_hint(0, far - SH); drain();
    stock(far, g_out, 64); memcpy(g_ref, g_out, 64 * 8);
    smx_process(0, far, g_out, 64);
    double w0 = 1.0 - 1.0 / 256;
    double e0 = w0 * g_ref[0] + (1 - w0) * want_mix(6, far - SH, 0, SC);
    CHECK(fabs(e0 - g_out[0]) < 2e-5, "M14 once the pages are in: the stems fade in from stock again");

    /* before the stems start: pos < shift */
    stock(100, g_out, 64); memcpy(g_ref, g_out, 64 * 8);
    for (int c = 0; c < 4; c++) { stock(100, g_out, 64); smx_process(0, 100, g_out, 64); }   /* step 8: the fade from the held sample first */
    stock(100, g_out, 64); memcpy(g_ref, g_out, 64 * 8);
    CHECK(smx_process(0, 100, g_out, 64) == 0 && !memcmp(g_out, g_ref, 64 * 8), "M15 pos before the shift (first 25 ms of an ffmpeg MP3): stock (after a 256-frame fade)");
    /* a call longer than SMX_MAXN */
    stc_hint(0, pos - SH); drain();
    static float big[1500 * 2]; stock(pos, big, 1500); float b0v = big[0];
    CHECK(smx_process(0, pos, big, 1500) == 0 && big[0] == b0v, "M16 a call over 1024 frames: stock");

    /* role mask: vocal not cached any more; with vocal muted (and faded) the mix still plays */
    for (int c = 0; c < 8; c++) { stock(pos + 64 * c, g_out, 64); smx_process(0, pos + 64 * c, g_out, 64); }
    stc_roles(0, 0xe);
    uint32_t p7 = 23 * 32768 + 50 + SH;                      /* page 23: slot 3 (20-page window), which holds page 3 for vocal */
    stc_hint(0, p7 - SH); drain();
    for (int c = 0; c < 6; c++) { stock(p7, g_out, 64); smx_process(0, p7, g_out, 64); }
    emax = 0; for (int i = 0; i < 64; i++) { double d = fabs(want_mix(6, p7 + i - SH, 0, SC) - g_out[2 * i]); if (d > emax) emax = d; }
    int16_t tmp[50];
    CHECK(stc_read(0, 0, p7 - SH, 25, tmp) == -1 && emax < 2e-6, "M17 a muted, faded-out stem is not read (its page can be missing)");
    smx_audible(0, 7 & ~2u);                                   /* vocal on again, drums off: vocal pages missing */
    for (int c = 0; c < 4; c++) { stock(p7, g_out, 64); smx_process(0, p7, g_out, 64); }
    stock(p7, g_out, 64); memcpy(g_ref, g_out, 64 * 8);
    CHECK(smx_process(0, p7, g_out, 64) == 0 && !memcmp(g_out, g_ref, 64 * 8), "M18 a stem turned on whose page is missing: a fade to stock, then stock, never a gap");
    {   /* step 8: two readers of one deck keep their own fades: reader 1 parked at a missing page
         * does not disturb reader 0 playing steady stems */
        stc_roles(0, 15); smx_audible(0, 6);
        stc_hint(0, pos - SH); drain();
        for (int c = 0; c < 8; c++) { stock(pos + 64 * c, g_out, 64); smx_process_at(0, 0, pos + 64 * c, g_out, 64); }
        uint32_t q = pos + 512;
        stock(far, g_out, 64); smx_process_at(0, 1, far, g_out, 64);            /* reader 1 misses */
        stock(q, g_out, 64);
        smx_process_at(0, 0, q, g_out, 64);
        emax = 0; for (int i = 0; i < 64; i++) { double dd = fabs(want_mix(6, q + i - SH, 0, SC) - g_out[2 * i]); if (dd > emax) emax = dd; }
        struct smx_stats s1; smx_get_slot_stats(0, 1, &s1);
        CHECK(emax < 2e-6 && s1.notready >= 1, "M19b two readers: a miss of reader 1 (parked elsewhere) leaves reader 0's steady stems untouched (step 8)");
    }
    stc_roles(0, 15);

    /* deck 2 on its own: bank bbbb (no manifest, headroom 1), shift 0, all audible */
    smx_attach(1, 0, b1.headroom); stc_attach(1, &b1, why, sizeof why); smx_confirm(1, 0);
    stc_hint(1, 32768); drain();
    stock(32768, g_out, 64); memcpy(g_ref, g_out, 64 * 8);
    CHECK(smx_process(1, 32768, g_out, 64) == 0 && !memcmp(g_out, g_ref, 64 * 8), "M19 deck 2 independent: its stems all audible, stock untouched");
    smx_audible(1, 1);
    for (int c = 0; c < 4; c++) { stock(32768 + 64 * c, g_out, 64); smx_process(1, 32768 + 64 * c, g_out, 64); }
    stock(40000, g_out, 64); smx_process(1, 40000, g_out, 64);
    emax = 0; for (int i = 0; i < 64; i++) { double d = fabs(want_mix(1, 40000 + i, 1, 1.0 / 32768) - g_out[2 * i + 1]); if (d > emax) emax = d; }
    CHECK(emax < 2e-6, "M20 deck 2 vocal only, headroom 1, shift 0");

    /* speed of one 64-frame mixed call (three stems) */
    long t0 = rrm_now_ms(); int nc = 0;
    while (rrm_now_ms() - t0 < 300) for (int k = 0; k < 100; k++, nc++) { stock(40000, g_out, 64); smx_process(1, 40000, g_out, 64); }
    long ms = rrm_now_ms() - t0;
    long t1 = rrm_now_ms(); int ns = 0;
    while (rrm_now_ms() - t1 < 300) for (int k = 0; k < 100; k++, ns++) stock(40000, g_out, 64);
    long ms2 = rrm_now_ms() - t1;
    printf("  speed: %.1f us per 64-frame mixed call (qemu, after taking off the test's own stock fill %.1f us; ~2,600 calls/s per deck on the unit)\n",
           1000.0 * ms / nc - 1000.0 * ms2 / ns, 1000.0 * ms2 / ns);
    stc_detach(0, "unloaded"); stc_detach(1, "unloaded");
    smx_attach(0, SH, b0.headroom);                          /* a new load resets every reader's fade (step 8) */
    CHECK(smx_process(0, pos, g_out, 64) == 0, "M21 detached, then attached again: stock (fades reset)");

    /* ---- step 10 (b): the reader's last block reused; the same samples as the full path ---- */
    stc_attach(0, &b0, why, sizeof why); smx_confirm(0, SH);
    stc_hint(0, pos - SH); drain();
    smx_audible(0, 6);
    for (int c = 0; c < 8; c++) for (int jj = 0; jj < 2; jj++) { stock(pos + 64 * c, g_out, 64); smx_process_at(0, jj, pos + 64 * c, g_out, 64); }
    /* reader 0 with reuse, reader 1 without (the reference); bit-exact over a read pattern */
    #define CMP_PATTERN(P, N, CALLS) ({ int same_ = 1; \
        for (int c_ = 0; c_ < (CALLS); c_++) { uint32_t p_ = (P); \
            stock(p_, g_out, (N)); smx_process_at(0, 0, p_, g_out, (N)); \
            smx_test_reuse(0); stock(p_, g_ref, (N)); smx_process_at(0, 1, p_, g_ref, (N)); smx_test_reuse(1); \
            if (memcmp(g_out, g_ref, (size_t)(N) * 8)) same_ = 0; } same_; })
    struct smx_stats r0, r1s, ra;
    smx_get_slot_stats(0, 0, &r0);
    int same = CMP_PATTERN(pos + 600 + (uint32_t)c_, 25, 2000);               /* JuceALSA, Master Tempo off: 25 frames sliding by 1 */
    smx_get_slot_stats(0, 0, &ra); smx_get_slot_stats(0, 1, &r1s);
    uint32_t fr = ra.frames - r0.frames, ru = ra.reused - r0.reused;
    CHECK(same && ru >= fr * 23 / 25 && r1s.reused == 0, "M22 step 10: 25-frame reads sliding by 1 frame: the same samples as the full path, 24 of 25 frames reused");
    printf("  sliding: %u of %u frames reused\n", ru, fr);
    smx_get_slot_stats(0, 0, &r0);
    same = CMP_PATTERN(pos + 4000, 13, 300);                                  /* a paused deck: 13 frames at one place */
    smx_get_slot_stats(0, 0, &ra);
    CHECK(same && ra.reused - r0.reused >= 13 * 299, "M23 step 10: a paused deck (13 frames again and again): the last block, nothing read again");
    same = CMP_PATTERN(pos + 9000 - (uint32_t)c_ * 3, 25, 400);               /* backwards (reverse play) */
    int same2 = CMP_PATTERN(pos + 3000 + (uint32_t)((c_ * 7919) % 20000), 64, 300);   /* jumps and the Master Tempo pattern */
    int same3 = CMP_PATTERN(pos + 5000 + (uint32_t)(c_ / 3) * 512 - (uint32_t)(c_ % 3) * 170, 512, 90);   /* FGPR: 512-frame overlapping reads */
    CHECK(same && same2 && same3, "M24 step 10: backward, jumping and 512-frame overlapping reads: the same samples as the full path");
    smx_audible(0, 4);                                                        /* a mute change mid-stream: fades, then steady again */
    same = CMP_PATTERN(pos + 700 + (uint32_t)c_, 25, 600);
    smx_audible(0, 6);
    same2 = CMP_PATTERN(pos + 1400 + (uint32_t)c_, 25, 600);
    CHECK(same && same2, "M25 step 10: a mute change while reading: the fades and the steady part after them match the full path");

    /* ---- step 10 (c): diff mode, out = stock − the muted stems ---- */
    smx_mode(SMX_DIFF);
    smx_audible(0, SMX_ALL);
    stock(pos, g_out, 64); memcpy(g_ref, g_out, 64 * 8);
    smx_get_stats(0, &st); uint32_t m0 = st.mixed;
    r1 = smx_process(0, pos, g_out, 64); smx_get_stats(0, &st);
    CHECK(r1 == 0 && !memcmp(g_out, g_ref, 64 * 8) && st.mixed == m0, "D1 diff mode, every stem audible: the stock block untouched, nothing read");
    smx_audible(0, 6);                                                        /* vocal muted */
    emax = 0;
    for (int c = 0; c < 4; c++) {
        uint32_t p = pos + 64 * c;
        stock(p, g_out, 64); memcpy(g_ref, g_out, 64 * 8);
        smx_process(0, p, g_out, 64);
        for (int i = 0; i < 64; i++) { double gv = 1.0 - (64.0 * c + i + 1) / 256.0;
            for (int ch = 0; ch < 2; ch++) { double e = g_ref[2 * i + ch] - (1 - gv) * want_mix(1, p + i - SH, ch, SC), dd = fabs(e - g_out[2 * i + ch]); if (dd > emax) emax = dd; } }
    }
    CHECK(emax < 2e-5, "D2 mute vocal: out = stock − (1 − g) · vocal, g falling linearly over 256 frames");
    emax = 0;
    for (int c = 0; c < 40; c++) {
        uint32_t p = pos + 256 + 25 * c;
        stock(p, g_out, 25); memcpy(g_ref, g_out, 25 * 8); smx_process(0, p, g_out, 25);
        for (int i = 0; i < 25; i++) for (int ch = 0; ch < 2; ch++) { double dd = fabs(g_ref[2 * i + ch] - want_mix(1, p + i - SH, ch, SC) - g_out[2 * i + ch]); if (dd > emax) emax = dd; }
    }
    CHECK(emax < 2e-6, "D3 after the fade: out = stock − vocal / 32768 / headroom at pos − shift");
    stc_roles(0, 1); drain();                                                 /* only the muted stem cached */
    smx_audible(0, 4);                                                        /* vocal and drums muted: drums not cached yet = a miss */
    stock(pos + 2000, g_out, 64); memcpy(g_ref, g_out, 64 * 8);
    smx_get_stats(0, &st); nr0 = st.notready;
    r1 = smx_process(0, pos + 2000, g_out, 64); smx_get_stats(0, &st);
    {   double held = want_mix(1, pos + 256 + 25 * 39 + 24 - SH, 0, SC), e = g_ref[0] - (1 - 1.0 / 256) * held;
        CHECK(r1 == 1 && st.notready == nr0 + 1 && fabs(e - g_out[0]) < 2e-5, "D4 a second stem muted whose pages are not cached: counted; the held subtraction fades out (stock in 256 frames, no cut)"); }
    for (int c = 0; c < 4; c++) { stock(pos + 2000, g_out, 64); smx_process(0, pos + 2000, g_out, 64); }
    stock(pos + 2000, g_out, 64); memcpy(g_ref, g_out, 64 * 8);
    CHECK(smx_process(0, pos + 2000, g_out, 64) == 0 && !memcmp(g_out, g_ref, 64 * 8), "D5 then the stock block untouched until the pages are in");
    stc_roles(0, 3); drain();
    for (int c = 0; c < 4; c++) { stock(pos + 2000 + 64 * c, g_out, 64); smx_process(0, pos + 2000 + 64 * c, g_out, 64); }
    emax = 0;
    for (int c = 0; c < 20; c++) {
        uint32_t p = pos + 2256 + 25 * c;
        stock(p, g_out, 25); memcpy(g_ref, g_out, 25 * 8); smx_process(0, p, g_out, 25);
        for (int i = 0; i < 25; i++) for (int ch = 0; ch < 2; ch++) { double dd = fabs(g_ref[2 * i + ch] - want_mix(3, p + i - SH, ch, SC) - g_out[2 * i + ch]); if (dd > emax) emax = dd; }
    }
    CHECK(emax < 2e-6, "D6 vocal and drums muted, only those two cached (harmonics never read): out = stock − (vocal + drums), after the fade in");
    for (int c = 0; c < 8; c++) { stock(pos + 2900, g_ref, 64); smx_process_at(0, 1, pos + 2900, g_ref, 64); }   /* the reference reader's fade too */
    smx_get_slot_stats(0, 0, &r0);
    same = CMP_PATTERN(pos + 3000 + (uint32_t)c_, 25, 1000);
    smx_get_slot_stats(0, 0, &ra);
    CHECK(same && ra.reused - r0.reused >= 24 * 999, "D7 diff mode, 25-frame reads sliding by 1: reused, the same samples as the full path");
    smx_audible(0, SMX_ALL);
    for (int c = 0; c < 4; c++) { stock(pos + 64 * c, g_out, 64); smx_process(0, pos + 64 * c, g_out, 64); }
    stock(pos, g_out, 64); memcpy(g_ref, g_out, 64 * 8);
    CHECK(smx_process(0, pos, g_out, 64) == 0 && !memcmp(g_out, g_ref, 64 * 8) && smx_roles_needed(0) == 0, "D8 every stem on again: after the fade the stock block untouched; no role needed");
    smx_audible(0, 2);
    CHECK(smx_roles_needed(0) == 5 && (smx_mode(SMX_SUM), smx_roles_needed(0) == 2), "D9 roles needed: diff = the muted ones (vocal + harmonics), sum = the audible one (drums)");
    smx_mode(SMX_DIFF); smx_audible(0, SMX_ALL);
    stc_detach(0, "unloaded");

    /* ---- source kinds ---- */
    struct stm_src s;
    size_t n = mp3(0, 0, "Info", "LAME3.100", 0);
    CHECK(!stm_src_shift_mem(".mp3", g_f, n, &s, why, sizeof why) && s.shift == 2257 && strstr(s.kind, "LAME Info frame (LAME3.100)"), "S1 LAME CBR MP3 (Info frame): shift 2257");
    n = mp3(1, 0, "Xing", "LAME3.100", 0);
    CHECK(!stm_src_shift_mem(".MP3", g_f, n, &s, why, sizeof why) && s.shift == 2257 && strstr(s.kind, "Xing"), "S2 LAME VBR (Xing) after an ID3v2 tag: shift 2257");
    n = mp3(1, 0, "Info", "Lavc58.35", 0);
    CHECK(!stm_src_shift_mem(".mp3", g_f, n, &s, why, sizeof why) && s.shift == 1105 && strstr(s.kind, "ffmpeg"), "S3 ffmpeg-tagged MP3 (Lavc): shift 1105");
    n = mp3(0, 0, NULL, NULL, 0);
    CHECK(!stm_src_shift_mem(".mp3", g_f, n, &s, why, sizeof why) && s.shift == 0, "S4 MP3 without an Info / Xing frame: shift 0");
    n = mp3(0, 0, NULL, NULL, 1);
    CHECK(stm_src_shift_mem(".mp3", g_f, n, &s, why, sizeof why) && strstr(why, "VBRI"), "S5 VBRI: refused (not measured)");
    n = mp3(0, 0, "Info", "GOGO", 0);
    CHECK(stm_src_shift_mem(".mp3", g_f, n, &s, why, sizeof why) && strstr(why, "encoder 'GOGO'"), "S6 an Info frame from another encoder: refused");
    n = mp3(0, 1, "Info", "LAME3.100", 0);
    CHECK(stm_src_shift_mem(".mp3", g_f, n, &s, why, sizeof why) && strstr(why, "48000 Hz"), "S7 48 kHz MP3: refused (not measured)");
    memset(g_f, 0x55, 8192);
    CHECK(stm_src_shift_mem(".mp3", g_f, 8192, &s, why, sizeof why) && strstr(why, "no Layer III frame"), "S8 not an MP3: refused");
    /* WAV: a LIST chunk before fmt */
    memset(g_f, 0, 200);
    memcpy(g_f, "RIFF\0\0\0\0WAVELIST\x04\0\0\0abcdfmt \x10\0\0\0\x01\0\x02\0\x44\xac\0\0", 40);
    CHECK(!stm_src_shift_mem(".wav", g_f, 200, &s, why, sizeof why) && s.shift == 0, "S9 WAV 44.1 kHz (fmt after a LIST chunk): shift 0");
    g_f[36] = 0x80; g_f[37] = 0xbb;
    CHECK(!stm_src_shift_mem(".wav", g_f, 200, &s, why, sizeof why) && s.shift == 4 && strstr(s.kind, "unconfirmed"), "S10 WAV 48 kHz: shift 4 (unconfirmed)");
    g_f[36] = 0x00; g_f[37] = 0x77; g_f[38] = 0x01;
    CHECK(stm_src_shift_mem(".wav", g_f, 200, &s, why, sizeof why) && strstr(why, "96000 Hz"), "S11 WAV 96 kHz: refused (not measured)");
    memset(g_f, 0, 200);
    memcpy(g_f, "FORM\0\0\0\0AIFFCOMM\0\0\0\x12\0\x02\0\0\0\0\0\x10\x40\x0e\xac\x44", 32);
    CHECK(!stm_src_shift_mem(".aiff", g_f, 200, &s, why, sizeof why) && s.shift == 0 && strstr(s.kind, "AIFF 44.1"), "S12 AIFF 44.1 kHz (80-bit rate): shift 0");
    memset(g_f, 0, 300);
    memcpy(g_f, "ID3\x04\0\0\0\0\0\x64", 10);
    memcpy(g_f + 110, "fLaC\x00\x00\x00\x22", 8);
    g_f[118 + 10] = 0x0a; g_f[118 + 11] = 0xc4; g_f[118 + 12] = 0x42;                     /* 44100 Hz, 2 ch */
    CHECK(!stm_src_shift_mem(".flac", g_f, 300, &s, why, sizeof why) && s.shift == 0 && strstr(s.kind, "FLAC 44.1"), "S13 FLAC with an ID3v2 tag in front: shift 0");
    CHECK(!stm_src_shift_mem(".m4a", g_f, 10, &s, why, sizeof why) && s.shift == 0, "S14 AAC (.m4a): shift 0");
    CHECK(stm_src_shift_mem(".ogg", g_f, 10, &s, why, sizeof why) && strstr(why, "file type .ogg"), "S15 another file type: refused");
    CHECK(stm_src_shift("/dev/shm/smx_test/none.mp3", &s, why, sizeof why) && strstr(why, "did not open"), "S16 a missing file: refused");

    /* real encoders (host lame and ffmpeg): the kinds the d29 run measured */
    system("cd /dev/shm/smx_test && ffmpeg -loglevel error -y -f lavfi -i 'sine=f=440:d=3' -ac 2 -ar 44100 src.wav && ffmpeg -loglevel error -y -f lavfi -i 'sine=f=440:d=3' -ac 2 -ar 48000 src48.wav"
           " && lame --quiet -b 320 src.wav lame_cbr.mp3 && lame --quiet -V 0 src.wav lame_vbr.mp3 && lame --quiet -t -b 320 src.wav lame_notag.mp3"
           " && ffmpeg -loglevel error -y -i src.wav -c:a libmp3lame -b:a 320k ff.mp3 && ffmpeg -loglevel error -y -i src.wav -c:a flac -ar 48000 f48.flac");
    static const struct { const char *f; int sh; const char *k; } R[] = {
        { "lame_cbr.mp3", 2257, "LAME Info" }, { "lame_vbr.mp3", 2257, "LAME Xing" }, { "lame_notag.mp3", 0, "without" },
        { "ff.mp3", 1105, "ffmpeg Info" }, { "src.wav", 0, "WAV 44.1" }, { "src48.wav", 4, "WAV 48" }, { "f48.flac", 4, "FLAC 48" } };
    int okr = 1;
    for (unsigned i = 0; i < sizeof R / sizeof R[0]; i++) {
        char f[200]; snprintf(f, sizeof f, "/dev/shm/smx_test/%s", R[i].f);
        int e = stm_src_shift(f, &s, why, sizeof why);
        printf("  %-15s %s\n", R[i].f, e ? why : s.kind);
        if (e || s.shift != R[i].sh || !strstr(s.kind, R[i].k)) okr = 0;
    }
    CHECK(okr, "S17 real files (host lame 3.100 CBR / VBR / -t, ffmpeg libmp3lame, WAV 44.1 / 48, FLAC 48): the expected kind and shift");

    printf("\n%d checks, RESULT %s (%d failures)\n", checks, fails ? "FAIL" : "ALL_PASS", fails);
    return fails ? 1 : 0;
}
