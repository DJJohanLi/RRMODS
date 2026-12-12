/* menu.c -- XDJ-RR Mods: the on-screen MODS menu (d06 prototype).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Open:  SHIFT (either deck) + MENU (d28): opens the menu on the press, over
 *        the player view; the press, hold and release are kept from the
 *        player. With the menu open it closes it. Plain MENU stays stock.
 *        (UTILITY opens only on a MENU hold, 330 ms; so a quick SHIFT +
 *        MENU would not open it anyway.) Also (as before):
 *        hold SHIFT + BACK (stock does nothing for this combination), or
 *        hold INFO (d07). In BROWSE / TAG LIST / UTILITY the player treats a
 *        long INFO press like a press and opens its info screen behind the
 *        menu (d07 hardware). So the long press that opens the menu and its
 *        release are kept from the player (d08); the press down
 *        before it, every short INFO press and every INFO press while the menu
 *        is open are the player's as stock.
 * Use:   turn the browse knob = move / change, push = select / apply,
 *        BACK = one level back; on the main list BACK closes the menu.
 *
 * Keys: while the menu is open, and only then, the browse knob (turn and
 * push) and BACK go to the menu and are held back from the player, so the
 * browser underneath never moves. Every other control works as stock all the
 * time. Whether a press belongs to the menu is decided when it goes down: a
 * press the player saw keeps going to the player until it is released, and a
 * press the menu took stays with the menu until release, even if the menu
 * closes in between. The moment the menu closes, knob and BACK are stock.
 *
 * Ways out (the knob can never stay with the menu): BACK on the main list,
 * the Close item, 20 s without input, and any LOAD, source (rekordbox, MIDI,
 * USB1/2), USB STOP or top-row (BROWSE, TAG LIST, INFO, MENU) press. If the
 * screen layer can't be set up, the menu doesn't open and nothing is held.
 *
 * d22 (lean line): the XZ shell (Browser = MODERN, d20-d21) is not part of this
 * build. The Browser item is STOCK or MODS again; it shows only
 * while the browse module runs (browse = on, default off). browser = modern in
 * an old RRMODS.txt means STOCK.
 *
 * d18: the same plane also shows the MODS browser (src/mods/browse/browser.c)
 * at 800 x 310 from the top-left corner, opaque. With Browser = MODS
 * (setting browser = mods), a BROWSE press is kept from the player and opens
 * it; then the knob (with its speed), push, BACK and LOAD 1/2 are the
 * browser's. The same close keys close it (BROWSE itself then reaches the
 * player); SHIFT + BACK or INFO hold switch to the menu. No idle close (the
 * key-thread watchdog stays).
 *
 * Screen: fb1 ("DISP3 FG", the i.MX foreground plane rbp leaves unused, see
 * d05), 400 x 316 RGB565 in the middle of the 800 x 480 display. Slightly
 * see-through: the plane's global alpha (MXCFB_SET_GBL_ALPHA) is set from
 * menu_alpha (0..255, default 215). Drawn off-screen, then copied in one go.
 * Closing blanks fb1, moves it back to 0,0 and restores its old mode (moving
 * it first fixes d05's 240x300 read-back: the driver clipped the old 240x320
 * mode at y = 180).
 *
 * Changes from the menu apply at once and are not saved: power-off (and for
 * Color FX the next stick insert) brings back what RRMODS.txt says.
 *
 * Memory (d18b): fb1 starts with smem 460,800 bytes (240x320, virtual
 * 240x960), less than the browser's 800x310 needs. The driver grows smem
 * when a bigger mode is set (d16: 492,800 for 800x308, 768,000 for 800x480),
 * so fb_show() sets the mode first and checks line_length x height against
 * smem afterwards. d18 checked before the set and never opened the browser
 * unless d16's probe (Screenshot) had grown smem earlier in the session.
 *
 * d19: fb1 handling moved to src/platform/display.c and the key table, press
 * ownership and event queue to src/platform/input.h, unchanged.
 *
 * d27: "Deck settings" (only while the slip controls run, slip = on) opens its own
 * page: SLIP after load, Brake mode, Brake D1, Brake D2 (as ramp times from the
 * player's own table), Needle Lock, Back. PUSH toggles or opens a chooser, TURN
 * picks, PUSH applies, BACK cancels / goes back to the main list.
 *
 * d28 fix round: SHIFT + TAG LIST = Screenshot at any time (needs browse = on); the
 * picture lands in RRMODS_LOG/attempt-N/shot-N.raw at the next stick insert.
 *
 * Settings: menu = on (default) / off; menu_alpha = 0..255;
 *           menu_dump = <file> (bench only: draw into a file instead of fb1);
 *           menu_fb = <device> (bench only: fake fb1, default /dev/fb1).
 */
#include "../../core/rrm.h"
#include "../rrfx/rrfx.h"
#include "../colorfx/colorfx.h"
#include "../wave/wave.h"
#include "../screen/screen.h"
#include "../beatx/beatx.h"
#include "../keys/keys.h"
#include "../browse/browse.h"
#include "../slip/slip.h"
#include "../mixer/mixer.h"
#include "menu.h"
#include "../../platform/display.h"
#include "../../platform/input.h"
#include "ui/pixel_font.h"              /* XZ Mods, build/xz (third_party/xz) */

/* ------------------------------- keys ------------------------------------ */
#define IDLE_MS    20000

enum { EV_OPEN = 1, EV_CLOSE, EV_TURN, EV_PUSH, EV_BACK, EV_LOAD, EV_BOPEN, EV_SHOT };
#define SB_HOLD_MS 500                /* d18c: SHIFT + BACK held this long in the browser opens the menu (own timer) */
static const char *const CLOSE_WHY[] = { "?", "LOAD", "source button", "USB STOP", "top-row button", "SHIFT + MENU" };
#define WHY_SHIFT_MENU 5
#define N_WHY ((int)(sizeof CLOSE_WHY / sizeof *CLOSE_WHY))

static volatile int g_open;                  /* keys go to the menu (key thread sets 1, menu thread 0) */
static volatile int g_shift[3];
static volatile int g_cap[2];                /* [0] browse push, [1] BACK: this press is the menu's */
static volatile long g_last_input;
static volatile unsigned g_nheld;            /* keys held back (for the log) */
static volatile long g_beat;
static volatile int g_info_was_open;         /* INFO went down while the menu was open */
static volatile int g_info_opened;           /* this INFO hold opened the menu: keep its release */
static volatile int g_mode;                  /* while g_open: 0 = menu, 1 = MODS browser (set by the key thread) */
static volatile int g_brw_mods;              /* setting Browser: 0 STOCK, 1 MODS */
static volatile long g_sb_down;              /* d18c: SHIFT + BACK went down in the browser at (ms), 0 = not down */
static volatile int g_brw_failed;            /* the browser couldn't be shown: BROWSE stays stock until Browser is switched again */
/* Last values read from RRMODS.txt (menu thread after init). */
static int g_cfg_brw = -1;

/* single producer (key thread) / single consumer (menu thread) */
static rrp_evq g_q;
#define ev_push(t, d) rrp_ev_push(&g_q, (t), (d))
#define ev_pop(t, d) rrp_ev_pop(&g_q, (t), (d))

/* Key thread (uif::IKeyManager::onKey, before stock). 1 = hold back. */
static int menu_key(unsigned id, unsigned ch, unsigned op, const uint8_t *b)
{
    if (id == RRP_KEY_SHIFT) { rrp_shift_track(g_shift, ch, op); return 0; }
    if (g_open) {                     /* watchdog: never keep the knob if the menu thread is stuck */
        long now = rrm_now_ms();
        if (now - g_beat > 1500 || (g_mode == 0 && now - g_last_input > IDLE_MS + 3000)) {
            g_open = 0;
            rrm_log("MENU_RELEASED by the key thread (menu thread %ld ms silent, %ld ms idle) -- knob and BACK stock",
                    now - g_beat, now - g_last_input);
        }
    }
    int open = g_open, brw = open && g_mode == 1;
    if (id == RRP_KEY_BROWSE) {                                   /* d18: BROWSE opens our browser (Browser = MODS) */
        static volatile int cap_b;
        if (rrp_press(&cap_b, op, op == RRP_OP_DOWN && !open && g_brw_mods && !g_brw_failed && rrm_browse_running())) {   /* press to release is ours */
            if (op == 0) {
                g_mode = 1; g_open = 1;
                g_last_input = rrm_now_ms();
                ev_push(EV_BOPEN, 0);
            }
            g_nheld++;
            return 1;
        }
    }
    if (id == RRP_KEY_KNOB || id == RRP_KEY_BACK) {
        int k = id == RRP_KEY_BACK;
        if (op == 4) {                                            /* knob turn */
            if (!open) return 0;
            int d = *(const int32_t *)(b + 12);
            if (brw) ev_push(EV_TURN, d > 100 ? 100 : d < -100 ? -100 : d);   /* the browser uses the speed (+-1/10/20) */
            else ev_push(EV_TURN, d > 0 ? 1 : d < 0 ? -1 : 0);
            g_nheld++;
            return 1;
        }
        int cap = rrp_press(&g_cap[k], op, open);                 /* owner of this press */
        if (!cap) {
            if (!open && k && op == 1 && (g_shift[1] || g_shift[2])) {
                g_mode = 0;                                       /* the MODS menu, as INFO hold */
                g_open = 1;                                       /* from now on: menu's */
                g_last_input = rrm_now_ms();
                ev_push(EV_OPEN, 0);
            }
            return 0;
        }
        if (brw && k && (g_shift[1] || g_shift[2] || g_sb_down)) {   /* SHIFT + BACK in the browser: the hold opens the menu */
            /* d18b on hardware: op 1 never came here (the player makes the hold
             * from a press it saw; we keep the press). The menu thread's own
             * timer (SB_HOLD_MS) opens the menu; a real op 1 still works. */
            rrm_log("MENU_KEY BACK op=%u with SHIFT (browser)", op);
            if (op == 0) g_sb_down = rrm_now_ms();
            if (op == 2 || op == 3) g_sb_down = 0;
            if (op == 1 && g_sb_down) { g_sb_down = 0; g_mode = 0; g_last_input = rrm_now_ms(); ev_push(EV_OPEN, 0); }
            g_nheld++;
            return 1;
        }
        if (brw && !k && op == 0 && (g_shift[1] || g_shift[2])) {   /* d18c: SHIFT + push in the browser = Screenshot */
            ev_push(EV_SHOT, 0);
            g_nheld++;
            return 1;
        }
        if (op == 0) ev_push(k ? EV_BACK : EV_PUSH, 0);
        g_nheld++;
        return 1;
    }
    if (id == RRP_KEY_MENU) {
        /* d28: SHIFT (either deck) + MENU opens the MODS menu over the player view,
         * or closes it when the menu is open. The press and its release are kept
         * from the player; plain MENU stays stock. The
         * owner is decided on the press: SHIFT let go before MENU's release still
         * keeps the release. Stock (CODE, rbp 1.08): the MENU key never asks
         * isShifted() (that answers only for deck-channel keys), so SHIFT + MENU
         * is a plain MENU press in stock. UTILITY opens on the MENU hold (330 ms),
         * not the press, so a quick SHIFT + MENU never reached
         * it; keeping the hold too covers a slow press. */
        static volatile int cap_m;
        if (rrp_press(&cap_m, op, op == RRP_OP_DOWN && (g_shift[1] || g_shift[2]))) {
            if (op == RRP_OP_DOWN) {
                if (open && g_mode == 0) {
                    ev_push(EV_CLOSE, WHY_SHIFT_MENU);
                    rrm_log("MENU_KEY SHIFT + MENU: closes the menu (kept from the player)");
                } else {
                    g_mode = 0; g_open = 1;               /* from the player view or the MODS browser */
                    g_last_input = rrm_now_ms();
                    ev_push(EV_OPEN, 2);
                    rrm_log("MENU_KEY SHIFT + MENU: opens the menu (kept from the player)");
                }
            }
            g_nheld++;
            return 1;
        }
    }
    if (id == RRP_KEY_TAGLIST) {
        /* d28 fix round: SHIFT (either deck) + TAG LIST = Screenshot of what the
         * screen shows now, menu, browser or readout included (fb0 + fb1). Press and release
         * kept from the player; plain TAG LIST is stock. Needs the browse module (browse = on). */
        static volatile int cap_t;
        if (rrp_press(&cap_t, op, op == RRP_OP_DOWN && (g_shift[1] || g_shift[2]))) {
            if (op == RRP_OP_DOWN) ev_push(EV_SHOT, 1);
            g_nheld++;
            return 1;
        }
    }
    if (id == RRP_KEY_INFO) {
        /* A press while open closes the menu (top row, below); its long press
         * must not open it again. INFO itself is never held back. */
        if (op == 0) { g_info_was_open = open && g_mode == 0; g_info_opened = 0; }   /* the browser closes; the hold may open the menu */
        if (op == 1 && (!open || g_mode == 1) && !g_info_was_open) {
            g_mode = 0; g_open = 1;
            g_info_opened = 1;
            g_last_input = rrm_now_ms();
            ev_push(EV_OPEN, 1);
            rrm_log("MENU_KEY INFO long press opens the menu: kept from the player");
            return 1;
        }
        if ((op == 2 || op == 3) && g_info_opened) {
            g_info_opened = 0;
            rrm_log("MENU_KEY INFO op=%u: release of the opening hold kept from the player", op);
            return 1;
        }
        rrm_log("MENU_KEY INFO op=%u (menu %s)", op, open ? "open" : "closed");
    }
    if (id == RRP_KEY_LOAD && (ch == 1 || ch == 2)) {         /* LOAD 1 / LOAD 2 */
        static volatile int cap_load[3];
        if (rrp_press(&cap_load[ch], op, brw)) {              /* d18: LOAD in the browser loads its track */
            if (op == 0) { ev_push(EV_LOAD, (int)ch); g_nheld++; }
            return 1;
        }
    }
    if (open && op == 0) { int w = rrp_close_key(id); if (w) ev_push(EV_CLOSE, w); }
    return 0;
}

/* ------------------------------ drawing ---------------------------------- */
#define MW 400
#define MH 316
#define MX 200
#define MY 82
#define RGB565(r, g, b) (uint16_t)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3))
#define C_BG     RGB565(10, 14, 26)
#define C_EDGE   RGB565(0, 150, 230)
#define C_TITLE  RGB565(255, 255, 255)
#define C_TEXT   RGB565(220, 228, 240)
#define C_DIM    RGB565(110, 120, 140)
#define C_SEL    RGB565(0, 80, 150)
#define C_EDIT   RGB565(120, 70, 0)
#define C_VAL    RGB565(120, 210, 255)
#define C_EDVAL  RGB565(255, 205, 60)
#define C_ON     RGB565(90, 230, 120)
#define C_OFF    RGB565(240, 110, 90)

static uint16_t g_px[MW * MH];               /* off-screen picture */

static void rect(int x, int y, int w, int h, uint16_t c)
{
    for (int j = y < 0 ? 0 : y; j < y + h && j < MH; j++)
        for (int i = x < 0 ? 0 : x; i < x + w && i < MW; i++) g_px[j * MW + i] = c;
}
static int text(int x, int y, const char *t, int sc, uint16_t c)
{
    for (; *t; t++, x += 6 * sc)
        for (unsigned r = 0; r < 7; r++) {
            uint8_t bits = xz_pixel_font_row((unsigned char)*t, r);
            for (int k = 0; k < 5; k++) if (bits & (16 >> k)) rect(x + k * sc, y + (int)r * sc, sc, sc, c);
        }
    return x;
}
static int text_w(const char *t, int sc) { return (int)strlen(t) * 6 * sc - sc; }

/* ------------------------------ menu state ------------------------------- */
enum { IT_RRFX, IT_TYPE, IT_EXTRA, IT_CFX, IT_BANK, IT_WAVE, IT_SCREEN, IT_KEYS, IT_DECK, IT_MIXER, IT_SLIP, IT_INFO, IT_SHOT, IT_BRW, IT_CLOSE, IT_N };
static const char *const LABEL[IT_N] = { "Beat FX mod", "Beat FX", "Beat FX extra", "Color FX", "Color FX bank", "Waveform", "Playhead", "Keys", "Deck settings", "Mixer", "Slip probe", "Info", "Screenshot", "Browser", "Close" };
/* d27: the Deck settings page (g_page 2) */
enum { DK_KEEP, DK_MODE, DK_VSA1, DK_VSA2, DK_NLOCK, DK_BACK, DK_N };
static const char *const DLABEL[DK_N] = { "SLIP after load", "Brake mode", "Brake D1", "Brake D2", "Needle Lock", "Back" };
/* d40: the Mixer page (g_page 3), only while the mixer module runs */
enum { MX_EQ, MX_FX, MX_BACK, MX_N };
static const char *const XLABEL[MX_N] = { "Channel EQ", "Beat FX channel", "Back" };
static volatile int g_xcur;

/* brake values offered by the chooser: Pioneer's ramp steps */
static const int VSA_STEPS[] = { 0, 12, 32, 48, 64, 96, 128, 160, 192, 224, 240, 255 };
#define N_VSA ((int)(sizeof VSA_STEPS / sizeof *VSA_STEPS))
static volatile int g_dcur;
static volatile int g_cur, g_edit, g_cand, g_page;    /* g_page 1 = info; g_cur/g_page also read by the key thread */
static volatile int g_shown;                 /* fb1 shows something */
static long g_shown_ms;

typedef struct {
    int rrfx, rtype, ron;                    /* rrfx: <0 not running */
    int cfx, bank, banks, con;               /* cfx: <0 nothing installed */
    int wave, won;                           /* wave: <0 not available */
    int bx, xtype;                           /* extra Beat FX: <0 n/a */
    int keys, kn;                            /* key notation: <0 n/a */
    int slip, sst[2][3];                     /* d24 step 6 slip probe: <0 not running */
    int deck; rrm_deckset ds;                /* d27 deck settings: <0 not running */
    int ph, left;                            /* d31 playhead: <0 not available */
    int mix, meq, mfx;                       /* d40 mixer: <0 not running */
} snap;
static snap g_s;
static void snap_take(snap *s)
{
    memset(s, 0, sizeof *s);
    s->rrfx = rrm_rrfx_info(&s->rtype, &s->ron);
    s->cfx = rrm_cfx_info(&s->bank, &s->banks, &s->con);
    s->wave = rrm_wave_info(&s->won);
    s->bx = rrm_beatx_info(&s->xtype);
    s->keys = rrm_keys_info(&s->kn);
    s->slip = rrm_slip_info(s->sst);
    s->deck = rrm_deck_info(&s->ds);
    s->ph = rrm_screen_playhead_info(&s->left);
    s->mix = rrm_mixer_info(&s->meq, &s->mfx);
}
static int usable(const snap *s, int it)
{
    switch (it) {
    case IT_RRFX: return s->rrfx >= 0;
    case IT_TYPE: return s->rrfx >= 0 && s->ron;
    case IT_CFX:  return s->cfx >= 0;
    case IT_BANK: return s->cfx >= 0 && s->con && s->banks;
    case IT_WAVE: return s->wave >= 0;
    case IT_EXTRA: return s->bx >= 0;
    case IT_KEYS: return s->keys >= 0;
    case IT_SLIP: return s->slip >= 0;
    case IT_DECK: return s->deck >= 0;
    case IT_SCREEN: return s->ph >= 0;
    case IT_MIXER: return s->mix >= 0;
    case IT_BRW:  return rrm_browse_running();
    }
    return 1;
}

/* Screenshot (d16) and Browser (d18) exist only while the browse module runs, Slip probe
 * (d24 step 6) only while slipprobe runs; hidden items are skipped. */
static int shown(int it)
{
    if (it == IT_SLIP) return g_s.slip >= 0;
    if (it == IT_DECK) return g_s.deck >= 0;
    if (it == IT_SCREEN) return g_s.ph >= 0;   /* d31: only while the screen module runs */
    if (it == IT_MIXER) return g_s.mix >= 0;   /* d40: only while the mixer module runs */
    return (it != IT_SHOT && it != IT_BRW) || rrm_browse_running();
}
static int n_shown(void) { int n = 0; for (int it = 0; it < IT_N; it++) n += shown(it); return n; }

static int g_alpha = 215;

/* info page numbers */
static char g_info[6][48];
static long g_cpu_ms; static unsigned long g_cpu_ticks;
static unsigned long num(const char **p)
{
    unsigned long v = 0;
    while (**p == ' ') (*p)++;
    while (**p >= '0' && **p <= '9') v = v * 10 + (unsigned)(*(*p)++ - '0');
    return v;
}
static int readfile(const char *path, char *buf, size_t n)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    ssize_t r = read(fd, buf, n - 1);
    close(fd);
    buf[r > 0 ? r : 0] = 0;
    return r > 0 ? 0 : -1;
}
static void info_update(int first)
{
    char buf[1024];
    snprintf(g_info[0], sizeof g_info[0], "RRMODS %s %s", RRM_VERSION, RRM_BUILD);
    /* modules */
    char *m = g_info[1]; size_t ml = sizeof g_info[1]; int o = 0;
    for (int i = 0; i < rrm_module_count() && o < (int)ml - 1; i++) {
        int st; const char *nm = rrm_module_state(i, &st);
        if (!nm || (st == 0 && (!strcmp(nm, "observe") || !strcmp(nm, "ledtest")))) continue;
        int a, b2, c;                                     /* live state where the module has one */
        if (!strcmp(nm, "rrfx") && st > 0 && rrm_rrfx_info(&a, &c) == 0) st = c;
        if (!strcmp(nm, "colorfx") && st >= 0) st = rrm_cfx_info(&a, &b2, &c) == 0 && c;
        if (!strcmp(nm, "wave") && st >= 0) st = rrm_wave_info(&c) == 0 && c;
        o += snprintf(m + o, ml - o, "%s%s %s", o ? "  " : "", nm, st > 0 ? "on" : st < 0 ? "ERR" : "off");
    }
    /* rbp CPU: utime + stime of this process (all threads) */
    if (readfile("/proc/self/stat", buf, sizeof buf) == 0) {
        const char *p = strrchr(buf, ')');
        if (p) {
            p++;
            for (int f = 3; f <= 13 && *p; f++) { while (*p == ' ') p++; while (*p && *p != ' ') p++; }
            unsigned long t = num(&p); t += num(&p);
            long now = rrm_now_ms();
            if (!first && now > g_cpu_ms) {
                long hz = sysconf(_SC_CLK_TCK); if (hz <= 0) hz = 100;
                long pc = (long)((t - g_cpu_ticks) * 100000UL / (unsigned long)hz / (unsigned long)(now - g_cpu_ms));
                snprintf(g_info[2], sizeof g_info[2], "Player CPU %ld%%  (%ld cores)", pc, sysconf(_SC_NPROCESSORS_ONLN));
            } else snprintf(g_info[2], sizeof g_info[2], "Player CPU ...");
            g_cpu_ticks = t; g_cpu_ms = now;
        }
    }
    if (readfile("/proc/loadavg", buf, sizeof buf) == 0) {
        char *e = buf; for (int k = 0; k < 3 && *e; k++) { while (*e && *e != ' ') e++; if (*e && k < 2) e++; }
        *e = 0;
        snprintf(g_info[3], sizeof g_info[3], "Load %.30s", buf);
    }
    if (readfile("/proc/meminfo", buf, sizeof buf) == 0) {
        unsigned long fr = 0, ca = 0;
        const char *p = strstr(buf, "MemFree:"); if (p) { p += 8; fr = num(&p); }
        p = strstr(buf, "\nCached:"); if (p) { p += 8; ca = num(&p); }
        snprintf(g_info[4], sizeof g_info[4], "RAM %lu MB free+cache (%lu free)", (fr + ca) / 1024, fr / 1024);
    }
    snprintf(g_info[5], sizeof g_info[5], "See-through: alpha %d/255", g_alpha);
}

static void value_str(const snap *s, int it, char *v, size_t n, uint16_t *c)
{
    *c = C_VAL; v[0] = 0;
    switch (it) {
    case IT_RRFX:
        if (s->rrfx < 0) { snprintf(v, n, "n/a"); *c = C_DIM; }
        else { snprintf(v, n, s->ron ? "ON" : "OFF"); *c = s->ron ? C_ON : C_OFF; }
        break;
    case IT_TYPE:
        if (g_edit && g_cur == IT_TYPE) { snprintf(v, n, "< %s >", rrm_rrfx_name(g_cand)); *c = C_EDVAL; }
        else if (s->rrfx < 0 || !s->ron) { snprintf(v, n, s->rrfx < 0 ? "n/a" : "stock 3"); *c = C_DIM; }
        else snprintf(v, n, "%s", rrm_rrfx_name(s->rtype));
        break;
    case IT_CFX:
        if (s->cfx < 0) { snprintf(v, n, "not set"); *c = C_DIM; }
        else { snprintf(v, n, s->con ? "ON" : "OFF"); *c = s->con ? C_ON : C_OFF; }
        break;
    case IT_BANK:
        if (g_edit && g_cur == IT_BANK) { snprintf(v, n, "< %d >", g_cand + 1); *c = C_EDVAL; }
        else if (s->cfx < 0 || !s->con) { snprintf(v, n, "-"); *c = C_DIM; }
        else if (!s->banks) { snprintf(v, n, "1 (no banks)"); *c = C_DIM; }
        else snprintf(v, n, "%d", s->bank + 1);
        break;
    case IT_WAVE:
        if (s->wave < 0) { snprintf(v, n, "stock"); *c = C_DIM; }
        else { snprintf(v, n, s->won ? "3-BAND" : "STOCK"); *c = s->won ? C_ON : C_VAL; }
        break;
    case IT_EXTRA:
        if (g_edit && g_cur == IT_EXTRA) { snprintf(v, n, "< %s >", rrm_beatx_name(g_cand)); *c = C_EDVAL; }
        else if (s->bx < 0) { snprintf(v, n, "n/a"); *c = C_DIM; }
        else { snprintf(v, n, "%s", rrm_beatx_name(s->xtype)); *c = s->xtype ? C_ON : C_DIM; }
        break;
    case IT_KEYS:
        if (g_edit && g_cur == IT_KEYS) { snprintf(v, n, "< %s >", rrm_keys_name(g_cand)); *c = C_EDVAL; }
        else if (s->keys < 0) { snprintf(v, n, "n/a"); *c = C_DIM; }
        else snprintf(v, n, "%s", rrm_keys_name(s->kn));
        break;
    case IT_SLIP:
        if (g_edit && g_cur == IT_SLIP) { snprintf(v, n, "< %s >", rrm_slip_name(g_cand)); *c = C_EDVAL; }
        else if (s->slip < 0) { snprintf(v, n, "n/a"); *c = C_DIM; }
        else {                                   /* per deck: S = slip mode, R = reverse */
            snprintf(v, n, "1:%c%c 2:%c%c", s->sst[0][0] == 1 ? 'S' : '-', s->sst[0][2] == 1 ? 'R' : '-',
                     s->sst[1][0] == 1 ? 'S' : '-', s->sst[1][2] == 1 ? 'R' : '-');
            *c = (s->sst[0][0] == 1 || s->sst[0][2] == 1 || s->sst[1][0] == 1 || s->sst[1][2] == 1) ? C_ON : C_VAL;
        }
        break;
    case IT_INFO: case IT_DECK: case IT_MIXER: snprintf(v, n, ">"); break;
    case IT_SCREEN:
        if (s->ph < 0) { snprintf(v, n, "n/a"); *c = C_DIM; }
        else { snprintf(v, n, s->left ? "LEFT" : "CENTRE"); *c = s->left ? C_ON : C_VAL; }
        break;
    case IT_BRW: snprintf(v, n, g_brw_mods ? "MODS" : "STOCK"); *c = g_brw_mods ? C_ON : C_VAL; break;
    }
}

/* d27: a brake value as its ramp time */
static void vsa_str(int v, char *o, size_t n)
{
    int ms = rrm_vsa_ms(v);
    if (v < 0) snprintf(o, n, "?");
    else if (ms < 0) snprintf(o, n, "%d", v);
    else if (ms == 0) snprintf(o, n, "instant");
    else if (ms < 1000) snprintf(o, n, "%d ms", ms);
    else snprintf(o, n, "%d.%02d s", ms / 1000, (ms % 1000 + 5) / 10 > 99 ? 99 : (ms % 1000 + 5) / 10);
}
static void dvalue_str(const snap *s, int it, char *v, size_t n, uint16_t *c)
{
    *c = C_VAL; v[0] = 0;
    int ed = g_edit && g_dcur == it;
    char t[20];
    switch (it) {
    case DK_KEEP: snprintf(v, n, s->ds.keep ? "ON" : "OFF"); *c = s->ds.keep ? C_ON : C_OFF; break;
    case DK_NLOCK: snprintf(v, n, s->ds.needlelock ? "LOCK" : "UNLOCK"); break;
    case DK_MODE:
        if (ed) { snprintf(v, n, "< %s >", g_cand == 0 ? "T&R" : rrm_brake_mode_name(g_cand)); *c = C_EDVAL; }
        else { int m = s->ds.mode; snprintf(v, n, "%s", m == 0 ? "T&R" : m < 0 ? "?" : rrm_brake_mode_name(m)); }
        break;
    case DK_VSA1: case DK_VSA2:
        if (ed) { vsa_str(VSA_STEPS[g_cand], t, sizeof t); snprintf(v, n, "< %s >", t); *c = C_EDVAL; }
        else { vsa_str(s->ds.vsa[it - DK_VSA1], v, n); if (s->ds.vsa[it - DK_VSA1] <= 0) *c = C_DIM; }
        break;
    }
}

/* d40: the Mixer page values */
static void xvalue_str(const snap *s, int it, char *v, size_t n, uint16_t *c)
{
    *c = C_VAL; v[0] = 0;
    switch (it) {
    case MX_EQ:
        if (s->meq < 0) { snprintf(v, n, "n/a"); *c = C_DIM; }
        else { snprintf(v, n, s->meq ? "DJM600" : "STOCK"); *c = s->meq ? C_ON : C_VAL; }
        break;
    case MX_FX:
        if (s->mfx < 0) { snprintf(v, n, "n/a"); *c = C_DIM; }
        else { snprintf(v, n, "%s", rrm_mixer_fx_name(s->mfx)); *c = s->mfx ? C_ON : C_VAL; }
        break;
    }
}

static void draw(void)
{
    rect(0, 0, MW, MH, C_BG);
    rect(0, 0, MW, 2, C_EDGE); rect(0, MH - 2, MW, 2, C_EDGE);
    rect(0, 0, 2, MH, C_EDGE); rect(MW - 2, 0, 2, MH, C_EDGE);
    text(16, 12, "XDJ-RR MODS", 2, C_TITLE);
    text(MW - 14 - text_w(RRM_BUILD, 1), 18, RRM_BUILD, 1, C_DIM);
    rect(12, 36, MW - 24, 1, C_EDGE);
    const char *hint;
    if (g_page == 1) {
        text(16, 48, "Info", 2, C_TITLE);
        for (int i = 0; i < 6; i++) text(16, 76 + 26 * i, g_info[i], i == 1 ? 1 : 2, i == 1 ? C_VAL : C_TEXT);
        hint = "PUSH or BACK: back   TURN: show the splash";
    } else if (g_page == 2) {                    /* d27: Deck settings */
        text(16, 44, "Deck settings", 2, C_TITLE);
        for (int it = 0; it < DK_N; it++) {
            int y = 70 + 30 * it;
            if (it == g_dcur) rect(6, y, MW - 12, 28, g_edit ? C_EDIT : C_SEL);
            text(16, y + 6, DLABEL[it], 2, C_TEXT);
            char v[24]; uint16_t c;
            dvalue_str(&g_s, it, v, sizeof v, &c);
            if (v[0]) text(MW - 16 - text_w(v, 2), y + 6, v, 2, c);
        }
        hint = g_edit ? "TURN choose   PUSH apply   BACK cancel" : "TURN move   PUSH select   BACK back";
    } else if (g_page == 3) {                    /* d40: Mixer */
        text(16, 44, "Mixer", 2, C_TITLE);
        for (int it = 0; it < MX_N; it++) {
            int y = 70 + 30 * it;
            if (it == g_xcur) rect(6, y, MW - 12, 28, C_SEL);
            text(16, y + 6, XLABEL[it], 2, C_TEXT);
            char v[24]; uint16_t c;
            xvalue_str(&g_s, it, v, sizeof v, &c);
            if (v[0]) text(MW - 16 - text_w(v, 2), y + 6, v, 2, c);
        }
        text(16, 70 + 30 * MX_N + 8, "EQ: UTILITY EQ CURVE = EQ only", 1, C_DIM);
        text(16, 70 + 30 * MX_N + 22, "Beat FX: SHIFT + CH switch = MIC / AUX", 1, C_DIM);
        hint = "TURN move   PUSH change   BACK back";
    } else {
        int ns = n_shown(), pitch = ns > 14 ? 16 : ns > 13 ? 17 : ns > 12 ? 19 : ns > 11 ? 20 : ns > 10 ? 22 : ns > 9 ? 24 : 27, row = 0;   /* 10-15 rows still fit above the hint line (d31: 14 = pitch 17; d40: 15 = pitch 16) */
        for (int it = 0; it < IT_N; it++) {
            if (!shown(it)) continue;
            int y = 42 + pitch * row++, ok = usable(&g_s, it);
            if (it == g_cur) rect(6, y, MW - 12, pitch - 2, g_edit ? C_EDIT : C_SEL);
            text(16, y + (pitch - 17) / 2, LABEL[it], 2, ok ? C_TEXT : C_DIM);
            char v[24]; uint16_t c;
            value_str(&g_s, it, v, sizeof v, &c);
            if (v[0]) text(MW - 16 - text_w(v, 2), y + (pitch - 17) / 2, v, 2, c);
        }
        hint = g_edit ? "TURN choose   PUSH apply   BACK cancel" : "TURN move   PUSH select   BACK close";
    }
    rect(12, MH - 26, MW - 24, 1, C_EDGE);
    text((MW - text_w(hint, 1)) / 2, MH - 17, hint, 1, C_DIM);
}

/* ------------------------------- views ----------------------------------- */
static int g_shown_mode;                     /* what fb1 shows: 0 menu, 1 MODS browser (d18) */
static uint16_t g_bpx[BRW_W * BRW_H];        /* the browser's off-screen picture */
static void render_brw(void) { rrm_brw_draw(g_bpx); }
/* d18: one plane, two layouts. Menu: 400 x 316 at 200,82, alpha menu_alpha.
 * Browser: 800 x 310 at 0,0, opaque (the deck strip below y 312 stays visible). */
static rrp_view view(int mode)
{
    if (mode) return (rrp_view){ BRW_W, BRW_H, 0, 0, 255, g_bpx, render_brw, "browser", 0 };
    return (rrp_view){ MW, MH, MX, MY, g_alpha, g_px, draw, "menu", 0 };
}
static void present(void) { rrp_fb1_present(); }
static int fb_show(void)
{
    char v[16];
    g_alpha = 215;
    if (rrm_cfg("menu_alpha", v, sizeof v)) {
        const char *p = v; unsigned long a = num(&p);
        if (p != v && !*p) g_alpha = a > 255 ? 255 : (int)a;
    }
    rrp_view w = view(g_shown_mode);
    return rrp_fb1_show(&w);
}

/* ------------------- d30 step 10 (d): stems badge, stock browser ---------- *
 * While the stock browser shows a list and the row under its
 * cursor is a track with a stems bank on the stick (rrm_brw_stock_stems), a small teal box
 * with the four-bar glyph and "STEMS" in the top-right corner of the browser's title bar
 * (box 692..795 x 4..31; the stock rows start at y 36; the corner's own
 * contents *unconfirmed*: check on a screenshot). Checked every 100 ms; lowest priority on
 * the plane: the menu, the MODS browser, the splash and the Beat FX time readout go first.
 * Menu thread only (fb1 has one owner). */
#define BD_W  104
#define BD_H  28
#define BD_X  692
#define BD_Y  4
#define C_STEMS RGB565(63, 208, 176)
static int g_bd_shown, g_bd_failed;
static unsigned g_bd_shows;
static long g_bd_last, g_bd_since;
static uint16_t g_bdpx[BD_W * BD_H];
static void bd_draw(void)
{
    for (int i = 0; i < BD_W * BD_H; i++) g_bdpx[i] = C_BG;
    for (int i = 0; i < BD_W; i++) { g_bdpx[i] = C_STEMS; g_bdpx[(BD_H - 1) * BD_W + i] = C_STEMS; }
    for (int j = 0; j < BD_H; j++) { g_bdpx[j * BD_W] = C_STEMS; g_bdpx[j * BD_W + BD_W - 1] = C_STEMS; }
    static const int H[4] = { 6, 12, 8, 10 };
    int x = 10, base = (BD_H + 14) / 2;                   /* bars on the text's baseline */
    for (int b = 0; b < 4; b++)
        for (int j = base - H[b]; j < base; j++) for (int i = 0; i < 3; i++) g_bdpx[j * BD_W + x + b * 5 + i] = C_STEMS;
    x += 4 * 5 + 6;
    for (const char *c = "STEMS"; *c; c++, x += 12)
        for (unsigned r = 0; r < 7; r++) {
            uint8_t bits = xz_pixel_font_row((unsigned char)*c, r);
            for (int k = 0; k < 5; k++)
                if (bits & (16 >> k))
                    for (int dy = 0; dy < 2; dy++) for (int dx = 0; dx < 2; dx++) {
                        int px = x + k * 2 + dx, py = base - 14 + (int)r * 2 + dy;
                        if (px >= 0 && px < BD_W && py >= 0 && py < BD_H) g_bdpx[py * BD_W + px] = C_STEMS;
                    }
        }
}
static void bd_hide(const char *why)
{
    if (!g_bd_shown) return;
    rrp_fb1_hide();
    g_bd_shown = 0;
    if (g_bd_shows <= 3 || g_bd_shows % 50 == 0)        /* light: the first few, then every 50th */
        rrm_log("STEMS_BADGE shown %ld ms (%s); %u badges so far", rrm_now_ms() - g_bd_since, why, g_bd_shows);
}

/* ------------------------- d28: Beat FX time readout --------------------- *
 * A small opaque box over the stock Beat FX beat number while SHIFT + LEVEL/DEPTH
 * turns (src/mods/fxtime). Where the number is: the play screen's Beat FX indicator
 * (CTRL_PLAY_MODE, a 128 x 260 panel; beat digits at 29..80,212 and the BEAT label at
 * 97,223 in it, CODE). d28 package 1 assumed the panel at the bottom of the middle column
 * (box at 344,426; on the unit: the wrong place). The window
 * record Obj_WS_BROWSER_Normal_WIN_PLAY_MODE (rect 672,0 - 800,260, CODE) puts it in the
 * top-right column. Package 2 (box 680..791 x 210..237; still a little
 * off, too far left): the screenshots (shot-5, no readout) put the stock "1/4" at
 * x 729..762, y 213..230 and the BEAT label at 770..793, y 224..230, with the panel's
 * left frame line at x 690; the old box left the "T" of BEAT showing at 792. The box now
 * covers 695..798 x 208..235: the number and the whole label, inside the frame. Only while
 * neither the menu nor the MODS browser is shown; opening either hides it first. Menu
 * thread only (fb1 has one owner). */
#define RO_W  104
#define RO_H  28
#define RO_X  695
#define RO_Y  208
#define RO_MS 1500
static volatile int g_menu_up;
static int g_sp_state;                            /* v1.0.0 splash: 0 waiting, 1 shown, 2 done */
static volatile int g_ro_val, g_ro_pct;
static char g_ro_txt[12];                  /* d35: a short text readout (g_ro_pct 2) */
static volatile unsigned g_ro_req;
static volatile long g_ro_at;
static int g_ro_shown, g_ro_failed;
static unsigned g_ro_seen, g_ro_n, g_ro_shows;
static long g_ro_since;
static uint16_t g_ropx[RO_W * RO_H];
void rrm_menu_readout(int value, int pct)
{
    if (!g_menu_up) return;
    g_ro_val = value; g_ro_pct = pct; g_ro_at = rrm_now_ms();
    __atomic_add_fetch(&g_ro_req, 1, __ATOMIC_RELEASE);
}
void rrm_menu_readout_text(const char *t)
{
    if (!g_menu_up || !t) return;
    snprintf(g_ro_txt, sizeof g_ro_txt, "%s", t);
    g_ro_val = 0; g_ro_pct = 2; g_ro_at = rrm_now_ms();
    __atomic_add_fetch(&g_ro_req, 1, __ATOMIC_RELEASE);
}
int rrm_menu_readout_ok(void) { return g_menu_up; }
/* d42: SHIFT + AUX vinyl brake time: a small label ("BRAKE D1") over the time in big type, the
 * time as the Deck settings page shows it (vsa_str: "instant", "330 ms", "5.54 s") */
static char g_ro_lbl[16];
void rrm_menu_readout_brake(int decks, int v)
{
    if (!g_menu_up || !(decks & 3)) return;
    snprintf(g_ro_lbl, sizeof g_ro_lbl, "BRAKE %s", (decks & 3) == 3 ? "D1+D2" : decks & 1 ? "D1" : "D2");
    vsa_str(v, g_ro_txt, sizeof g_ro_txt);
    g_ro_val = v; g_ro_pct = 3; g_ro_at = rrm_now_ms();
    __atomic_add_fetch(&g_ro_req, 1, __ATOMIC_RELEASE);
}
/* text t at scale s (1 or 2), centred, top row y */
static void ro_text(const char *t, int s, int y)
{
    int n = (int)strlen(t), x = (RO_W - (n * 6 * s - s)) / 2;
    for (const char *c = t; *c; c++, x += 6 * s)
        for (unsigned r = 0; r < 7; r++) {
            uint8_t bits = xz_pixel_font_row((unsigned char)*c, r);
            for (int k = 0; k < 5; k++)
                if (bits & (16 >> k))
                    for (int dy = 0; dy < s; dy++) for (int dx = 0; dx < s; dx++) {
                        int px = x + k * s + dx, py = y + (int)r * s + dy;
                        if (px >= 0 && px < RO_W && py >= 0 && py < RO_H) g_ropx[py * RO_W + px] = C_EDVAL;
                    }
        }
}
static void ro_draw(void)
{
    char t[20];
    if (g_ro_pct == 2 || g_ro_pct == 3) snprintf(t, sizeof t, "%.8s", g_ro_txt);
    else snprintf(t, sizeof t, "%d %s", g_ro_val, g_ro_pct ? "%" : "ms");
    for (int i = 0; i < RO_W * RO_H; i++) g_ropx[i] = C_BG;
    for (int i = 0; i < RO_W; i++) { g_ropx[i] = C_EDGE; g_ropx[(RO_H - 1) * RO_W + i] = C_EDGE; }
    for (int j = 0; j < RO_H; j++) { g_ropx[j * RO_W] = C_EDGE; g_ropx[j * RO_W + RO_W - 1] = C_EDGE; }
    if (g_ro_pct == 3) {                                  /* label 7 px + 2 + value 14 px, inside the frame */
        ro_text(g_ro_lbl, 1, 3);
        ro_text(t, 2, 12);
    } else ro_text(t, 2, (RO_H - 14) / 2);
}
static void ro_hide(const char *why)
{
    if (!g_ro_shown) return;
    rrp_fb1_hide();
    g_ro_shown = 0;
    if (g_ro_shows <= 3 || g_ro_shows % 50 == 0)        /* light: the first few, then every 50th */
        rrm_log("FXTIME_READOUT shown %ld ms, %u updates (%s); %u readouts so far", rrm_now_ms() - g_ro_since, g_ro_n, why, g_ro_shows);
}
static void ro_tick(long now)
{
    unsigned r = __atomic_load_n(&g_ro_req, __ATOMIC_ACQUIRE);
    if (g_shown || g_sp_state == 1) { g_ro_seen = r; return; }   /* menu / browser / splash own the plane */
    if (!g_ro_shown) {
        if (r != g_ro_seen && now - g_ro_at < RO_MS && !g_ro_failed) {
            bd_hide("Beat FX time readout");             /* d30 step 10 (d): the readout goes first */
            rrp_view v = { RO_W, RO_H, RO_X, RO_Y, 255, g_ropx, ro_draw, "readout", 1 };
            if (rrp_fb1_show(&v) == 0) { rrp_fb1_present(); g_ro_shown = 1; g_ro_since = now; g_ro_n = 1; g_ro_shows++; }   /* present: the bench file is drawn only here */
            else { g_ro_failed = 1; rrm_log("FXTIME_READOUT fb1 not available -- no readout this session (the stock screen still shows the nearest beat)"); }
        }
        g_ro_seen = r;
        return;
    }
    if (r != g_ro_seen) { g_ro_seen = r; g_ro_n++; rrp_fb1_present(); }
    if (now - g_ro_at >= RO_MS) ro_hide("1.5 s after the last change");
}

/* ------------------------- v1.0.0: load splash ---------------------------- *
 * Once per power-on, when every module's init has run (rrm_core_ready), a card shows for
 * 3 s on the menu plane: RRMODS v<version> with a 3-band waveform stripe, "by @djjohanli",
 * the download link, how many modules loaded (and refused, if any) and a green bar that
 * fills from left to right as the 3 s run (d35; v1.0.0 to d34: it shrank). Setting splash = on (default) / off. No input is
 * taken; opening the menu or the MODS browser hides it first, and the Beat FX time readout
 * waits until it is gone. Menu thread only (fb1 has one owner). */
#define SP_W   384
#define SP_H   172
#define SP_X   208
#define SP_Y   96
#define SP_MS  3000
#define SP_WAIT 300                               /* after CORE_READY */
#define SP_LINK  RGB565(110, 180, 255)
#define SP_GREEN RGB565(90, 255, 140)
#define SP_TRACK RGB565(20, 60, 40)
#define SP_BLUE  RGB565(47, 107, 255)
#define SP_AMBER RGB565(255, 176, 32)
static long g_sp_t0, g_sp_ready, g_sp_last;
static int g_sp_loaded, g_sp_refused;
static uint16_t g_sppx[SP_W * SP_H];
static void sp_rect(int x, int y, int w, int h, uint16_t c)
{
    for (int j = y < 0 ? 0 : y; j < y + h && j < SP_H; j++)
        for (int i = x < 0 ? 0 : x; i < x + w && i < SP_W; i++) g_sppx[j * SP_W + i] = c;
}
static int sp_text(int x, int y, const char *t, int sc, uint16_t c)
{
    for (; *t; t++, x += 6 * sc)
        for (unsigned r = 0; r < 7; r++) {
            uint8_t bits = xz_pixel_font_row((unsigned char)*t, r);
            for (int k = 0; k < 5; k++) if (bits & (16 >> k)) sp_rect(x + k * sc, y + (int)r * sc, sc, sc, c);
        }
    return x;
}
static void sp_center(int y, const char *t, int sc, uint16_t c) { sp_text((SP_W - text_w(t, sc)) / 2, y, t, sc, c); }
static void sp_draw(void)
{
    long el = rrm_now_ms() - g_sp_t0;
    if (el < 0) el = 0;
    if (el > SP_MS) el = SP_MS;
    sp_rect(0, 0, SP_W, SP_H, C_BG);
    sp_rect(0, 0, SP_W, 2, C_EDGE); sp_rect(0, SP_H - 2, SP_W, 2, C_EDGE);
    sp_rect(0, 0, 2, SP_H, C_EDGE); sp_rect(SP_W - 2, 0, 2, SP_H, C_EDGE);
    char t[48];
    snprintf(t, sizeof t, "RRMODS v%s", RRM_VERSION);       /* RR white, MODS cyan, the rest white */
    int x = (SP_W - text_w(t, 4)) / 2;
    x = sp_text(x, 18, "RR", 4, C_TITLE); x = sp_text(x, 18, "MODS", 4, RGB565(0, 200, 255)); sp_text(x, 18, t + 6, 4, C_TITLE);
    unsigned rnd = 5;                                        /* the 3-band stripe: blue lows, amber mids, white highs */
    for (int i = 28; i < SP_W - 28; i += 3) {
        rnd = rnd * 1103515245u + 12345u;
        int ph = (i * 16 / 11) & 63, tri = ph < 32 ? ph : 63 - ph;      /* |sin| stand-in, 0..31 */
        int v = (35 + 65 * tri / 31) * (55 + (int)((rnd >> 16) % 46)) * 8 / 10000;
        if (v < 1) v = 1;
        sp_rect(i, 64 - v, 2, 2 * v, SP_BLUE);
        sp_rect(i, 64 - v * 6 / 10, 2, 2 * (v * 6 / 10), SP_AMBER);
        if (v * 25 / 100 > 0) sp_rect(i, 64 - v * 25 / 100, 2, 2 * (v * 25 / 100), C_TITLE);
    }
    sp_center(78, "by @djjohanli", 2, C_TITLE);
    const char *link = "github.com/DJJohanLi/RRMODS";
    sp_center(104, link, 2, SP_LINK);
    sp_rect((SP_W - text_w(link, 2)) / 2, 104 + 16, text_w(link, 2), 1, SP_LINK);
    if (g_sp_refused) snprintf(t, sizeof t, "%d LOADED  %d REFUSED", g_sp_loaded, g_sp_refused);
    else snprintf(t, sizeof t, "%d MODS LOADED", g_sp_loaded);
    sp_center(130, t, 2, g_sp_refused ? C_EDVAL : SP_GREEN);
    int bw = SP_W - 56;
    sp_rect(28, 156, bw, 6, SP_TRACK);
    long fill = el < 0 ? 0 : el > SP_MS ? SP_MS : el;               /* d35: fills left to right */
    sp_rect(28, 156, (int)((long)bw * fill / SP_MS), 6, SP_GREEN);
}
static void sp_hide(const char *why)
{
    if (g_sp_state != 1) return;
    rrp_fb1_hide();
    g_sp_state = 2;
    rrm_log("SPLASH hidden after %ld ms (%s)", rrm_now_ms() - g_sp_t0, why);
}
/* d35: MODS menu > Info, turn the knob: the menu closes and the splash shows again (counts fresh) */
static volatile int g_sp_again;
static void sp_again(long now)
{
    g_sp_state = 0; g_sp_loaded = g_sp_refused = 0;
    g_sp_ready = now - SP_WAIT;                   /* shows at the next tick, the menu being closed */
    rrm_log("SPLASH again from MODS menu > Info");
}
static void sp_tick(long now)
{
    if (g_sp_state == 2) return;
    if (g_sp_state == 0) {
        if (!rrm_core_ready()) return;
        if (!g_sp_ready) {
            g_sp_ready = now;
            if (!rrm_cfg_on("splash", 1)) { g_sp_state = 2; rrm_log("SPLASH off"); return; }
        }
        if (now - g_sp_ready < SP_WAIT) return;
        if (g_shown) { g_sp_state = 2; rrm_log("SPLASH skipped (menu or browser already open)"); return; }
        for (int i = 0; i < rrm_module_count(); i++) {
            int st; rrm_module_state(i, &st);
            if (rrm_module_loaded(i)) g_sp_loaded++; else if (st < 0) g_sp_refused++;
        }
        g_sp_t0 = now; g_sp_last = now;
        rrp_view v = { SP_W, SP_H, SP_X, SP_Y, 255, g_sppx, sp_draw, "splash", 1 };
        if (rrp_fb1_show(&v) == 0) {
            g_sp_state = 1;
            rrm_log("SPLASH shown %dx%d at %d,%d: RRMODS v%s, %d modules loaded, %d refused", SP_W, SP_H, SP_X, SP_Y,
                    RRM_VERSION, g_sp_loaded, g_sp_refused);
        } else { g_sp_state = 2; rrm_log("SPLASH fb1 not available -- not shown"); }
        return;
    }
    if (now - g_sp_t0 >= SP_MS) { sp_hide("3 s"); return; }
    if (now - g_sp_last >= 100) { g_sp_last = now; rrp_fb1_present(); }   /* the bar fills */
}

/* ------------------------------ menu thread ------------------------------ */
static void menu_close(const char *why)
{
    g_open = 0;                                  /* knob and BACK are stock again now */
    g_edit = 0; g_page = 0;
    if (g_shown) {
        rrp_fb1_hide();
        g_shown = 0;
        rrm_log("%s (%s) after %ld ms, %u keys held back while open", g_shown_mode ? "BRW_CLOSED" : "MENU_CLOSED",
                why, rrm_now_ms() - g_shown_ms, g_nheld);
    }
}

/* Browser = v (0 STOCK, 1 MODS); what: the log line's start */
static void brw_set(int v, const char *what)
{
    g_brw_mods = v;
    g_brw_failed = 0;                            /* switching Browser again allows a new try */
    rrm_log("%s %s (%s)", what, v ? "MODS" : "STOCK", v ? "BROWSE opens the MODS browser" : "BROWSE is stock");
}

/* Follow RRMODS.txt at start and when the stick's values change (re-insert).
 * Applied only while nothing of ours is shown; the menu item changes them for this boot. */
/* d22: "modern" (the parked XZ shell) and anything else = STOCK */
static int cfg_browser(void) { char v[16]; return rrm_cfg("browser", v, sizeof v) && !strcmp(v, "mods"); }
static void cfg_follow(void)
{
    int b = cfg_browser();
    if (b != g_cfg_brw) { g_cfg_brw = b; if (b != g_brw_mods) brw_set(b, "MENU Browser from RRMODS.txt ->"); }
}

/* d27: nearest chooser step to a brake value */
static int vsa_step(int v)
{
    int best = 0;
    for (int i = 1; i < N_VSA; i++) if (abs(VSA_STEPS[i] - v) < abs(VSA_STEPS[best] - v)) best = i;
    return best;
}
static void deck_push(void)
{
    if (g_edit) {
        g_edit = 0;
        int rc;
        if (g_dcur == DK_MODE) { rc = rrm_deck_set_mode(g_cand); rrm_log("MENU_APPLY Brake mode -> %s rc=%d", rrm_brake_mode_name(g_cand), rc); }
        else {
            int d = g_dcur - DK_VSA1, v = VSA_STEPS[g_cand];
            rc = rrm_deck_set_vsa(d, v);
            rrm_log("MENU_APPLY Brake D%d -> %d (%d ms) rc=%d", d + 1, v, rrm_vsa_ms(v), rc);
        }
        return;
    }
    switch (g_dcur) {
    case DK_KEEP: rrm_log("MENU_SET SLIP after load -> %s rc=%d", g_s.ds.keep ? "OFF" : "ON", rrm_deck_set_keep(!g_s.ds.keep)); break;
    case DK_NLOCK: rrm_log("MENU_SET Needle Lock -> %s rc=%d", g_s.ds.needlelock ? "UNLOCK" : "LOCK", rrm_deck_set_needlelock(!g_s.ds.needlelock)); break;
    case DK_MODE: g_edit = 1; g_cand = g_s.ds.mode >= 0 ? g_s.ds.mode : 0; break;
    case DK_VSA1: case DK_VSA2: g_edit = 1; g_cand = vsa_step(g_s.ds.vsa[g_dcur - DK_VSA1]); break;
    case DK_BACK: g_page = 0; break;
    }
}

/* d40: Mixer page: PUSH toggles the EQ, steps the Beat FX channel SWITCH -> MIC -> AUX -> SWITCH */
static void mixer_push(void)
{
    switch (g_xcur) {
    case MX_EQ:
        if (g_s.meq >= 0) rrm_log("MENU_SET Channel EQ -> %s rc=%d", g_s.meq ? "STOCK" : "DJM600", rrm_mixer_set_eq(!g_s.meq));
        break;
    case MX_FX:
        if (g_s.mfx >= 0) { int w = (g_s.mfx + 1) % 3; rrm_log("MENU_SET Beat FX channel -> %s rc=%d", rrm_mixer_fx_name(w), rrm_mixer_set_fx(w)); }
        break;
    case MX_BACK: g_page = 0; break;
    }
}

static void do_push(void)
{
    if (g_page == 1) { g_page = 0; return; }
    if (g_page == 3) { mixer_push(); snap_take(&g_s); return; }
    if (g_page == 2) { deck_push(); snap_take(&g_s); return; }
    if (!usable(&g_s, g_cur)) { rrm_log("MENU_PUSH %s: not available", LABEL[g_cur]); return; }
    if (g_edit && g_cur == IT_SLIP) {            /* d24 step 6: run the action, stay in the chooser to repeat */
        rrm_log("MENU_APPLY Slip probe -> %s rc=%d", rrm_slip_name(g_cand), rrm_slip_action(g_cand));
        snap_take(&g_s);
        return;
    }
    if (g_edit) {                                /* apply */
        g_edit = 0;
        int rc = g_cur == IT_TYPE ? rrm_rrfx_set_type(g_cand) : g_cur == IT_EXTRA ? rrm_beatx_set(g_cand)
               : g_cur == IT_KEYS ? rrm_keys_set(g_cand) : rrm_cfx_set_bank(g_cand);
        rrm_log("MENU_APPLY %s -> %d rc=%d", LABEL[g_cur], g_cand + (g_cur == IT_BANK), rc);
        return;
    }
    switch (g_cur) {
    case IT_RRFX: rrm_log("MENU_SET Beat FX mod -> %s rc=%d", g_s.ron ? "OFF" : "ON", rrm_rrfx_set_on(!g_s.ron)); break;
    case IT_CFX:  rrm_log("MENU_SET Color FX -> %s rc=%d", g_s.con ? "OFF" : "ON", rrm_cfx_set_on(!g_s.con)); break;
    case IT_WAVE: rrm_log("MENU_SET Waveform -> %s rc=%d", g_s.won ? "STOCK" : "3-BAND", rrm_wave_set(!g_s.won)); break;
    case IT_TYPE: g_edit = 1; g_cand = g_s.rtype >= 1 ? g_s.rtype : 1; break;
    case IT_BANK: g_edit = 1; g_cand = g_s.bank; break;
    case IT_EXTRA: g_edit = 1; g_cand = g_s.xtype; break;
    case IT_KEYS: g_edit = 1; g_cand = g_s.kn; break;
    case IT_SLIP: g_edit = 1; g_cand = 0; break;
    case IT_INFO: g_page = 1; info_update(1); break;
    case IT_DECK: g_page = 2; g_dcur = 0; break;
    case IT_MIXER: g_page = 3; g_xcur = 0; break;
    case IT_SCREEN: if (g_s.ph >= 0) rrm_log("MENU_SET Playhead -> %s rc=%d", g_s.left ? "CENTRE" : "LEFT", rrm_screen_set_playhead(!g_s.left)); break;
    case IT_BRW:                                 /* d22: STOCK <-> MODS */
        brw_set(!g_brw_mods, "MENU_SET Browser ->");
        break;
    case IT_SHOT:
        menu_close("Screenshot");
        rrp_fb1_probe();
        rrm_log("MENU_SHOT screenshot of the screen in 0.7 s rc=%d", rrm_browse_capture(700));
        break;
    case IT_CLOSE: menu_close("Close"); break;
    }
}

static void do_turn(int d)
{
    if (!d) return;
    if (g_page == 1) { g_sp_again = 1; return; }  /* d35: Info, TURN: the load splash again */
    if (g_page == 3) { int c = g_xcur + (d > 0 ? 1 : -1); g_xcur = c < 0 ? 0 : c >= MX_N ? MX_N - 1 : c; return; }   /* d40 */
    if (g_page == 2) {                           /* d27: Deck settings */
        if (g_edit) {
            int n = g_dcur == DK_MODE ? 3 : N_VSA;
            g_cand += d > 0 ? 1 : -1;
            if (g_dcur == DK_MODE) { if (g_cand < 0) g_cand = n - 1; if (g_cand >= n) g_cand = 0; }
            else { if (g_cand < 0) g_cand = 0; if (g_cand >= n) g_cand = n - 1; }   /* brake: stops at the ends */
        } else {
            int c = g_dcur + (d > 0 ? 1 : -1);
            g_dcur = c < 0 ? 0 : c >= DK_N ? DK_N - 1 : c;
        }
        return;
    }
    if (g_edit) {
        if (g_cur == IT_TYPE) { g_cand += d; if (g_cand < 1) g_cand = 8; if (g_cand > 8) g_cand = 1; }
        else if (g_cur == IT_EXTRA) { g_cand += d; if (g_cand < 0) g_cand = 2; if (g_cand > 2) g_cand = 0; }
        else { g_cand += d > 0 ? 1 : -1; if (g_cand < 0) g_cand = 3; if (g_cand > 3) g_cand = 0; }   /* d35: one choice per event (a fast turn skipped some) */
        return;
    }
    int step = d > 0 ? 1 : -1;
    for (int k = d > 0 ? d : -d; k > 0; k--) {
        int nx = g_cur + step;
        while (nx >= 0 && nx < IT_N && !shown(nx)) nx += step;
        if (nx < 0 || nx >= IT_N) break;
        g_cur = nx;
    }
}

/* open the menu (want 0) or the MODS browser (want 1); d: 1 = INFO hold. 1 = shown */
static int open_view(int want, int d)
{
    if (g_shown && g_shown_mode == want) return 0;
    bd_hide("menu or browser opened");           /* d30 step 10 (d): the stems badge too */
    ro_hide("menu or browser opened");           /* d28: the readout gives the plane up */
    sp_hide("menu or browser opened");           /* v1.0.0: so does the splash */
    if (g_shown) {                               /* browser -> menu (SHIFT + BACK or INFO hold) */
        rrp_fb1_hide(); g_shown = 0;
        rrm_log("BRW_CLOSED (MODS menu opened) after %ld ms", rrm_now_ms() - g_shown_ms);
    }
    g_open = 1;                                  /* an earlier close in the queue may have cleared it */
    g_shown_mode = want;
    if (want) { rrm_log("BRW_OPEN_KEY BROWSE (Browser = MODS)"); rrm_brw_open(); }
    else {
        rrm_log("MENU_OPEN (%s)", d == 1 ? "INFO hold" : d == 2 ? "SHIFT + MENU" : "SHIFT + BACK hold");
        g_cur = 0; g_edit = 0; g_page = 0;
        snap_take(&g_s);
    }
    g_nheld = 0;
    if (fb_show() != 0) {
        g_open = 0;
        rrm_log("%s -- knob and BACK stay stock", want ? "BRW_NOT_OPENED" : "MENU_NOT_OPENED");
        if (want) { g_brw_failed = 1; rrm_log("BRW_FALLBACK BROWSE is stock until Browser is switched in the MODS menu"); }
        return 0;
    }
    g_shown = 1; g_shown_ms = rrm_now_ms();
    return 1;
}

static void bd_tick(long now)
{
    if (g_shown || g_sp_state == 1 || g_ro_shown) return;  /* menu / browser / splash / readout own the plane */
    if (now - g_bd_last < 100) return;
    g_bd_last = now;
    int want = rrm_brw_stock_stems() == 1;
    if (want && !g_bd_shown && !g_bd_failed) {
        rrp_view v = { BD_W, BD_H, BD_X, BD_Y, 255, g_bdpx, bd_draw, "stems badge", 1 };
        if (rrp_fb1_show(&v) == 0) {
            rrp_fb1_present(); g_bd_shown = 1; g_bd_since = now; g_bd_shows++;
            if (g_bd_shows <= 3) rrm_log("STEMS_BADGE on: the stock browser's cursor is on a track with a stems bank");
        } else { g_bd_failed = 1; rrm_log("STEMS_BADGE fb1 not available -- no stems badge this session"); }
    } else if (!want && g_bd_shown) bd_hide("cursor left the track, or the list closed");
}

static void *menu_thread(void *arg)
{
    (void)arg;
    rrm_thread_tag("menu", "rrm-menu");                /* CPU log */
    long last_snap = 0, last_info = 0, last_cfg = 0;
    for (;;) {
        g_beat = rrm_now_ms();
        usleep(15 * 1000);
        g_beat = rrm_now_ms();
        if (!g_shown && g_beat - last_cfg >= 500) { cfg_follow(); last_cfg = g_beat; }
        int t, d, dirty = 0;
        while (ev_pop(&t, &d)) {
            g_last_input = rrm_now_ms();
            if (t == EV_OPEN || t == EV_BOPEN) {
                if (open_view(t == EV_BOPEN, d)) dirty = 1;
                continue;
            }
            if (t == EV_SHOT && d == 1) {            /* d28: SHIFT + TAG LIST, any time */
                int rc = rrm_browse_capture(1);
                rrm_log("MENU_SHOT SHIFT + TAG LIST: screenshot (fb0 + fb1) rc=%d%s", rc, rc ? " (needs browse = on)" : "");
                continue;
            }
            if (!g_shown) continue;                  /* keys queued before a failed open */
            if (t == EV_SHOT) {                      /* d18c: SHIFT + push in the browser; it stays open */
                rrm_log("MENU_SHOT from the browser: screenshot (fb0 + fb1) rc=%d", rrm_browse_capture(1));
                continue;
            }
            if (t == EV_CLOSE) { menu_close(CLOSE_WHY[d > 0 && d < N_WHY ? d : 0]); continue; }
            if (g_shown_mode) {                      /* the MODS browser */
                if (t == EV_TURN) rrm_brw_turn(d);
                else if (t == EV_PUSH) rrm_brw_push();
                else if (t == EV_LOAD) rrm_brw_load(d - 1);
                else if (t == EV_BACK && rrm_brw_back()) { menu_close("BACK"); continue; }
                dirty = 1;
                continue;
            }
            if (t == EV_TURN) do_turn(d);
            else if (t == EV_PUSH) do_push();
            else if (t == EV_BACK) {
                if (g_edit) g_edit = 0;
                else if (g_page) g_page = 0;
                else { menu_close("BACK"); continue; }
            }
            dirty = 1;
        }
        if (g_sp_again) {                            /* d35: Info, TURN */
            g_sp_again = 0;
            if (g_sp_state != 1) { menu_close("splash again"); sp_again(rrm_now_ms()); }
        }
        sp_tick(rrm_now_ms());                       /* v1.0.0: load splash */
        ro_tick(rrm_now_ms());                       /* d28: Beat FX time readout */
        bd_tick(rrm_now_ms());                       /* d30 step 10 (d): stems badge over the stock browser */
        if (!g_shown) continue;
        long now = rrm_now_ms();
        if (!g_open) { if (!rrp_ev_pending(&g_q)) menu_close("released by the key watchdog"); continue; }
        if (g_shown_mode) {                          /* browser: no idle close; redraw on library / deck changes */
            long sb = g_sb_down;
            if (sb && now - sb >= SB_HOLD_MS) {      /* d18c: SHIFT + BACK held in the browser -> MODS menu */
                g_sb_down = 0;
                rrm_log("MENU_KEY SHIFT + BACK held %ld ms in the browser (own timer)", now - sb);
                g_mode = 0; g_last_input = now;
                if (open_view(0, 0)) { snap_take(&g_s); present(); }
                continue;
            }
            if (rrm_brw_tick()) dirty = 1;
            if (dirty) present();
            continue;
        }
        if (now - g_last_input > IDLE_MS) { menu_close("20 s without input"); continue; }
        if (now - last_snap >= 250) {                /* the bank gesture or a switch may change things */
            snap s; snap_take(&s);
            if (memcmp(&s, &g_s, sizeof s)) { g_s = s; dirty = 1; }
            last_snap = now;
        }
        if (g_page == 1 && now - last_info >= 1000) { info_update(0); last_info = now; dirty = 1; }
        if (dirty) { snap_take(&g_s); present(); }
    }
    return NULL;
}

/* the CPU log's state text: what fb1 shows, Waveform, Browser (read on the poll thread) */
static void cpu_state(char *out, size_t n)
{
    static const char *const V[2] = { "MODS menu open", "MODS browser open" };
    int on = 0, w = rrm_wave_info(&on), m = g_shown_mode;
    int left = 0, ph = rrm_screen_playhead_info(&left);
    char sc[32] = "";
    if (ph >= 0) snprintf(sc, sizeof sc, ", Playhead %s", left ? "LEFT" : "CENTRE");   /* d31 */
    snprintf(out, n, "%s, Waveform %s, Browser %s%s", g_shown && m >= 0 && m < 2 ? V[m] : "nothing of ours shown",
             w < 0 ? "not available" : on ? "3-BAND" : "STOCK", g_brw_mods ? "MODS" : "STOCK", sc);
}

static int menu_init(void)
{
    if (rrm_onkey_install() != 0) { rrm_log("MENU_REFUSED KeyManager::onKey not stock -- no menu"); return -1; }
    rrm_onkey_subscribe(menu_key);
    rrm_cpu_state_provider(cpu_state);
    g_brw_mods = g_cfg_brw = cfg_browser();
    { char f[128]; if (rrm_cfg("menu_fb", f, sizeof f) && f[0] == '/') rrp_fb1_set_device(f); }
    pthread_t th;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &at, menu_thread, NULL) != 0) { rrm_log("MENU thread failed"); return -1; }
    g_menu_up = 1;
    rrm_log("MENU ready: SHIFT + MENU, or hold SHIFT + BACK or INFO, to open; SHIFT + TAG LIST = Screenshot; Browser = %s", g_brw_mods ? "MODS" : "STOCK");
    return 0;
}

const rrm_module rrm_mod_menu = { "menu", 1, menu_init, NULL, 0 };
