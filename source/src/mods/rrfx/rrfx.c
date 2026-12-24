/* rrfx.c -- RRFX module of XDJ-RR Mods: all 8 Beat FX on the XDJ-RR (firmware 1.08).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * The stock XDJ-RR exposes 3 Beat FX on its type switch (Echo, Reverb, Flanger),
 * although the audio engine contains 8 (Reverb, Trans, Roll, Flanger, Echo,
 * Delay, Spiral, Pitch). This module makes all 8 selectable from the front panel.
 * Behaviour is identical to RRFX v1.0.0. Setting: rrfx = on (default) / off.
 *
 * SAFETY MODEL: RAM-only. The module swaps 7 function pointers in rbp's
 * in-memory vtables after checking that every one of them still holds the
 * stock value (all-or-nothing, rrm_patch_all). A power-off returns to stock.
 *
 * GESTURE: hold BEAT < and > together >= 1.2 s and release -> select mode.
 * < / > browse the 8 types (only the shown name changes). Hold both >= 1.2 s
 * again and release -> the shown type is applied exactly like the stock type
 * switch would apply one of its 3 types. 10 s idle or moving the physical type
 * switch cancels select mode; moving the switch always returns to stock types.
 *
 * Why the UI state matters: ui::MasterInnards+60 holds the switch code that
 * drives the on-screen name, the FX ON button, the arrow parameter scheme and
 * quantize. Setting only the engine leaves the UI acting on the old type, so
 * the commit writes the code whose name image matches the new type
 * (codes 0..7 = Delay Echo Spiral Reverb Trans Flanger Pitch Roll).
 *
 * Hooks (vtable slot swaps only, no code patching):
 *   MasterInnards slot 13 onEv_BeatEffectType  : physical switch moved -> stock again
 *   MasterInnards slot 14 onEv_BeatEffectEnable: FX ON engages the selected type
 *   MasterInnards slot 16 onEv_BeatFxBeat      : Pitch uses its own -50..+100 % steps
 *   Mixer asEventCode (core key hook)          : BEAT < / > gesture
 *   Mixer updateMasterStatus / getMasterStat / thunk: show the browsed name
 *
 * Pitch: the engine's real range is -50..+100 %; the arrows step through
 * -50,-25,-10,+10,+25,+50,+75,+100 and the engine keeps each type's last value.
 *
 * Backup selection: RRMODS_DIR/rrfx_req (written by autoexec.sh from the
 * rrfx_select setting) is executed on the JUCE message thread.
 */
#include "../../core/rrm.h"
#include "../rrfx/rrfx.h"
#define logmsg rrm_log
#define now_ms rrm_now_ms
#define dj rrm_dj
#define is_msg_thread rrm_is_msg_thread

/* ---- fixed rbp 1.08 addresses (binary is not PIE; SHA1 5501b312...) ---- */


#define MX_STAT_OFF        184          /* Mixer+184 = tMasterStat             */
#define ST_CODE            10           /* tMasterStat byte: +60 code (name)   */

#define HOLD_MS            1200
#define CHORD_UNDO_MS      600
#define SELECT_TIMEOUT_MS  10000

#define KEY_BEAT_LEFT      0x4491
#define KEY_BEAT_RIGHT     0x4492

/* MasterInnards fields */
#define OFF_CODE   60   /* int: raw switch code -> drives name/arrows/quantize */
#define OFF_FXON   68   /* u8 : Beat FX on                                     */
#define OFF_Q70    70   /* u8 : cleared when quantize turns on                 */
#define OFF_220    220  /* int: set to 12 by the stock type handler            */
#define OFF_LEVEL  228  /* float: last LEVEL/DEPTH knob value                  */
#define OFF_MODE   236  /* int: 0 => quantize forced off                       */

typedef void  (*fn_setint)(void *, int);
typedef int   (*fn_getint)(void *);
typedef void  (*fn_setlevel)(void *, uint32_t);       /* softfp: float bits in r1 */
typedef int   (*fn_mi_int)(void *, int);              /* bool onEv_X(this, int)   */
typedef int   (*fn_upd)(void *, int);
typedef void *(*fn_getstat)(void *);

static const char *NAMES[9] = { "Off", "Reverb", "Trans", "Roll", "Flanger",
                                "Echo", "Delay", "Spiral", "Pitch" };
/* MasterInnards+60 code that makes the GUI draw each type's name
 * (code -> name image: Delay0 Echo1 Spiral2 Reverb3 Trans4 Flanger5 Pitch6 Roll7).
 * (GUI object names say PHASER for code 2, but the image drawn is SPIRAL --
 * confirmed on hardware.) */
static const int DISPCODE[9] = { -1, 3, 4, 7, 5, 1, 0, 2, 6 };

static volatile int g_override;          /* 0 = stock behaviour, else 1..8   */
static volatile int g_stock_type;        /* switch's type when an override began */
static volatile int g_off;               /* switched off from the MODS menu   */
static int g_installed;

/* gesture state (written on the key thread; read by the display overlay) */
static volatile int  g_down[2];          /* 0 = BEAT <, 1 = BEAT >            */
static volatile long g_chord_ms;         /* 0 = no chord; else time both down */
static volatile int  g_mode;             /* 0 normal, 1 select                */
static volatile int  g_cand;             /* candidate type 1..8 in select mode */
static volatile long g_activity_ms;
static volatile long g_lastbeat_ms;      /* last stock arrow step (for undo)  */
static volatile int  g_lastbeat_dir, g_lastbeat_r;
static volatile int  g_lastbeat_pitch, g_lastbeat_prevpct; /* Pitch undo restores exact value */
static volatile int  g_lastcand_dir;     /* last select-mode step (for undo)  */
static volatile long g_lastcand_ms;



static int current_type(void *mi);

static void *find_mi(void)
{
    void *mgr = *(void **)(uintptr_t)(A_UIOBJMGR_HOLDER + 0x110);
    if (!mgr) return NULL;
    void *mixer = *(void **)((char *)mgr + 0xe4);
    if (!mixer) return NULL;
    void *mi = *(void **)((char *)mixer + 0xa0);
    if (!mi || *(uint32_t *)mi != MSI_VPTR) return NULL;
    return mi;
}

static void resend_level(void *mi)
{
    void *d = dj();
    if (d) CALL(fn_setlevel, A_DJ_SETLEVEL)(d, U32(mi, OFF_LEVEL));
}

/* Stock ui::MasterInnards::onEv_BeatEffectType (0x2bfa34), generalised:
 * same writes, same engine calls, same order -- plus re-sending the cached
 * knob value so the engine level matches the physical LEVEL/DEPTH position. */
static int apply_select(void *mi, int t)
{
    void *d = dj();
    if (!d) return -1;
    if (!g_override) g_stock_type = current_type(mi);   /* where "off" returns to */
    int fxon = U8(mi, OFF_FXON);
    I32(mi, OFF_220) = 12;
    if (fxon) CALL(fn_setint, A_DJ_SETTYPE)(d, t);
    else      CALL(fn_setint, A_DJ_SWITCHMAXMIN)(d, t);
    I32(mi, OFF_CODE) = DISPCODE[t];
    int q;
    if (I32(mi, OFF_MODE) == 0 || t == 1 /* Reverb: stock forces off */) q = 0;
    else q = CALL(fn_getint, A_DJ_QVALID)(dj()) ? 1 : 0;
    CALL(fn_setint, A_DJ_SETQ)(dj(), q);
    if (q) U8(mi, OFF_Q70) = 0;
    resend_level(mi);
    g_override = t;
    logmsg("SELECT_APPLIED type=%d(%s) fxon=%d code60=%d quantize=%d engine_type=%d",
           t, NAMES[t], fxon, DISPCODE[t], q,
           CALL(fn_getint, A_DJ_GETTYPE)(dj()));
    return 0;
}

static void *msg_select(void *arg)            /* runs on the JUCE message thread */
{
    int t = (int)(intptr_t)arg;
    void *mi = find_mi();
    logmsg("MSG_THREAD_CALLBACK t=%d is_msg_thread=%d mi=%p", t, is_msg_thread(), mi);
    if (!mi) { logmsg("SELECT_REFUSED MI_NOT_FOUND"); return NULL; }
    if (t == 0) {
        /* Not cleared here on purpose: +60 may hold a code the stock FX ON
         * table cannot map. Moving the physical switch restores stock state
         * correctly (h_type clears the override after the stock handler). */
        logmsg("STOCK_REQUEST_IGNORED -- move the physical BEAT FX switch to return to stock");
        return NULL;
    }
    apply_select(mi, t);
    return NULL;
}

/* ------------------------------- hooks ---------------------------------- */
static int h_type(void *mi, int sw)
{
    int r = CALL(fn_mi_int, MSI_ORIG_TYPE)(mi, sw);
    logmsg("HOOK onEv_BeatEffectType sw=%d -> r=%d code60=%d (override %d cleared)",
           sw, r, I32(mi, OFF_CODE), g_override);
    g_override = 0;                          /* physical switch wins again */
    if (g_mode) { g_mode = 0; logmsg("SELECT_MODE_CANCELLED physical switch"); }
    g_down[0] = g_down[1] = 0; g_chord_ms = 0;   /* also a hold of both arrows that has begun: its release is no gesture */
    return r;
}

static int h_enable(void *mi, int sw)
{
    int fxon = U8(mi, OFF_FXON);
    int t = g_override;
    int turning_on = ((sw == 1) || (sw == 2)) && fxon == 0;
    if (t && turning_on) {
        void *d = dj();
        if (d) {
            CALL(fn_setint, A_DJ_SETTYPE)(d, t);
            U8(mi, OFF_FXON) = 1;
            resend_level(mi);
            logmsg("HOOK onEv_BeatEffectEnable sw=%d ON with override %d(%s)", sw, t, NAMES[t]);
            return 1;
        }
    }
    int r = CALL(fn_mi_int, MSI_ORIG_ENABLE)(mi, sw);
    logmsg("HOOK onEv_BeatEffectEnable sw=%d fxon_before=%d -> stock r=%d", sw, fxon, r);
    return r;
}

/* Pitch: the engine's own range is -50..+100 %. Step through this ladder.
 * Values between steps snap to the next step in the arrow direction; at either
 * end nothing changes and 0 is returned, like the stock handler at a limit. */
static const int PITCH_LADDER[] = { -50, -25, -10, 10, 25, 50, 75, 100 };
#define PITCH_N ((int)(sizeof PITCH_LADDER / sizeof *PITCH_LADDER))

static int pitch_next(int cur, int dir)
{
    if (dir > 0) { for (int i = 0; i < PITCH_N; i++) if (PITCH_LADDER[i] > cur) return PITCH_LADDER[i]; }
    else         { for (int i = PITCH_N - 1; i >= 0; i--) if (PITCH_LADDER[i] < cur) return PITCH_LADDER[i]; }
    return cur;                                   /* at the end: no change */
}

static int pitch_step(int dir, int *prev)
{
    void *d = dj();
    if (!d) return 0;
    int cur = CALL(fn_getint, A_DJ_GETPCT)(d);
    int nv = pitch_next(cur, dir);
    *prev = cur;
    if (nv == cur) return 0;
    CALL(fn_setint, A_DJ_SETPCT)(dj(), nv);
    logmsg("PITCH_STEP dir=%d %d%% -> %d%%", dir, cur, nv);
    return 1;
}

static int h_beat(void *mi, int dir)
{
    int t = g_override, r, prev = 0;
    if (t == 8) r = pitch_step(dir, &prev);
    else        r = CALL(fn_mi_int, MSI_ORIG_BEAT)(mi, dir);
    g_lastbeat_ms = now_ms(); g_lastbeat_dir = dir; g_lastbeat_r = r;
    g_lastbeat_pitch = (t == 8); g_lastbeat_prevpct = prev;
    logmsg("HOOK onEv_BeatFxBeat dir=%d override=%d code60=%d -> r=%d", dir, t, I32(mi, OFF_CODE), r);
    return r;
}

/* Effective type right now: override, else the stock switch code. */
static int current_type(void *mi)
{
    if (g_override) return g_override;
    switch (I32(mi, OFF_CODE)) { case 1: return 5; case 3: return 1; case 5: return 4; }
    return 1;
}

static int step_type(int t, int dir) { t += dir; if (t < 1) t = 8; if (t > 8) t = 1; return t; }

/* BEAT key gesture state machine. Runs on rbp's key/UI thread, the same thread as the stock switch handler. Returning 0 swallows the
 * event exactly like stock code does for key releases. */
static int gesture(void *mixer, int k, int pressed, int r)
{
    long now = now_ms();
    int other = k ^ 1;
    void *mi = *(void **)((char *)mixer + 0xa0);
    if (!mi || *(uint32_t *)mi != MSI_VPTR) return r;

    if (g_mode && now - g_activity_ms > SELECT_TIMEOUT_MS) {
        g_mode = 0;
        logmsg("SELECT_MODE_TIMEOUT -- nothing changed");
    }
    if (pressed) {
        g_down[k] = 1;
        if (g_down[other]) {                         /* chord starts now */
            g_chord_ms = now;
            if (g_mode) {
                if (now - g_lastcand_ms < CHORD_UNDO_MS && g_lastcand_dir) {
                    g_cand = step_type(g_cand, -g_lastcand_dir);   /* undo 1st key's step */
                    g_lastcand_dir = 0;
                }
            } else if (now - g_lastbeat_ms < CHORD_UNDO_MS && g_lastbeat_r) {
                if (g_lastbeat_pitch) {               /* Pitch: restore the exact value */
                    void *d = dj();
                    if (d) CALL(fn_setint, A_DJ_SETPCT)(d, g_lastbeat_prevpct);
                    logmsg("PITCH_UNDO -> %d%%", g_lastbeat_prevpct);
                } else {
                    h_beat(mi, -g_lastbeat_dir);      /* undo 1st key's param step */
                }
                g_lastbeat_r = 0;
            }
            g_activity_ms = now;
            logmsg("GESTURE chord_start mode=%d", g_mode);
            return 0;                                /* swallow 2nd press */
        }
        if (g_mode) {                                /* browse */
            int d = k ? 1 : -1;
            g_cand = step_type(g_cand, d);
            g_lastcand_dir = d; g_lastcand_ms = now; g_activity_ms = now;
            logmsg("SELECT_MODE browse -> %d(%s)", g_cand, NAMES[g_cand]);
            return 0;
        }
        return r;                                    /* normal stock step */
    }
    /* release */
    int was_chord = g_chord_ms != 0;
    long held = was_chord ? now - g_chord_ms : 0;
    g_down[k] = 0;
    if (was_chord) {
        g_chord_ms = 0;                              /* chord ends at first release */
        g_activity_ms = now;
        if (held >= HOLD_MS) {
            if (!g_mode) {
                g_cand = current_type(mi);
                g_mode = 1; g_lastcand_dir = 0;
                logmsg("SELECT_MODE_ENTER held=%ldms start=%d(%s)", held, g_cand, NAMES[g_cand]);
            } else {
                g_mode = 0;
                logmsg("SELECT_MODE_COMMIT held=%ldms -> %d(%s)", held, g_cand, NAMES[g_cand]);
                apply_select(mi, g_cand);
            }
        } else {
            logmsg("GESTURE chord_too_short held=%ldms (need %d)", held, HOLD_MS);
        }
    }
    return g_mode ? 0 : r;
}


/* ---- display-only overlay: never touches MasterInnards+60 (getStat reads it) ---- */
static volatile unsigned g_refresh_calls;
static void *g_mixer;                      /* learned from the hooks */

static void overlay(void *mixer)
{
    g_refresh_calls++;
    g_mixer = mixer;
    long now = now_ms();
    uint8_t *st = (uint8_t *)mixer + MX_STAT_OFF;
    if (g_mode) {
        if (now - g_activity_ms > SELECT_TIMEOUT_MS) {
            g_mode = 0;                               /* display-only state: safe from any thread */
            return;
        }
        st[ST_CODE] = (uint8_t)DISPCODE[g_cand];     /* name only */
    }
}

static int h_updmaster(void *mixer, int b)
{
    int r = CALL(fn_upd, MX_ORIG_UPDMASTER)(mixer, b);
    overlay(mixer);
    return r;
}

static void *h_getmaster(void *mixer)
{
    void *p = CALL(fn_getstat, MX_ORIG_GETMASTER)(mixer);
    overlay(mixer);
    return p;
}

static void *h_getmthunk(void *iface)
{
    void *p = CALL(fn_getstat, MX_ORIG_GETMTHUNK)(iface);
    overlay((char *)iface - 116);
    return p;
}

/* Display stat buffer the screen reads: StatWatcher+28 (refreshed from
 * Mixer::getMasterStat via the IMixStatServer thunk). Fallback: Mixer+184. */
static uint8_t *stat_buf(void)
{
    void *mgr = *(void **)(uintptr_t)(A_UIOBJMGR_HOLDER + 0x110);
    if (mgr) {
        void *sw = *(void **)((char *)mgr + 0x38);
        if (sw) { uint8_t *p = *(uint8_t **)((char *)sw + 28); if (p) return p; }
        void *mixer = *(void **)((char *)mgr + 0xe4);
        if (mixer) return (uint8_t *)mixer + MX_STAT_OFF;
    }
    return NULL;
}

/* 125 ms display timer: shows the browsed name, ends select mode on timeout,
 * restores the real name the moment select mode ends. */
static void *display_thread(void *arg)
{
    (void)arg;
    rrm_thread_tag("fxdisp", "rrm-fxdisp");                /* CPU log */
    int was_active = 0;
    unsigned last_calls = g_refresh_calls; long last_rate_ms = now_ms();
    for (;;) {
        usleep(125 * 1000);
        long now = now_ms();
        if (now - last_rate_ms >= 5000) {          /* diagnostics: refresh-hook rate */
            unsigned c = g_refresh_calls;
            if (g_mode || g_chord_ms)
                logmsg("DIAG stat refresh hooks: %u calls in %ld ms", c - last_calls, now - last_rate_ms);
            last_calls = c; last_rate_ms = now;
        }
        if (g_mode && now - g_activity_ms > SELECT_TIMEOUT_MS) {
            g_mode = 0;
            logmsg("SELECT_MODE_TIMEOUT -- nothing changed");
        }
        int active = g_mode;
        uint8_t *st = stat_buf();
        void *mi = find_mi();
        if (!st || !mi) continue;
        if (active) {
            st[ST_CODE] = (uint8_t)DISPCODE[g_cand];          /* name only */
            if (!was_active) logmsg("DIAG select display on stat=%p", st);
        } else if (was_active) {                    /* restore the real values at once */
            st[ST_CODE] = (uint8_t)I32(mi, OFF_CODE);         /* real name back */
            logmsg("DIAG select display off, name restored");
        }
        was_active = active;
    }
    return NULL;
}


static int parse_req(const char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    if (*s >= '0' && *s <= '8' && (s[1] == 0 || s[1] == '\n' || s[1] == '\r' || s[1] == ' ')) return *s - '0';
    for (int i = 0; i < 9; i++) if (strncasecmp(s, NAMES[i], strlen(NAMES[i])) == 0) return i;
    if (strncasecmp(s, "stock", 5) == 0) return 0;
    return -1;
}

/* The 7 slots, checked together (all-or-nothing). [3] is the core key hook. */
static rrm_patch rrfx_patches[] = {
    { MSI_SLOT_TYPE,      MSI_ORIG_TYPE,      (void *)h_type,      "MasterInnards::onEv_BeatEffectType" },
    { MSI_SLOT_ENABLE,    MSI_ORIG_ENABLE,    (void *)h_enable,    "MasterInnards::onEv_BeatEffectEnable" },
    { MSI_SLOT_BEAT,      MSI_ORIG_BEAT,      (void *)h_beat,      "MasterInnards::onEv_BeatFxBeat" },
    { 0, 0, NULL, NULL },
    { MX_SLOT_UPDMASTER, MX_ORIG_UPDMASTER, (void *)h_updmaster, "Mixer::updateMasterStatus" },
    { MX_SLOT_GETMASTER, MX_ORIG_GETMASTER, (void *)h_getmaster, "Mixer::getMasterStat" },
    { MX_SLOT_GETMTHUNK, MX_ORIG_GETMTHUNK, (void *)h_getmthunk, "Mixer::getMasterStat thunk" },
};

/* Module poll (every 250 ms): the backup selection request. */
static void rrfx_poll(void)
{
    int fd = open(RRM_DIR "/rrfx_req", O_RDONLY);
    if (fd < 0) return;
    char buf[64] = {0};
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    unlink(RRM_DIR "/rrfx_req");
    if (n <= 0) return;
    int t = parse_req(buf);
    logmsg("REQUEST '%s' -> %d", strtok(buf, "\r\n"), t);
    if (t < 0) { logmsg("REQUEST_REFUSED unparseable"); return; }
    void *mm = *(void **)(uintptr_t)A_MM_INSTANCE;
    if (!mm) { logmsg("REQUEST_REFUSED no MessageManager"); return; }
    CALL(fn_callonmsg, A_MM_CALLONMSG)(mm, msg_select, (void *)(intptr_t)t);
    logmsg("REQUEST_DONE %d", t);
}

/* BEAT < / > keys: the gesture. Other keys pass on to later modules. */
static int rrfx_key(void *mixer, unsigned id, const uint8_t *b, int r, int *handled)
{
    if (id != KEY_BEAT_LEFT && id != KEY_BEAT_RIGHT) return r;
    if (g_off) { g_down[0] = g_down[1] = 0; g_chord_ms = 0; return r; }   /* stock arrows */
    int pressed = (b[11] & 0x0f) == 0;
    int out = gesture(mixer, id == KEY_BEAT_RIGHT, pressed, r);
    logmsg("KEY %s b11=%02x v32=%d -> ev=0x%x out=0x%x mode=%d",
           id == KEY_BEAT_LEFT ? "BEAT_LEFT " : "BEAT_RIGHT", b[11],
           *(const int32_t *)(b + 32), r, out, g_mode);
    *handled = 1;
    return out;
}

static int rrfx_init(void)
{
    void *mi = find_mi();
    logmsg("MasterInnards=%p code60=%d fxon=%d", mi, mi ? I32(mi, OFF_CODE) : -1, mi ? U8(mi, OFF_FXON) : -1);
    if (!mi) { logmsg("INSTALL_REFUSED MI_NOT_FOUND -- no hooks installed"); return -1; }
    rrfx_patches[3] = rrm_key_patch();
    int rc = rrm_patch_all(rrfx_patches, (int)(sizeof rrfx_patches / sizeof *rrfx_patches));
    if (rc != 0) { logmsg("INSTALL_REFUSED %s", rc == -1 ? "vtable contents unexpected -- no hooks installed" : "some hooks stay, they only call stock"); return -1; }
    rrm_key_subscribe(rrfx_key);                  /* only now: another module may install the key hook after a refusal here */
    logmsg("INSTALL_OK");
    pthread_t th;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_create(&th, &at, display_thread, NULL);
    g_installed = 1;
    return 0;
}

/* Beat FX ON/OFF as the panel shows it (MasterInnards +68); any thread.
 * -1 = not found. Used by fxeq: the effect objects run all the time. */
int rrm_beatfx_on(void)
{
    void *mi = find_mi();
    return mi ? U8(mi, OFF_FXON) != 0 : -1;
}

/* ---------------------------- MODS menu controls ---------------------------- */
const char *rrm_rrfx_name(int t) { return t >= 1 && t <= 8 ? NAMES[t] : "?"; }

int rrm_rrfx_info(int *type, int *on)
{
    if (!g_installed) return -1;
    void *mi = find_mi();
    *type = mi ? current_type(mi) : 0;
    *on = !g_off;
    return 0;
}

static void *msg_restore(void *arg)            /* message thread: back to the switch's type */
{
    (void)arg;
    void *mi = find_mi();
    if (!mi || !g_override) return NULL;
    int t = g_stock_type >= 1 && g_stock_type <= 8 ? g_stock_type : 1;
    apply_select(mi, t);                       /* the stock type's own code and engine type */
    g_override = 0;                            /* stock handlers act on it again */
    logmsg("RRFX_OFF_RESTORED type=%d(%s) code60=%d", t, NAMES[t], I32(mi, OFF_CODE));
    return NULL;
}

static int on_msg(fn_msgcb fn, int arg)
{
    void *mm = *(void **)(uintptr_t)A_MM_INSTANCE;
    if (!mm) { logmsg("MENU_REQUEST_REFUSED no MessageManager"); return -1; }
    CALL(fn_callonmsg, A_MM_CALLONMSG)(mm, fn, (void *)(intptr_t)arg);
    return 0;
}

int rrm_rrfx_set_type(int t)
{
    if (!g_installed || g_off || t < 1 || t > 8) return -1;
    g_mode = 0;
    logmsg("MENU_RRFX_TYPE %d(%s)", t, NAMES[t]);
    return on_msg(msg_select, t);
}

int rrm_rrfx_set_on(int on)
{
    if (!g_installed) return -1;
    if ((!on) == g_off) return 0;
    if (on) { g_off = 0; logmsg("MENU_RRFX ON (8-type gesture active)"); return 0; }
    g_off = 1; g_mode = 0;
    logmsg("MENU_RRFX OFF override=%d stock_type=%d", g_override, g_stock_type);
    return g_override ? on_msg(msg_restore, 0) : 0;
}

const rrm_module rrm_mod_rrfx = { "rrfx", 1, rrfx_init, rrfx_poll, 0 };
