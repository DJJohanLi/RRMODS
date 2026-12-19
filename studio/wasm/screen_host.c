/* screen_host.c -- RRMODS Studio: the two screen planes RRMODS draws on.
 *
 *  - fb1, the overlay plane: a device RRMODS' own platform/display.c opens, sets
 *    a mode on, maps and draws into. JavaScript puts it over the play screen.
 *  - the play screen's waveforms. The player draws each column of the 536 x 268
 *    window with ui_PlayMode_Wave_SetUpData and fills each 300 x 34 overview;
 *    both calls go through the hooks wave.c puts there, so 3-band drawing, the
 *    empty overview while a track loads and wave_overview = off are wave.c's.
 *
 * The stock waveform is an ESTIMATE: the player's drawing is closed code, so
 * Studio draws a plain blue one of the same heights. Beat and cue marks and
 * the playhead are drawn by sim/screen.js on top, as the stock caller does.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
#include "player.h"
#include "../../source/src/platform/display.h"
#include "ui/layered_wave.h"
#include <linux/fb.h>
#include <sys/mman.h>
#include <asm-generic/ioctl.h>

/* ------------------------------------ fb1 ----------------------------------- */
/* What display.c says of the i.MX driver: the plane boots blanked in a 240 x 320
 * mode (960 rows of memory, 460,800 bytes), and a bigger mode gets more memory. Any other request
 * fails, as an unknown one would. Which picture is on it comes from display.h's calls (below):
 * a version of RRMODS without a base picture never makes the last two. */
#define FB1_POS   _IOWR('F', 0x24, uint32_t)       /* struct mxcfb_pos { u16 x, y } */
#define FB1_ALPHA _IOW('F', 0x21, uint64_t)        /* struct mxcfb_gbl_alpha { int enable, alpha } */
static struct { struct fb_var_screeninfo var; unsigned smem; int on, x, y, alpha; } g_fb1 = { { 240, 320, 240, 960, 0, 0, 16, 0 }, 460800, 0, 0, 0, 255 };
static _Alignas(8) uint16_t g_fb1_px[800 * 480];
int sim_fb1_ioctl(unsigned long request, void *arg)
{
    if (request == FBIOGET_VSCREENINFO) { memcpy(arg, &g_fb1.var, sizeof g_fb1.var); return 0; }
    if (request == FBIOGET_FSCREENINFO) {
        struct fb_fix_screeninfo fix = { "DISP3 FG", g_fb1.smem, g_fb1.var.xres_virtual * 2 };
        memcpy(arg, &fix, sizeof fix);
        return 0;
    }
    if (request == FBIOPUT_VSCREENINFO) {
        const struct fb_var_screeninfo *v = arg;
        if (v->bits_per_pixel != 16 || v->xres_virtual * v->yres_virtual * 2 > sizeof g_fb1_px) return -1;
        g_fb1.var = *v;
        if (v->xres_virtual * v->yres_virtual * 2 > g_fb1.smem) g_fb1.smem = v->xres_virtual * v->yres_virtual * 2;
        return 0;
    }
    if (request == FBIOBLANK) { g_fb1.on = !arg; return 0; }        /* FB_BLANK_UNBLANK is 0 */
    if (request == FB1_POS) { const uint16_t *p = arg; g_fb1.x = p[0]; g_fb1.y = p[1]; return 0; }
    if (request == FB1_ALPHA) { const int *a = arg; g_fb1.alpha = a[0] ? a[1] : 255; return 0; }
    return -1;
}
void *mmap(void *at, size_t n, int protection, int flags, int fd, long offset)
{
    (void)at; (void)protection; (void)flags; (void)offset;
    return fd == SIM_FB1 && n <= sizeof g_fb1_px ? (void *)g_fb1_px : MAP_FAILED;
}
int munmap(void *at, size_t n) { (void)at; (void)n; return 0; }
/* So JavaScript repaints only when the plane looks different: RRMODS just writes
 * into it, so this is a number made from every pixel shown. */
EXPORT(studio_view_changes) unsigned studio_view_changes(void)
{
    const uint64_t *p = (const uint64_t *)(const void *)g_fb1_px;
    uint64_t sum = 1469598103934665603ull + (unsigned)g_fb1.on;
    unsigned n = g_fb1.on ? g_fb1.var.xres * g_fb1.var.yres / 4 : 0;
    for (unsigned i = 0; i < n; i++) sum = (sum ^ p[i]) * 1099511628211ull;
    sum ^= (uint64_t)(unsigned)g_fb1.x << 40 ^ (uint64_t)(unsigned)g_fb1.y << 20 ^ (unsigned)g_fb1.alpha ^ (uint64_t)g_fb1.var.xres << 50;
    return (unsigned)(sum ^ sum >> 32);
}
EXPORT(studio_view_on) int studio_view_on(void) { return g_fb1.on; }
EXPORT(studio_view_x) int studio_view_x(void) { return g_fb1.x; }
EXPORT(studio_view_y) int studio_view_y(void) { return g_fb1.y; }
EXPORT(studio_view_w) int studio_view_w(void) { return (int)g_fb1.var.xres; }
EXPORT(studio_view_h) int studio_view_h(void) { return (int)g_fb1.var.yres; }
EXPORT(studio_view_alpha) int studio_view_alpha(void) { return g_fb1.alpha; }
EXPORT(studio_view_px) const uint16_t *studio_view_px(void) { return g_fb1_px; }

/* The view's own name, for lessons and the text transcript: the modules' calls pass through here
 * on their way to display.c (build-menu.sh, --wrap). A base picture lies under the view. */
static const char *g_view_name = "", *g_base_name = "";
static const char *name_of(const rrp_view *v) { return v->name ? v->name : "view"; }
int __real_rrp_fb1_show(const rrp_view *v);
void __real_rrp_fb1_hide(void);
int __real_rrp_fb1_base_show(const rrp_view *v);
void __real_rrp_fb1_base_hide(void);
int __wrap_rrp_fb1_show(const rrp_view *v) { int rc = __real_rrp_fb1_show(v); if (rc >= 0) g_view_name = name_of(v); return rc; }
void __wrap_rrp_fb1_hide(void) { g_view_name = ""; __real_rrp_fb1_hide(); }
int __wrap_rrp_fb1_base_show(const rrp_view *v) { int rc = __real_rrp_fb1_base_show(v); if (rc >= 0) g_base_name = name_of(v); return rc; }
void __wrap_rrp_fb1_base_hide(void) { g_base_name = ""; __real_rrp_fb1_base_hide(); }
EXPORT(studio_view_name) const char *studio_view_name(void) { return *g_view_name ? g_view_name : g_base_name; }

/* --------------------------------- waveforms --------------------------------- */
#define WIDTH   536                                /* wave.c: WIDTH, HEIGHT, EXTENT, CENTER, OV_W, OV_H */
#define HEIGHT  268
#define EXTENT  52
#define CENTER(d) (65u + (unsigned)(d) * 136u)
#define OV_WIDTH 300
#define OV_HEIGHT 34
#define RGB565(r, g, b) (uint16_t)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3))
#define OUTER RGB565(30, 110, 235)
#define CORE  RGB565(150, 210, 255)

const uint8_t *sim_wave(int deck, uint32_t *count);       /* library_host.c */
static uint16_t g_window[WIDTH * HEIGHT], g_overview[2][OV_WIDTH * OV_HEIGHT];
static struct xz_layered_data g_data[2];
static uint32_t g_record[2], g_record_cell[2], g_ov_window[2];
static uint8_t g_zero[16];

static int data_of(int d)
{
    uint32_t count;
    const uint8_t *bands = sim_wave(d, &count);
    if (bands != g_data[d].bands || count != g_data[d].count) {
        uint32_t most = 1;
        for (uint32_t i = 0; i < count; i++) { uint32_t sum = (uint32_t)bands[3 * i] + bands[3 * i + 1] + bands[3 * i + 2]; if (sum > most) most = sum; }
        g_data[d] = (struct xz_layered_data){ bands, count, most, XZ_LAYERED_THREE_BAND, { 0, 0, 0 } };
    }
    return count != 0;
}
/* A new track of the same length on this deck: measure it again. */
EXPORT(studio_wave_changed) void studio_wave_changed(int d) { if (d == 0 || d == 1) g_data[d].count = 0; }

typedef void (*column_fn)(unsigned deck, unsigned x, unsigned first, unsigned end, float zoom);
void sim_stock_column(unsigned d, unsigned x, unsigned first, unsigned end, float zoom)
{
    struct xz_layered_col col;
    (void)zoom;
    for (unsigned y = 0; y < EXTENT; y++) g_window[(CENTER(d) - y) * WIDTH + x] = 0;
    if (!xz_layered_heights(&g_data[d], first, end, EXTENT, &col)) return;
    for (unsigned y = 0; y < EXTENT; y++) g_window[(CENTER(d) - y) * WIDTH + x] = y < col.h[1] / 2 ? CORE : y < col.h[0] ? OUTER : 0;
}
int sim_unlock(void *window) { (void)window; return 0; }

EXPORT(studio_wave_window) uint16_t *studio_wave_window(void) { return g_window; }
EXPORT(studio_wave_width) int studio_wave_width(void) { return WIDTH; }
EXPORT(studio_wave_height) int studio_wave_height(void) { return HEIGHT; }
EXPORT(studio_wave_center) int studio_wave_center(int d) { return (int)CENTER(d); }
EXPORT(studio_wave_extent) int studio_wave_extent(void) { return EXTENT; }

/* One deck's lane: column x shows entries start + x * per to start + (x + 1) * per.
 * Columns outside the track stay black. Returns the columns drawn from data. */
static column_fn ready(int d, uint16_t *window, int mono)         /* the player's state for drawing a column, and what draws it */
{
    POKE(WV_ST + 0x44, (uintptr_t)window);         /* wave.c: WV_PIXELS, and a column's flags (none here) */
    g_record_cell[d] = (uint32_t)(uintptr_t)&g_record[d];
    POKE(WV_ST + (uint32_t)d * 32 + 4, (uintptr_t)&g_record_cell[d]);
    g_record_cell[d] = (uint32_t)(uintptr_t)&g_record[d] - WV_FLAGS;
    POKE(WV_MONO + (uint32_t)d * WV_MONO_STRIDE + 12, mono);
    void *hook;
    return sim_hook_at(WV_SETUP, &hook) ? (column_fn)hook : sim_stock_column;
}
EXPORT(studio_wave_draw) int studio_wave_draw(int d, int start, int per, int mono)
{
    if (d < 0 || d > 1 || per < 1) return 0;
    for (unsigned y = CENTER(d) - EXTENT + 1; y <= CENTER(d) + EXTENT - 1; y++) memset(g_window + y * WIDTH, 0, WIDTH * sizeof *g_window);
    if (!data_of(d)) return 0;
    column_fn draw = ready(d, g_window, mono);
    int drawn = 0;
    for (unsigned x = 0; x < WIDTH; x++) {
        long first = (long)start + (long)x * per;
        if (first < 0 || first >= (long)g_data[d].count) continue;
        uint32_t end = (uint32_t)(first + per) > g_data[d].count ? g_data[d].count : (uint32_t)(first + per);
        g_record[d] = (uint32_t)(uintptr_t)g_zero - (uint32_t)first * 16 - 12;
        draw((unsigned)d, x, (unsigned)first, end, 1.0f);
        for (unsigned y = 1; y < EXTENT; y++) g_window[(CENTER(d) + y) * WIDTH + x] = g_window[(CENTER(d) - y) * WIDTH + x];
        drawn++;
    }
    return drawn;
}

/* A frame of the player's own PLAY screen, 20 a second (player.c). The picture is
 * drawn when JavaScript asks; this is for a module that watches the player draw:
 * the column at the playhead of each loaded deck, into a window nobody sees.
 * ESTIMATE: that the player draws a paused deck's columns too. */
void sim_play_frame(void)
{
    static uint16_t unseen[WIDTH * HEIGHT];
    for (int d = 0; d < 2; d++) {
        uint32_t first = (uint32_t)(sim_decks[d].ms * 150 / 1000);
        if (!data_of(d) || first >= g_data[d].count) continue;
        g_record[d] = (uint32_t)(uintptr_t)g_zero - first * 16 - 12;
        column_fn draw = ready(d, unseen, 0);
        draw((unsigned)d, WIDTH / 2, first, first + 1, 1.0f);
    }
}

/* The 300 x 34 overview of the whole track (ui_Counter_FillWaveBuff_New). */
EXPORT(studio_wave_overview) uint16_t *studio_wave_overview(int d)
{
    if (d < 0 || d > 1) return NULL;
    uint16_t *px = g_overview[d];
    memset(px, 0, sizeof g_overview[d]);
    if (!data_of(d) || g_data[d].count < OV_WIDTH) return px;
    for (unsigned x = 0; x < OV_WIDTH; x++) {
        struct xz_layered_col c;
        uint32_t first = (uint32_t)((uint64_t)x * g_data[d].count / OV_WIDTH), end = (uint32_t)((uint64_t)(x + 1) * g_data[d].count / OV_WIDTH);
        if (!xz_layered_heights(&g_data[d], first, end, OV_HEIGHT, &c)) continue;
        for (unsigned y = 0; y < OV_HEIGHT && y < c.h[0]; y++) px[(OV_HEIGHT - 1 - y) * OV_WIDTH + x] = OUTER;
    }
    void *hook;
    if (sim_hook_at(OV_UNLOCK_SITE, &hook)) {
        static _Alignas(4) uint8_t sp[256];
        memcpy(sp + OV_SP_PIXELS, &px, 4);
        *(uint32_t *)(sp + OV_SP_PITCH) = OV_WIDTH;
        g_ov_window[0] = OV_WIDTH | OV_HEIGHT << 16;
        POKE(OV_DECKNUM, d);
        POKE(OV_WINDOWS + (uint32_t)d * 4, (uintptr_t)g_ov_window);
        ((int (*)(void *, const uint8_t *))hook)(g_ov_window, sp);
    }
    return px;
}
