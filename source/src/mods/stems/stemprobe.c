/* stemprobe.c -- XDJ-RR Mods: stems unit test (build d29, research).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Watch only: plays nothing of ours. Setting `stemprobe = on` (default off).
 *
 * 1. Hook PcmReader::getStreamAt (vtable slot 0x3a7cd0, stock 0x3c41c), the
 *    one pull point between the player's ring and the time-stretch. The stock call runs first
 *    and its output is passed on untouched.
 *    - Summary per deck, at most one line per 10 s (STEM_N): calls, the sizes `n` seen, how
 *      often `pos` went backwards (reverse, scratch) or jumped (> 1 s), from the audio thread
 *      only (the thread that calls most, learned at run time; STEM_THREADS).
 *    - Captures (STEM_CAP): 3 s of the stock output on the track's own timeline, as s16 stereo,
 *      to RAM (/dev/shm/rrmods/stem-N.s16le). The loader copies them to RRMODS_LOG/attempt-N at
 *      the next stick insert. One capture starts at the first audio-thread call after a load,
 *      and one at each jump (hot cue, needle drop, jump back to 0:00), 4 per load, 24 per
 *      power-on. Offline, each capture is correlated with the WAV of the same track to see where
 *      the player's sample 0 is (expected: MP3 with an Info / Xing frame
 *      WAV + 2257, without one WAV + 1105, WAV / FLAC + 0).
 * 2. Decode timing (STEM_T): in a worker thread at low priority, three rounds (45 s, 3 min and
 *    6 min after load) read and decode 10 s of the vocal, drums and harmonics roles of the first
 *    OverCue FLAC bank (`.s16le.pgz`) and the first WAV bank (`.s16le.wav`) found under
 *    <stick>/CDJMODS/stems/, a new stretch each round (so not from the page cache). Read only.
 *    Logs milliseconds for reading and decoding, and whether a deck was playing.
 *
 * Audio-thread code: no locks, no allocation, no logging, no system calls.
 */
#include "../../core/rrm.h"
#include "../../platform/decks.h"
#include "../../platform/media.h"
#include "../../platform/peek.h"
#include <dirent.h>
#include <sys/resource.h>

#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_OGG
#define DR_FLAC_NO_WCHAR
#include "../../../third_party/dr_libs/dr_flac.h"          /* implementation: dr_flac_impl.c */

#define CAP_FRAMES   (3 * 44100)
#define CAP_WORDS    ((CAP_FRAMES + 31) / 32)
#define CAP_PER_LOAD 4
#define CAP_TOTAL    24
#define JUMP_FRAMES  44100u            /* a move of more than 1 s between calls = a jump */

typedef uint32_t (*fn_stream)(void *self, uint32_t pos, float *out, uint32_t n);
static fn_stream g_orig = (fn_stream)(uintptr_t)PCMR_STREAMAT;

/* the caller threads, by their TLS pointer (TPIDRURO: no system call) */
#define NTHR 6
static volatile uint32_t g_thr_id[NTHR], g_thr_calls[NTHR];
static volatile uint32_t g_audio_tls;   /* learned by the poll thread; 0 = not yet */

enum { CAP_IDLE = 0, CAP_ARMED, CAP_FILL, CAP_DONE };
static struct deck {
    volatile uint32_t reader;           /* this deck's PcmReader (Player + 0xc8), from the poll */
    /* audio thread */
    volatile uint32_t last_pos, last_n, seen;
    volatile uint32_t calls, back, jumps, nval[4], ncnt[4], nother;
    volatile uint32_t posmin, posmax;
    volatile int cap;                   /* CAP_* */
    volatile int cap_why;               /* 0 load, 1 jump */
    volatile uint32_t cap_start, cap_frames, cap_hi, cap_left;
    volatile uint32_t cap_from;         /* pos before the jump */
    /* poll thread */
    uint32_t state, id; int kind; long cap_t0; uint32_t cap_seen; uint32_t rep_calls; long rep_t;
    char path[256];
} g_d[2];
static int16_t g_buf[2][CAP_FRAMES * 2];
static uint32_t g_have[2][CAP_WORDS];   /* one bit per captured frame */
static volatile int g_caps_written;

static inline uint32_t tls(void)
{
#if defined(__arm__)
    uint32_t t; __asm__ volatile("mrc p15, 0, %0, c13, c0, 3" : "=r"(t)); return t;
#else
    return 1;
#endif
}

static inline int16_t s16(float v)
{
    float x = v * 32768.0f;
    if (x > 32767.0f) return 32767;
    if (x < -32768.0f) return -32768;
    return (int16_t)(x < 0 ? x - 0.5f : x + 0.5f);
}

static void cap_copy(int d, struct deck *s, uint32_t pos, const float *out, uint32_t n)
{
    uint32_t a = pos > s->cap_start ? pos : s->cap_start, e = pos + n, end = s->cap_start + CAP_FRAMES;
    if (e > end) e = end;
    if (a >= e) return;
    int16_t *b = g_buf[d];
    uint32_t *hv = g_have[d], added = 0;
    for (uint32_t p = a; p < e; p++) {
        uint32_t k = p - s->cap_start, i = p - pos;
        b[2 * k] = s16(out[2 * i]); b[2 * k + 1] = s16(out[2 * i + 1]);
        uint32_t bit = 1u << (k & 31);
        if (!(hv[k >> 5] & bit)) { hv[k >> 5] |= bit; added++; }
    }
    s->cap_frames += added;
    if (e - s->cap_start > s->cap_hi) s->cap_hi = e - s->cap_start;
    if (s->cap_frames >= CAP_FRAMES) s->cap = CAP_DONE;
}

static uint32_t h_stream(void *self, uint32_t pos, float *out, uint32_t n)
{
    uint32_t r = g_orig(self, pos, out, n);
    uint32_t me = (uint32_t)(uintptr_t)self;
    int d = me == g_d[0].reader ? 0 : me == g_d[1].reader ? 1 : -1;
    if (d < 0 || !out || !n || n > 65536) return r;
    struct deck *s = &g_d[d];
    uint32_t t = tls();
    for (int i = 0; i < NTHR; i++) {
        if (g_thr_id[i] == t) { g_thr_calls[i]++; break; }
        if (!g_thr_id[i] && __sync_bool_compare_and_swap(&g_thr_id[i], 0, t)) { g_thr_calls[i]++; break; }
    }
    if (t == g_audio_tls) {
        int jump = 0;
        s->calls++;
        int k;
        for (k = 0; k < 4; k++) if (s->nval[k] == n || !s->nval[k]) { s->nval[k] = n; s->ncnt[k]++; break; }
        if (k == 4) s->nother++;
        if (s->seen) {
            if (pos + JUMP_FRAMES < s->last_pos || pos > s->last_pos + s->last_n + JUMP_FRAMES) { s->jumps++; jump = 1; }
            else if (pos < s->last_pos) s->back++;
            if (pos < s->posmin) s->posmin = pos;
            if (pos > s->posmax) s->posmax = pos;
        } else { s->posmin = s->posmax = pos; }
        uint32_t before = s->last_pos;
        s->last_pos = pos; s->last_n = n; s->seen = 1;
        if ((s->cap == CAP_ARMED) || (jump && s->cap == CAP_IDLE && s->cap_left)) {
            s->cap_why = s->cap == CAP_ARMED ? 0 : 1;
            s->cap_from = before;
            memset(g_have[d], 0, sizeof g_have[d]);
            s->cap_frames = 0; s->cap_hi = 0; s->cap_start = pos; s->cap = CAP_FILL;
            if (s->cap_left) s->cap_left--;
        }
    }
    if (s->cap == CAP_FILL) cap_copy(d, s, pos, out, n);
    return r;
}

/* ------------------------------ poll thread ------------------------------ */

static uint32_t reader_of(int deck)
{
    uint32_t pe, b, e, player, rd;
    if (rrp_peek_word(PE_CELL, &pe) || !pe || rrp_peek_word(pe + 12, &b) || rrp_peek_word(pe + 16, &e) || e <= b || (e - b) / 4 <= (uint32_t)deck) return 0;
    if (rrp_peek_word(b + 4u * deck, &player) || !player || rrp_peek_word(player + PLAYER_PCMREADER, &rd)) return 0;
    return rd;
}

static void cap_write(int d)
{
    struct deck *s = &g_d[d];
    int k = ++g_caps_written;
    char f[96]; snprintf(f, sizeof f, "%s/stem-%d.s16le", RRM_DIR, k);
    uint32_t frames = s->cap_hi > CAP_FRAMES ? CAP_FRAMES : s->cap_hi, missing = frames - (s->cap_frames < frames ? s->cap_frames : frames);
    int fd = open(f, O_WRONLY | O_CREAT | O_TRUNC, 0600), ok = fd >= 0;
    if (ok) { ssize_t w = write(fd, g_buf[d], (size_t)frames * 4); ok = w == (ssize_t)frames * 4; close(fd); }
    rrm_log("STEM_CAP %d deck %d %s at pos %u (from %u) frames %u missing %u kind %d id %u file %s%s path %s",
            k, d + 1, s->cap_why ? "jump" : "load", s->cap_start, s->cap_from, frames, missing, s->kind, s->id,
            f, ok ? "" : " WRITE_FAILED", s->path);
}

static void stats_line(int d, int force)
{
    struct deck *s = &g_d[d];
    long now = rrm_now_ms();
    if (!force && (s->calls == s->rep_calls || now - s->rep_t < 10000)) return;
    s->rep_calls = s->calls; s->rep_t = now;
    rrm_log("STEM_N deck %d calls %u n %u:%u %u:%u %u:%u %u:%u other %u back %u jumps %u pos %u..%u",
            d + 1, s->calls, s->nval[0], s->ncnt[0], s->nval[1], s->ncnt[1], s->nval[2], s->ncnt[2],
            s->nval[3], s->ncnt[3], s->nother, s->back, s->jumps, s->posmin, s->posmax);
}

/* every 5 s: the caller with the most calls in that window (>= 500, about 2 s of one playing
 * deck) is the audio thread. Rates, not totals: AutoCue's burst of reads at a load cannot win. */
static void learn_audio_thread(void)
{
    static long last; static uint32_t prev[NTHR];
    long now = rrm_now_ms();
    if (now - last < 5000) return;
    last = now;
    int best = -1; uint32_t bc = 0, delta[NTHR];
    for (int i = 0; i < NTHR; i++) { uint32_t c = g_thr_calls[i]; delta[i] = c - prev[i]; prev[i] = c; if (g_thr_id[i] && delta[i] > bc) { bc = delta[i]; best = i; } }
    if (best < 0 || bc < 500 || g_audio_tls == g_thr_id[best]) return;
    g_audio_tls = g_thr_id[best];
    char t[200]; size_t o = 0;
    for (int i = 0; i < NTHR && o < sizeof t - 28; i++) if (g_thr_id[i]) o += (size_t)snprintf(t + o, sizeof t - o, " %08x:%u/%u", g_thr_id[i], delta[i], g_thr_calls[i]);
    rrm_log("STEM_THREADS audio thread %08x (%u calls in 5 s); callers (5 s / total)%s", g_audio_tls, bc, t);
}

static long g_t0;
static void sp_poll(void)
{
    learn_audio_thread();
    for (int d = 0; d < 2; d++) {
        struct deck *s = &g_d[d];
        uint32_t rd = reader_of(d);
        if (rd != s->reader) { s->reader = rd; rrm_log("STEM_READER deck %d PcmReader 0x%08x", d + 1, rd); }
        uint32_t st = 0, id = 0; int kind = 0;
        if (!rrp_deck_rec(d, &st, &kind, &id)) {
            if (st == 18 && (s->state != 18 || id != s->id)) {
                if (s->cap == CAP_FILL || s->cap == CAP_DONE) {      /* the last track's capture ends here */
                    s->cap = CAP_DONE; cap_write(d); s->cap_t0 = 0; s->cap_seen = 0; s->cap = CAP_IDLE;
                }
                s->id = id; s->kind = kind;
                if (rrp_deck_path(d, s->path, sizeof s->path)) snprintf(s->path, sizeof s->path, "?");
                stats_line(d, 1);
                if (s->cap == CAP_IDLE && g_caps_written < CAP_TOTAL) {
                    s->cap_left = CAP_PER_LOAD; s->cap = CAP_ARMED;
                }
                rrm_log("STEM_LOAD deck %d kind %d id %u path %s", d + 1, kind, id, s->path);
            }
            s->state = st;
        }
        /* a capture is written when full, or after 20 s without a new frame (paused, reverse) */
        if (s->cap == CAP_FILL && (!s->cap_t0 || s->cap_frames != s->cap_seen)) { s->cap_t0 = rrm_now_ms(); s->cap_seen = s->cap_frames; }
        if (s->cap == CAP_DONE || (s->cap == CAP_FILL && rrm_now_ms() - s->cap_t0 > 20000)) {
            s->cap = CAP_DONE;                                       /* the audio thread stops writing */
            cap_write(d);
            if (g_caps_written >= CAP_TOTAL) s->cap_left = 0;
            s->cap_t0 = 0; s->cap_seen = 0; s->cap = CAP_IDLE;
        }
        stats_line(d, 0);
    }
}

/* ------------------------------ decode timing ----------------------------- */

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint64_t be64(const uint8_t *p) { return (uint64_t)be32(p) << 32 | be32(p + 4); }
static long now_us(void)
{
    struct { int32_t sec, nsec; } ts = {0, 0};
    syscall(263, 1, &ts);
    return (long)ts.sec * 1000000L + ts.nsec / 1000L;
}
static int read_at(int fd, uint64_t off, void *b, size_t n)
{
    if (lseek(fd, (off_t)off, SEEK_SET) != (off_t)off) return -1;
    size_t got = 0;
    while (got < n) { ssize_t r = read(fd, (char *)b + got, n - got); if (r <= 0) return -1; got += (size_t)r; }
    return 0;
}

static const char *const ROLES[3] = { "vocal", "drums", "harmonics" };
static char g_media[160] = "";
/* first bundle dir under <media>/usbN/<part>/CDJMODS/stems/ holding role files with suffix sfx */
static int find_bank(const char *sfx, char *dir, size_t n)
{
    const char *root = g_media[0] ? g_media : rrp_media_root();
    DIR *m = opendir(root); if (!m) return -1;
    struct dirent *u; int found = -1;
    while (found && (u = readdir(m))) {
        if (strncmp(u->d_name, "usb", 3)) continue;
        char up[256]; snprintf(up, sizeof up, "%.127s/%.64s", root, u->d_name);
        DIR *p = opendir(up); if (!p) continue;
        struct dirent *v;
        while (found && (v = readdir(p))) {
            if (v->d_name[0] == '.') continue;
            char sd[400]; snprintf(sd, sizeof sd, "%.255s/%.64s/CDJMODS/stems", up, v->d_name);
            DIR *s = opendir(sd); if (!s) continue;
            struct dirent *w;
            while (found && (w = readdir(s))) {
                if (w->d_name[0] == '.') continue;
                char bd[480]; snprintf(bd, sizeof bd, "%.399s/%.64s", sd, w->d_name);
                DIR *b = opendir(bd); if (!b) continue;
                struct dirent *x; int roles = 0;
                while ((x = readdir(b))) {
                    size_t l = strlen(x->d_name), sl = strlen(sfx);
                    if (l < sl || strcmp(x->d_name + l - sl, sfx)) continue;
                    for (int r = 0; r < 3; r++) { char key[24]; snprintf(key, sizeof key, "sidecar-%s.", ROLES[r]); if (strstr(x->d_name, key)) roles |= 1 << r; }
                }
                closedir(b);
                if (roles == 7) { snprintf(dir, n, "%s", bd); found = 0; }
            }
            closedir(s);
        }
        closedir(p);
    }
    closedir(m);
    return found;
}
static int role_file(const char *dir, int role, const char *sfx, char *f, size_t n)
{
    DIR *b = opendir(dir); if (!b) return -1;
    struct dirent *x; int rc = -1; char key[24]; snprintf(key, sizeof key, "sidecar-%s.", ROLES[role]);
    while ((x = readdir(b))) {
        size_t l = strlen(x->d_name), sl = strlen(sfx);
        if (l >= sl && !strcmp(x->d_name + l - sl, sfx) && strstr(x->d_name, key)) { snprintf(f, n, "%s/%s", dir, x->d_name); rc = 0; break; }
    }
    closedir(b);
    return rc;
}

/* FLAC pages: 10 s from page `first` on. 0 = ok; *rd / *dec in microseconds */
static int time_pgz(const char *f, uint32_t first, long *rd, long *dec, uint32_t *frames, char *why, size_t wn)
{
    int fd = open(f, O_RDONLY); if (fd < 0) { snprintf(why, wn, "open"); return -1; }
    uint8_t h[24]; int rc = -1; uint8_t *tbl = NULL, *pg = NULL; int16_t *pcm = NULL;
    long t0 = now_us();
    if (read_at(fd, 0, h, 24) || (memcmp(h, "OVPGZ004", 8) && memcmp(h, "OVPGZ003", 8))) { snprintf(why, wn, "magic"); goto out; }
    uint32_t pb = be32(h + 8), pages = be32(h + 12);
    if (!pages || pages > 4096 || pb != 131072) { snprintf(why, wn, "header"); goto out; }
    uint32_t want = (10 * 44100 + 32767) / 32768;           /* 14 pages = 10.4 s */
    if (first >= pages) first = 0;
    if (first + want > pages) want = pages - first;
    tbl = malloc(48u * want); pcm = malloc(pb); pg = malloc(pb + 65536);
    if (!tbl || !pcm || !pg) { snprintf(why, wn, "memory"); goto out; }
    if (read_at(fd, 24 + 48ull * first, tbl, 48u * want)) { snprintf(why, wn, "table"); goto out; }
    *rd += now_us() - t0;
    for (uint32_t i = 0; i < want; i++) {
        const uint8_t *e = tbl + 48 * i;
        uint64_t off = be64(e); uint32_t len = be32(e + 8), exp = be32(e + 12);
        if (!len || len > pb + 65536 || exp > pb) { snprintf(why, wn, "entry %u", first + i); goto out; }
        long a = now_us();
        if (read_at(fd, off, pg, len)) { snprintf(why, wn, "read page %u", first + i); goto out; }
        long b = now_us();
        drflac *fl = drflac_open_memory(pg, len, NULL);
        drflac_uint64 got = fl ? drflac_read_pcm_frames_s16(fl, exp / 4, pcm) : 0;
        if (fl) drflac_close(fl);
        long c = now_us();
        *rd += b - a; *dec += c - b;
        if (got * 4 != exp) { snprintf(why, wn, "decode page %u", first + i); goto out; }
        *frames += (uint32_t)got;
    }
    rc = 0;
out:
    free(tbl); free(pg); free(pcm); close(fd);
    return rc;
}
/* WAV role: 10 s from second `sec` on (44-byte canonical header) */
static int time_wav(const char *f, uint32_t sec, long *rd, uint32_t *frames, char *why, size_t wn)
{
    int fd = open(f, O_RDONLY); if (fd < 0) { snprintf(why, wn, "open"); return -1; }
    uint8_t h[44]; int rc = -1; uint8_t *b = NULL;
    long t0 = now_us();
    if (read_at(fd, 0, h, 44) || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) { snprintf(why, wn, "header"); goto out; }
    uint32_t data = (uint32_t)h[40] | h[41] << 8 | h[42] << 16 | (uint32_t)h[43] << 24;
    uint32_t fr = data / 4, at = sec * 44100u, want = 10 * 44100u;
    if (at >= fr) at = 0;
    if (at + want > fr) want = fr - at;
    b = malloc(65536); if (!b) { snprintf(why, wn, "memory"); goto out; }
    for (uint64_t o = 0; o < (uint64_t)want * 4; o += 65536) {
        size_t k = (uint64_t)want * 4 - o < 65536 ? (size_t)((uint64_t)want * 4 - o) : 65536;
        if (read_at(fd, 44 + (uint64_t)at * 4 + o, b, k)) { snprintf(why, wn, "read"); goto out; }
    }
    *rd += now_us() - t0; *frames += want;
    rc = 0;
out:
    free(b); close(fd);
    return rc;
}

static void timing_round(int round)
{
    /* role files are stems-sidecar-<role>.s16le.{pgz,wav}; "sidecar-" keeps the pair files
     * (stems-sidecar-vocals-drums..., vocals-harmonics) out of the match */
    struct rrp_transport tr[2]; uint32_t seen;
    int play[2];
    for (int d = 0; d < 2; d++) play[d] = !rrp_deck_transport(d, &tr[d], &seen) && tr[d].playing;
    char dir[480], f[600], why[48];
    if (!find_bank(".s16le.pgz", dir, sizeof dir)) {
        long rd = 0, dec = 0; uint32_t fr = 0; int bad = 0;
        for (int r = 0; r < 3 && !bad; r++) {
            why[0] = 0;
            if (role_file(dir, r, ".s16le.pgz", f, sizeof f) || time_pgz(f, (uint32_t)round * 14u, &rd, &dec, &fr, why, sizeof why)) {
                rrm_log("STEM_T round %d FLAC %s refused: %s", round + 1, ROLES[r], why[0] ? why : "no file"); bad = 1;
            }
        }
        if (!bad) rrm_log("STEM_T round %d FLAC 3 roles x %.1f s: read %ld ms, decode %ld ms (%.1f %% of real time per role); decks playing %d %d; bank %s",
                          round + 1, fr / 3 / 44100.0, rd / 1000, dec / 1000, fr ? 100.0 * dec / 1e6 / (fr / 3 / 44100.0) / 3 : 0.0, play[0], play[1], dir);
    } else rrm_log("STEM_T round %d no FLAC bank (.s16le.pgz with vocal, drums, harmonics) under CDJMODS/stems", round + 1);
    if (!find_bank(".s16le.wav", dir, sizeof dir)) {
        long rd = 0; uint32_t fr = 0; int bad = 0;
        for (int r = 0; r < 3 && !bad; r++) {
            why[0] = 0;
            if (role_file(dir, r, ".s16le.wav", f, sizeof f) || time_wav(f, (uint32_t)round * 10u, &rd, &fr, why, sizeof why)) {
                rrm_log("STEM_T round %d WAV %s refused: %s", round + 1, ROLES[r], why[0] ? why : "no file"); bad = 1;
            }
        }
        if (!bad) rrm_log("STEM_T round %d WAV 3 roles x %.1f s: read %ld ms (%.2f MB/s); decks playing %d %d; bank %s",
                          round + 1, fr / 3 / 44100.0, rd / 1000, rd ? fr * 4.0 / rd : 0.0, play[0], play[1], dir);
    } else rrm_log("STEM_T round %d no WAV bank (.s16le.wav with vocal, drums, harmonics) under CDJMODS/stems", round + 1);
}

static void *timing_thread(void *arg)
{
    (void)arg;
    rrm_thread_tag("stemprobe", "rrm-stemprobe");
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);
    static const long AT[3] = { 45000, 180000, 360000 };
    char v[16]; long scale = 1;
    if (rrm_cfg("stemprobe_fast", v, sizeof v) && v[0] == 'o' && v[1] == 'n') scale = 100;   /* bench */
    for (int r = 0; r < 3; r++) {
        while (rrm_now_ms() - g_t0 < AT[r] / scale) usleep(200000);
        timing_round(r);
    }
    return NULL;
}

static int sp_init(void)
{
    static const rrm_patch p[] = {
        { PCMR_SLOT_STREAMAT, PCMR_STREAMAT, (void *)h_stream, "PcmReader::getStreamAt" },
    };
    if (rrm_patch_all(p, 1) != 0) return -1;
    char m[160];
    if (rrm_cfg("stemprobe_media", m, sizeof m) && m[0] == '/') snprintf(g_media, sizeof g_media, "%s", m);   /* bench */
    g_t0 = rrm_now_ms();
    pthread_t t; pthread_attr_t a;
    pthread_attr_init(&a); pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED); pthread_attr_setstacksize(&a, 256 * 1024);
    int rc = pthread_create(&t, &a, timing_thread, NULL);
    pthread_attr_destroy(&a);
    rrm_log("STEM_PROBE on (d29): getStreamAt hooked, captures of %d s (%d per load, %d per power-on) to %s/stem-N.s16le, decode timing %s",
            CAP_FRAMES / 44100, CAP_PER_LOAD, CAP_TOTAL, RRM_DIR, rc ? "NOT started" : "at 45 s, 3 min, 6 min");
    return 0;
}

const rrm_module rrm_mod_stemprobe = { "stemprobe", 0, sp_init, sp_poll, 0 };
