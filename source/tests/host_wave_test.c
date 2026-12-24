/* host_wave_test.c -- XDJ-RR Mods: host test of src/mods/wave/wave.c (track data freed while it is drawn, overview cache).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * The real draw hook and overview fill run against a stand-in screen, with XZ's real renderer
 * (third_party/xz with our patches, prepared by tools/xz_sync.sh; its folder goes in with -I).
 * See tests/host.h.
 */
#include "ui/layered_wave.h"
#include "ui/layered_wave_source.h"
#include "host.h"
#include "../src/mods/wave/wave.h"
#include "../src/mods/screen/screen.h"
#include "../src/mods/browse/browse.h"
#include "../src/platform/media.h"
#include "../src/platform/peek.h"

int rrm_cfg(const char *k, char *o, size_t n) { (void)k; (void)o; (void)n; return 0; }
int rrm_cfg_on(const char *k, int d) { (void)k; return d; }
int rrm_inline_hook(uint32_t a, uint32_t b, uint32_t c, void *f, void **o) { (void)a; (void)b; (void)c; (void)f; (void)o; return -1; }
int rrm_call_hook(uint32_t a, uint32_t b, void *f) { (void)a; (void)b; (void)f; return -1; }
int rrp_peek(uint32_t a, void *o, size_t n) { (void)a; (void)o; (void)n; return -1; }
void rrm_screen_column_seen(void) {}
void rrm_thread_tag(const char *a, const char *b) { (void)a; (void)b; }
int rrm_thread_io_low(void) { return 0; }
void rrm_thread_background(const char *w) { (void)w; }
int rrm_browse_running(void) { return 0; }
int rrm_browse_anlz(const char *s, char *o, size_t n) { (void)s; (void)o; (void)n; return -1; }

/* what the stand-in player has at its addresses (words as wide as pointers here) */
static char t_st[0x80], t_mono[0x40000]; static uintptr_t t_deck, t_win[2];
static int t_unlock(void *w) { (void)w; return 0; }
#undef WV_ST
#undef WV_MONO
#undef OV_DECKNUM
#undef OV_WINDOWS
#undef DS_GR_UNLOCK
#define WV_ST (uintptr_t)t_st
#define WV_MONO (uintptr_t)t_mono
#define OV_DECKNUM (uintptr_t)&t_deck
#define OV_WINDOWS (uintptr_t)t_winp
#define DS_GR_UNLOCK (uintptr_t)t_unlock
static char t_winp[32];                             /* OV_WINDOWS: one window per 4 bytes on the unit; deck 0 only here */

static void *t_keep; static int t_freed, t_reuse;
static void t_free(void *p) { if (p) t_freed++; if (t_reuse && p) t_keep = p; else (free)(p); }
static void (*volatile t_in_draw)(void);            /* runs in the middle of a column, after the data was picked up */
static int t_skip;
static int t_column(uint16_t *px, size_t s, unsigned w, unsigned h, unsigned x, unsigned c, unsigned e, const struct xz_layered_data *d,
                    uint32_t a, uint32_t b, unsigned f, unsigned m, struct xz_layered_col *o)
{
    if (t_in_draw) t_in_draw();
    return t_skip ? 0 : xz_layered_column(px, s, w, h, x, c, e, d, a, b, f, m, o);
}
#define xz_layered_column t_column
#define free(p) t_free(p)
#include "../src/mods/wave/wave.c"
#undef free

static uint16_t t_px[WIDTH * HEIGHT], t_ov[OV_H * OV_W];
static char t_player[2][0x100], t_ro[2][16], t_impl[2], t_recs[4000 * 16], t_base[2][WV_FLAGS + 16];
static void *t_own[2];
static void stock(unsigned d, unsigned x, unsigned a, unsigned b, float z) { (void)d; (void)x; (void)a; (void)b; (void)z; }
#define PUT(at, v) do { void *v_ = (void *)(v); memcpy((at), &v_, sizeof v_); } while (0)
static void player(void)
{
    for (int d = 0; d < 2; d++) {
        PUT(t_player[d] + 0xc8, t_ro[d]); PUT(t_ro[d] + 4, &t_impl[d]);
        PUT(t_base[d] + WV_FLAGS, t_recs); t_own[d] = t_base[d]; PUT(t_st + d * 32 + 4, &t_own[d]);
    }
    PUT(t_st + 0x44, t_px); PUT(t_winp, t_win); t_win[0] = OV_W | OV_H << 16;
    g_stock = (fn_column)stock; g_mode = 1;
}
static struct prepared *track(int deck, uint8_t low, uint8_t high)      /* 3000 entries of one colour */
{
    struct prepared *p = t_reuse && t_keep ? t_keep : calloc(1, sizeof *p);
    t_keep = NULL; memset(p, 0, sizeof *p);
    p->player = (uintptr_t)t_player[deck]; p->impl = (uintptr_t)&t_impl[deck];
    p->load.count = 3000; p->load.kind = XZ_LAYERED_THREE_BAND; p->load.bands = malloc(9000); p->load.normalization = 120;
    for (int i = 0; i < 3000; i++) { p->load.bands[3 * i] = low; p->load.bands[3 * i + 1] = 0; p->load.bands[3 * i + 2] = high; }
    p->data = (struct xz_layered_data){ p->load.bands, 3000, 120, XZ_LAYERED_THREE_BAND, { 0, 0, 0 } };
    return p;
}
static void overview(void)
{
    char sp[64]; memset(sp, 0, sizeof sp); PUT(sp + OV_SP_PIXELS, t_ov); PUT(sp + OV_SP_PITCH, (uintptr_t)OV_W);
    memset(t_ov, 0x12, sizeof t_ov); ov_unlock(t_win, (const uint8_t *)sp);
}

/* the player's drawing thread is held up inside one column; meanwhile the track is changed and 2 s pass */
static int t_gone;
static void held_up(void) { int f = t_freed; t_in_draw = NULL; publish(0, NULL); later(2000); sweep(rrm_now_ms()); t_gone = t_freed != f; t_skip = t_gone; }

static int g_run;
static void *th_draw(void *a)
{
    (void)a; unsigned x = 0;
    while (__atomic_load_n(&g_run, __ATOMIC_RELAXED)) { column(0, x % WIDTH, x % 2000, x % 2000 + 3, 1.0f); if (++x % 64 == 0) { overview(); usleep(100); } }
    return NULL;
}

int main(void)
{
    player();
    publish(0, track(0, 100, 0)); column(0, 10, 5, 8, 1.0f);
    CHECK(g_stat_drawn == 1 && t_px[(65 - 5) * WIDTH + 10] != 0, "W1 a column is drawn from the published track");

    t_in_draw = held_up; column(0, 11, 5, 8, 1.0f);
    CHECK(!t_gone, "S01 the track's data is not freed while a held-up column still draws from it");
    t_skip = 0; int f = t_freed; sweep(rrm_now_ms());
    CHECK(t_gone || t_freed > f, "S01 it is freed once the column is done");

    /* F02: the next track's data comes to lie at the freed address */
    t_reuse = 1; struct prepared *a = track(0, 120, 0); publish(0, a); overview(); uint16_t blue = t_ov[(OV_H - 1) * OV_W + 50];
    publish(0, NULL); later(2000); sweep(rrm_now_ms()); struct prepared *b = track(0, 0, 120); publish(0, b);
    CHECK(a == b, "F02 (the allocator gave the same address again)");
    overview(); uint16_t white = t_ov[(OV_H - 1) * OV_W + 50];
    printf("     overview pixel: first track 0x%04x, second track 0x%04x\n", blue, white);
    CHECK(blue && white && blue != white, "F02 the overview shows the new track, not the one before");
    t_reuse = 0; publish(0, NULL); later(2000); sweep(rrm_now_ms());

    __atomic_store_n(&g_run, 1, __ATOMIC_RELAXED); f = t_freed;
    pthread_t th; pthread_create(&th, NULL, th_draw, NULL);
    struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0); int n = 0;
    do { publish(0, track(0, (uint8_t)(n * 7), 60)); later(1600); sweep(rrm_now_ms()); usleep(50); n++; clock_gettime(CLOCK_MONOTONIC, &t1); } while (t1.tv_sec - t0.tv_sec < 2);
    __atomic_store_n(&g_run, 0, __ATOMIC_RELAXED); pthread_join(th, NULL);
    publish(0, NULL); later(2000); sweep(rrm_now_ms());
    printf("     %d track changes while drawing, %u columns and %u overviews drawn\n", n, (unsigned)g_stat_drawn, (unsigned)g_ov_drawn);
    CHECK(n > 20 && g_stat_drawn > 100 && g_ov_drawn > 10 && t_freed - f == n, "S01 track changes against a drawing thread: every old track is freed exactly once");
    RESULT();
}
