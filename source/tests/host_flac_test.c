/* host_flac_test.c -- XDJ-RR Mods: host test of src/mods/flac/flac.c (unload during a read, failed seeks, no lock).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * A stand-in for the player's stream serves a small FLAC written here (verbatim 16-bit stereo, sample
 * = its own position, so every decoded frame says where it came from). See tests/host.h.
 */
#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_OGG
#define DR_FLAC_NO_WCHAR
#include "../third_party/dr_libs/dr_flac.h"
#include "host.h"

static void t_wav_d0(void *rd);
static void t_stream_d0(void *s);
static void *g_svt[32];
#undef PAGE_STREAM_VPTR
#undef PAGE_STREAM_D0
#define PAGE_STREAM_VPTR ((uintptr_t)g_svt)
#define PAGE_STREAM_D0 ((uintptr_t)t_stream_d0)
static __thread int t_locks;                        /* locks taken by this thread inside the module */
static int t_lock(pthread_mutex_t *m) { t_locks++; return (pthread_mutex_lock)(m); }
int rrm_cfg_on(const char *k, int d) { (void)k; return d; }
int rrm_inline_hook(uint32_t a, uint32_t b, uint32_t c, void *f, void **o) { (void)a; (void)b; (void)c; (void)f; (void)o; return -1; }
#undef WAV_D0
#undef WAV_D1
#define WAV_D0 (uintptr_t)t_wav_d0
#define WAV_D1 (uintptr_t)t_wav_d0
#define pthread_mutex_lock(m) t_lock(m)
#include "../src/mods/flac/flac.c"
#undef pthread_mutex_lock

/* ---- a FLAC: BLOCKS x 4096 frames, left = position mod 30000, right = minus that ---- */
enum { BLK = 4096, BLOCKS = 48, FRAMES = BLK * BLOCKS };
static uint8_t g_flac[FRAMES * 4 + BLOCKS * 64 + 100 + 65536]; static size_t g_nflac;
static uint8_t *g_w; static uint32_t g_acc; static int g_nacc;
static void bits(uint32_t v, int n) { for (int i = n - 1; i >= 0; i--) { g_acc = g_acc << 1 | (v >> i & 1); if (++g_nacc == 8) { *g_w++ = (uint8_t)g_acc; g_acc = 0; g_nacc = 0; } } }
static uint8_t crc8(const uint8_t *p, size_t n) { uint8_t c = 0; while (n--) { c ^= *p++; for (int i = 0; i < 8; i++) c = (uint8_t)(c & 0x80 ? c << 1 ^ 7 : c << 1); } return c; }
static uint16_t crc16(const uint8_t *p, size_t n) { uint16_t c = 0; while (n--) { c ^= (uint16_t)(*p++ << 8); for (int i = 0; i < 8; i++) c = (uint16_t)(c & 0x8000 ? c << 1 ^ 0x8005 : c << 1); } return c; }
static int want(uint64_t pos) { return 1 + (int)(pos % 30000); }
static int g_quiet;                                 /* so many blocks of digital silence first: tiny frames */
static size_t g_junk;                               /* so many bytes too many before the first frame, as some tag editors leave them */
static void make_flac(void)
{
    g_w = g_flac; memcpy(g_w, "fLaC", 4); g_w += 4;
    bits(0x80, 8); bits(34, 24); bits(BLK, 16); bits(BLK, 16); bits(0, 24); bits(0, 24);
    bits(44100, 20); bits(1, 3); bits(15, 5); bits(0, 4); bits(FRAMES, 32); for (int i = 0; i < 16; i++) bits(0, 8);
    memset(g_w, 0, g_junk); g_w += g_junk;
    for (int b = 0; b < BLOCKS; b++) {
        uint8_t *f = g_w;
        bits(0x3ffe, 14); bits(0, 2); bits(12, 4); bits(9, 4); bits(1, 4); bits(4, 3); bits(0, 1); bits((uint32_t)b, 8);
        bits(crc8(f, (size_t)(g_w - f)), 8);
        for (int c = 0; c < 2; c++) { if (b < g_quiet) { bits(0, 8); bits(0, 16); continue; } bits(2, 8); for (int i = 0; i < BLK; i++) bits((uint32_t)(c ? -want((uint64_t)b * BLK + i) : want((uint64_t)b * BLK + i)) & 0xffff, 16); }
        bits(crc16(f, (size_t)(g_w - f)), 16);
    }
    g_nflac = (size_t)(g_w - g_flac);
}

/* ---- the player's stream: vtable entries 2 length, 4 read, 23 set position ---- */
typedef struct { void **vt; size_t pos; volatile int gate, in; volatile int dead; int free_on_delete, block_seek; } stream;
static volatile int g_io_fail, g_d0, g_stream_d0;
static size_t g_cut;                                /* T01: the file on the stick ends here (0: whole) */
static volatile uint64_t g_bytes;                   /* bytes the stream gave out */
static size_t flen(void) { return g_cut ? g_cut : g_nflac; }
static int64_t st_length(void *s) { (void)s; return (int64_t)flen(); }
static int st_rd(void *s, void *b, int n)
{
    stream *t = s;
    if (__atomic_load_n(&t->dead, __ATOMIC_SEQ_CST)) { __atomic_add_fetch(&t->dead, 1, __ATOMIC_SEQ_CST); return 0; }   /* a call begun after the destructor */
    if (!t->block_seek && __atomic_load_n(&t->gate, __ATOMIC_SEQ_CST)) { __atomic_store_n(&t->in, 1, __ATOMIC_SEQ_CST); while (__atomic_load_n(&t->gate, __ATOMIC_SEQ_CST) == 1) usleep(1000); }
    if (g_io_fail) return 0;
    if (t->pos >= flen()) return 0;
    if (t->pos + (size_t)n > flen()) n = (int)(flen() - t->pos);
    memcpy(b, g_flac + t->pos, (size_t)n); t->pos += (size_t)n; g_bytes += (uint64_t)n; return n;
}
static int st_sp(void *s, int64_t p)
{
    stream *t = s;
    if (__atomic_load_n(&t->dead, __ATOMIC_SEQ_CST)) { __atomic_add_fetch(&t->dead, 1, __ATOMIC_SEQ_CST); return 0; }
    if (t->block_seek && __atomic_load_n(&t->gate, __ATOMIC_SEQ_CST)) {
        __atomic_store_n(&t->in, 1, __ATOMIC_SEQ_CST);
        while (__atomic_load_n(&t->gate, __ATOMIC_SEQ_CST) == 1) usleep(1000);
    }
    t->pos = (size_t)p; return 1;
}
typedef struct { char b[2048]; } reader;
static stream *strm(reader *r) { return *(stream **)(r->b + 4); }
static int rd_open(reader *r) { memset(r, 0, sizeof *r); stream *s = calloc(1, sizeof *s); s->vt = g_svt; *(stream **)(r->b + 4) = s; return f_analyze(r, 0); }
/* Stock deletes the stream through its virtual D0, unless the pointer is null.
 * Most cases retain a marked allocation for assertions; the timeout regression actually frees it. */
static stream *g_gone[512]; static int g_ngone;
static void t_stream_d0(void *ptr)
{
    stream *s = ptr;
    __atomic_add_fetch(&s->dead, 1, __ATOMIC_SEQ_CST);
    if (s->free_on_delete) free(s);
    else if (g_ngone < 512) g_gone[g_ngone++] = s;
    __atomic_add_fetch(&g_stream_d0, 1, __ATOMIC_SEQ_CST);
}
static void t_wav_d0(void *rd)
{
    stream *s = strm(rd);
    *(stream **)((char *)rd + 4) = NULL;
    if (s) t_stream_d0(s);
    __atomic_add_fetch(&g_d0, 1, __ATOMIC_SEQ_CST);
}

static int right(const float *o, uint64_t pos, int n)     /* frames that are neither silent nor the frame of their position */
{ int bad = 0; for (int i = 0; i < n; i++) { int l = (int)lrintf(o[2 * i] * 32768), r = (int)lrintf(o[2 * i + 1] * 32768); if ((l || r) && (l != want(pos + i) || r != -l)) bad++; } return bad; }
static int silent(const float *o, int n) { for (int i = 0; i < 2 * n; i++) if (o[i] != 0.f) return 0; return 1; }

static reader g_r; static float g_out[2 * 1024];
static void *th_read(void *a) { f_fileread(&g_r, (unsigned long)(uintptr_t)a, g_out, 1024); return NULL; }
static void *th_read_to(void *a) { f_fileread(&g_r, 40000, a, 1024); return NULL; }
static void *th_unload(void *a) { (void)a; f_d0(&g_r); return NULL; }
static volatile int g_run;
static void *th_reads(void *a) { static float o[2 * 512]; unsigned long p = 0; (void)a; while (__atomic_load_n(&g_run, __ATOMIC_RELAXED)) { f_fileread(&g_r, p, o, 512); p = (p + 5000) % FRAMES; } return NULL; }

int main(int argc, char **argv)
{
    static float o[2 * 4096];
    int only_seek = argc > 1 && !strcmp(argv[1], "seek");
    make_flac(); g_svt[1] = (void *)t_stream_d0; g_svt[2] = (void *)st_length; g_svt[4] = (void *)st_rd; g_svt[23] = (void *)st_sp;
    CHECK(rd_open(&g_r) == 1, "F1 the test FLAC opens");
    f_fileread(&g_r, 0, o, 4096); int ok = !right(o, 0, 4096) && !silent(o, 4096);
    f_fileread(&g_r, 100000, o, 4096); ok &= !right(o, 100000, 4096) && !silent(o, 4096);
    f_fileread(&g_r, 3000, o, 4096); ok &= !right(o, 3000, 4096) && !silent(o, 4096);
    CHECK(ok, "F2 reads from 0, after a jump ahead and after a jump back are exact");
    f_fileread(&g_r, FRAMES + 50, o, 64); CHECK(silent(o, 64), "F3 past the end: silence");
    f_fileread(&g_r, FRAMES - 2048, o, 2048); CHECK(!right(o, FRAMES - 2048, 2048) && o[2 * 2047] != 0.f, "F3 the last 2048 frames are exact");
    {   /* the FIR history of a seek to the end needs frames past the last one: silence, not old decoder bytes */
        int slot = -1; fstate *st = st_use(&g_r, &slot); float l = 1.f, r = 1.f;
        st->bn = st->bi = 0; st->src_next = st->f->totalPCMFrameCount;
        int at_end = src_frame(st, &l, &r);
        st_done(slot);
        CHECK(at_end == 1 && l == 0.f && r == 0.f, "F3 the frame after the last is digital silence, not stale decoder data");
    }

    if (!only_seek) {
        t_locks = 0; for (int i = 0; i < 100; i++) f_fileread(&g_r, 1000u * (unsigned)i, o, 256);
        CHECK(t_locks == 0, "P01 100 playback reads took no lock");
    }

    /* F09: the USB fails during an ordinary sequential read, not at a jump */
    f_fileread(&g_r, 0, o, 4096);
    g_io_fail = 1; f_fileread(&g_r, 4096, o, 1024); int bad = right(o, 4096, 1024); g_io_fail = 0;
    int back = -1;
    for (int i = 1; i < 40; i++) { f_fileread(&g_r, 4096 + 1024u * (unsigned)i, o, 1024); bad += right(o, 4096 + 1024u * (uint64_t)i, 1024); if (back < 0 && !silent(o, 1024)) back = i; }
    printf("     sequential read failure: %d frames from the wrong place; sound back after %d blocks\n", bad, back);
    CHECK(bad == 0, "F09 a failed sequential read never plays another part of the track");
    CHECK(back > 0 && back <= 5, "F09 sequential playback seeks back to the right place within the retry interval");

    /* F08: the USB fails during a jump */
    f_fileread(&g_r, 0, o, 1024);
    g_io_fail = 1; f_fileread(&g_r, 100000, o, 1024); bad = right(o, 100000, 1024);
    g_io_fail = 0; back = -1;
    for (int i = 1; i < 40; i++) { f_fileread(&g_r, 100000 + 1024u * (unsigned)i, o, 1024); bad += right(o, 100000 + 1024u * (uint64_t)i, 1024); if (back < 0 && !silent(o, 1024)) back = i; }
    printf("     %d frames of sound from the wrong place; sound back after %d blocks of 1024\n", bad, back);
    CHECK(bad == 0, "F08 a failed seek never plays another part of the track");
    CHECK(back > 0 && back <= 5 && !right(o, 100000 + 1024u * 39, 1024), "F08 playback is back, at the right place, within 4096 frames + 1 block of the USB answering again");
    g_io_fail = 1; f_fileread(&g_r, 150000, o, 1024); g_io_fail = 0;
    f_fileread(&g_r, 20000, o, 1024); CHECK(!silent(o, 1024) && !right(o, 20000, 1024), "F08 a jump elsewhere tries again at once");
    g_io_fail = 1; f_fileread(&g_r, 150000, o, 1024); f_fileread(&g_r, 0, o, 1024); g_io_fail = 0;
    bad = 0; for (int i = 1; i < 12; i++) { f_fileread(&g_r, 1024u * (unsigned)i, o, 1024); bad += right(o, 1024u * (uint64_t)i, 1024); }
    f_fileread(&g_r, 0, o, 1024); CHECK(bad == 0 && !silent(o, 1024) && !right(o, 0, 1024), "F08 the same with a failed jump to the start of the track");

    if (!only_seek) {
        /* S02: the track is unloaded while a read waits for the USB */
        stream *s = strm(&g_r); pthread_t a, b; int d0 = g_d0;
        __atomic_store_n(&s->gate, 1, __ATOMIC_SEQ_CST); pthread_create(&a, NULL, th_read, (void *)(uintptr_t)120000);
        while (!__atomic_load_n(&s->in, __ATOMIC_SEQ_CST)) usleep(1000);
        pthread_create(&b, NULL, th_unload, NULL); usleep(100000);
        int early = __atomic_load_n(&g_d0, __ATOMIC_SEQ_CST) != d0;
        CHECK(!early, "S02 unload waits while a read is using the decoder");
        if (early) RESULT();                        /* the old code: the state is gone, reading on is the crash */
        __atomic_store_n(&s->gate, 2, __ATOMIC_SEQ_CST); pthread_join(a, NULL); pthread_join(b, NULL);
        CHECK(g_d0 == d0 + 1 && !right(g_out, 120000, 1024), "S02 the read ends (no sound from another place), then the reader is destroyed");
        CHECK(__atomic_load_n(&s->dead, __ATOMIC_SEQ_CST) == 1, "S02 no stream call begins after the destructor");
        f_fileread(&g_r, 0, o, 64); CHECK(silent(o, 64), "S02 a read after the unload: silence");

        /* S03: a stream call can outlast two seconds. The stock destructor must not run
         * until it returns, and the cancelled decoder must never start another stream call. */
        ok = rd_open(&g_r);
        s = strm(&g_r); pthread_t stuck; d0 = g_d0;
        __atomic_store_n(&s->gate, 1, __ATOMIC_SEQ_CST); pthread_create(&a, NULL, th_read, (void *)(uintptr_t)30000);
        while (!__atomic_load_n(&s->in, __ATOMIC_SEQ_CST)) usleep(1000);
        pthread_create(&stuck, NULL, th_unload, NULL);
        int active_slot = -1;
        while (st_use(&g_r, &active_slot)) { st_done(active_slot); usleep(1000); }
        usleep(2200000);
        CHECK(ok && __atomic_load_n(&g_d0, __ATOMIC_SEQ_CST) == d0, "S03 the stream is still alive after a read stalls for over 2 s");
        f_fileread(&g_r, 0, o, 64); CHECK(silent(o, 64), "S03 new reads during unload are silent");
        { static reader y; int got = rd_open(&y); f_d0(&y); CHECK(got, "S03 another reader can load while the first is draining"); }
        __atomic_store_n(&s->gate, 2, __ATOMIC_SEQ_CST); pthread_join(a, NULL); pthread_join(stuck, NULL);
        CHECK(!right(g_out, 30000, 1024) && __atomic_load_n(&s->dead, __ATOMIC_SEQ_CST) == 1, "S03 the stuck read returns before the stream is destroyed, with no further stream call");
        { int held = 0; for (int i = 0; i < NST; i++) held += __atomic_load_n(&g_slot[i].s, __ATOMIC_ACQUIRE) != NULL;
          CHECK(held == 0, "S03 the read's state is freed at unload completion"); }

        /* S04: a timed-out reader is destroyed and reused while a stream read is still blocked.
         * The old stream and decoder survive, but the caller's output allocation does not. */
        for (int seek = 0; seek < 2; seek++) {
            ok = rd_open(&g_r);
            s = strm(&g_r); d0 = g_d0; int sd0 = g_stream_d0;
            s->free_on_delete = 1;
            if (seek) f_fileread(&g_r, 120000, o, 1024);
            s->block_seek = seek;
            printf("     S04 blocked %s\n", seek ? "seek" : "read");
            float *retired_out = calloc(2 * 1024, sizeof(float));
            __atomic_store_n(&s->gate, 1, __ATOMIC_SEQ_CST); pthread_create(&a, NULL, th_read_to, retired_out);
            for (int i = 0; i < 3000 && !__atomic_load_n(&s->in, __ATOMIC_SEQ_CST); i++) usleep(1000);
            int entered = __atomic_load_n(&s->in, __ATOMIC_SEQ_CST);
            CHECK(entered, "S04 the call reached the blocked stream operation");
            if (!entered) { pthread_join(a, NULL); f_d0(&g_r); free(retired_out); continue; }
            { long u0 = rrm_now_ms(); pthread_create(&stuck, NULL, th_unload, NULL); pthread_join(stuck, NULL);
              long took = rrm_now_ms() - u0;
              printf("     unload with a read stuck past the limit returned after %ld ms\n", took);
              CHECK(ok && g_d0 == d0 + 1 && g_stream_d0 == sd0 && !strm(&g_r) && took >= FREE_MAX_MS && took < FREE_MAX_MS + 1500,
                    "S04 the reader unloads at the limit, but its old stream is still alive and detached"); }
            free(retired_out);                            /* ASan/Guard Malloc detects a late write */
            f_fileread(&g_r, 0, o, 64); CHECK(silent(o, 64), "S04 a read after that unload: silence");
            ok = rd_open(&g_r); f_fileread(&g_r, 50000, o, 1024);
            CHECK(ok && !silent(o, 1024) && !right(o, 50000, 1024), "S04 the same reader address can be reused while the old stream is blocked");
            __atomic_store_n(&s->gate, 2, __ATOMIC_SEQ_CST); pthread_join(a, NULL);
            for (int i = 0; i < 3000 && __atomic_load_n(&g_stream_d0, __ATOMIC_SEQ_CST) == sd0; i++) usleep(1000);
            CHECK(g_stream_d0 == sd0 + 1, "S04 the deferred worker actually frees the old stream exactly once after the read returns");
            f_fileread(&g_r, 51024, o, 1024);
            CHECK(!silent(o, 1024) && !right(o, 51024, 1024), "S04 the new stream continues at its own position");
            f_d0(&g_r);
            int held = 0;
            for (int w = 0; w < 3000; w++) {
                held = 0;
                for (int i = 0; i < NST; i++) held += __atomic_load_n(&g_slot[i].s, __ATOMIC_ACQUIRE) != NULL;
                if (!held) break;
                usleep(1000);
            }
            CHECK(held == 0 && g_stream_d0 == sd0 + 2, "S04 both slots and streams are reclaimed without another load");

        }

        /* S05: an unfamiliar stream vtable cannot take the deferred deletion path. */
        static void *other_vt[32]; memcpy(other_vt, g_svt, sizeof other_vt);
        ok = rd_open(&g_r); s = strm(&g_r); s->vt = other_vt; d0 = g_d0;
        __atomic_store_n(&s->gate, 1, __ATOMIC_SEQ_CST); pthread_create(&a, NULL, th_read, (void *)(uintptr_t)45000);
        while (!__atomic_load_n(&s->in, __ATOMIC_SEQ_CST)) usleep(1000);
        pthread_create(&stuck, NULL, th_unload, NULL);
        while (st_use(&g_r, &active_slot)) { st_done(active_slot); usleep(1000); }
        long advanced = 0;
        for (int i = 0; i < 1000 && !log_has("cannot detach stream safely"); i++) { later(100); advanced += 100; usleep(1000); }
        CHECK(ok && log_has("cannot detach stream safely") && __atomic_load_n(&g_d0, __ATOMIC_SEQ_CST) == d0 && strm(&g_r) == s,
              "S05 an unknown stream class waits rather than detaching or freeing a live stream");
        __atomic_store_n(&s->gate, 2, __ATOMIC_SEQ_CST); pthread_join(a, NULL); pthread_join(stuck, NULL);
        later(-advanced);
        CHECK(g_d0 == d0 + 1 && s->dead == 1, "S05 the fallback destroys the stream after the read returns");

        /* load / unload against a running reader (for the thread sanitizer) */
        __atomic_store_n(&g_run, 1, __ATOMIC_RELAXED); ok = 1; int n = 0; long t0 = rrm_now_ms();
        static reader other; pthread_t c; ok &= rd_open(&other);
        memset(&g_r, 0, sizeof g_r); pthread_create(&c, NULL, th_reads, NULL);
        while (n < 40 && rrm_now_ms() - t0 < 120000) { /* counted, not timed: a busy host is slow. The same reader address again and again, as a heap gives it back */
            stream *t = calloc(1, sizeof *t); t->vt = g_svt; *(stream **)(g_r.b + 4) = t;
            ok &= f_analyze(&g_r, 0); usleep(300); f_d0(&g_r); n++;
        }
        __atomic_store_n(&g_run, 0, __ATOMIC_RELAXED); pthread_join(c, NULL);
        f_fileread(&other, 50000, o, 1024); ok &= !silent(o, 1024) && !right(o, 50000, 1024); f_d0(&other);
        printf("     %d loads and unloads against a running reader\n", n);
        CHECK(ok && n == 40, "S02 loads and unloads while another thread keeps reading: every load works, the other deck stays right");
        for (int i = 0; i < 20; i++) { static reader x; if (!rd_open(&x)) ok = 0; f_d0(&x); }
        CHECK(ok, "S02 slots are given back (20 more loads)");
    }

    /* T01: a file cut short (copy aborted, damaged stick). STREAMINFO still promises every frame, so playback
     * meets the cut as a read error. It must play silence from there without reading the file again and again:
     * the other deck may be playing from the same stick. */
    {
        static reader tr; size_t cut_frame = FRAMES / 2;
        g_cut = 4 + 4 + 34 + (size_t)(cut_frame / BLK) * ((g_nflac - 42) / BLOCKS) + 100;   /* 100 bytes into a frame */
        ok = rd_open(&tr);
        for (unsigned long p = 0; p < cut_frame - 8192; p += 1024) f_fileread(&tr, p, o, 1024);
        uint64_t b0 = g_bytes; bad = 0; int heard = 0;
        unsigned long p = cut_frame - 8192;
        for (int i = 0; i < 44100 * 60 / 1024; i++, p += 1024) {   /* one minute of playback across and after the cut */
            f_fileread(&tr, p, o, 1024); bad += right(o, p, 1024);
            if (p >= cut_frame + BLK && !silent(o, 1024)) heard++;
        }
        uint64_t extra = g_bytes - b0;
        printf("     cut file: %llu bytes read in the minute after the last good frames (file %zu bytes), %d blocks of wrong sound\n",
               (unsigned long long)extra, g_cut, bad);
        CHECK(ok && bad == 0 && !heard, "T01 a file cut short: silence after the cut, never sound from another place");
        CHECK(extra < g_cut, "T01 a file cut short: after the cut, less than one file's worth is read in a minute (no re-reading)");
        f_fileread(&tr, 10000, o, 1024); CHECK(!silent(o, 1024) && !right(o, 10000, 1024), "T01 a jump back before the cut plays again");
        f_d0(&tr); g_cut = 0;
    }

    /* T02: a whole file. A read reaches the file's end (the last frames), then the stick fails during a jump
     * back. That is a stick error, not a file cut short: the deck must come back when the stick answers. */
    {
        static reader vr; ok = rd_open(&vr);
        f_fileread(&vr, FRAMES - 1024, o, 1024);            /* reads up to the end of the file */
        g_io_fail = 1; f_fileread(&vr, 60000, o, 1024); g_io_fail = 0;
        int slot = -1; fstate *st = st_use(&vr, &slot); uint64_t cut = st ? st->cut : 0, len = st ? st->out_len : 1; if (st) st_done(slot);
        int back = -1; bad = 0;
        for (int i = 1; i < 40; i++) { f_fileread(&vr, 60000 + 1024u * (unsigned)i, o, 1024); bad += right(o, 60000 + 1024u * (uint64_t)i, 1024); if (back < 0 && !silent(o, 1024)) back = i; }
        CHECK(ok && cut == len && back > 0 && back <= 5 && bad == 0, "T02 a stick error after a read that reached the file's end: retried, not taken for a file cut short");
        {   /* within one attempt: a read that reaches the end, then a read the stick fails. Only the last read counts. */
            int sl = -1; fstate *st = st_use(&vr, &sl); uint8_t b[64]; int e1 = -1, e2 = -1;
            if (st) {
                st->spos = st->slen - 10; s_set(st->stream, st->base + st->spos); cb_read(st, b, 64); e1 = st->eof;
                st->spos = 1000; s_set(st->stream, st->base + 1000); g_io_fail = 1; cb_read(st, b, 64); g_io_fail = 0; e2 = st->eof;
                st_done(sl);
            }
            CHECK(e1 == 1 && e2 == 0, "T02 the end-of-file mark is the last read's: a stick error after reaching the end is an error, not a cut");
        }
        f_d0(&vr);
    }
    /* bytes too many between the header and the first frame, silent music at the start: the search for frame 0 divides by nothing,
     * and dr_flac's own check ended the player (review of 2026-12-24) */
    static const size_t JUNK[] = { 1, 100, 4096, 20000, 65536 }; static reader z; uint32_t dice = 12345; int wrong = 0, mute = 0;
    g_cut = 0; g_quiet = 30;
    for (unsigned k = 0; k < sizeof JUNK / sizeof *JUNK; k++) {
        g_junk = JUNK[k]; make_flac();
        if (!rd_open(&z)) { mute++; continue; }
        for (int i = 0; i < 12; i++) { dice = dice * 1103515245u + 12345; uint32_t to = (dice >> 8) % (FRAMES - 1024); f_fileread(&z, to, o, 1024); wrong += right(o, to, 1024); if (to > BLK * 31u && silent(o, 1024)) mute++; }
        f_d0(&z);
    }
    CHECK(!wrong && !mute, "F10 bytes too many before the first frame: every jump of 60 arrives, and nothing ends the player");
    RESULT();
}
