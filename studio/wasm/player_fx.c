/* player_fx.c -- RRMODS Studio: the simulated player's mixer section: Beat FX
 * (ui::MasterInnards and the engine's Beat FX calls), Sound Color FX (the
 * mixer channels) and the mic switch. RRMODS' own modules hook the handlers
 * here through the stock vtable slots, as on the unit.
 *
 * Stock behaviour follows the Operating Instructions (p.23-27) and the
 * modules' notes on rbp. ESTIMATES, because nobody has read them on a unit:
 * the time range of each effect in ms, the percent steps of Reverb, the beat
 * range of the five effects the panel never selects, and that each effect
 * keeps its own last beat. Studio labels them as estimates.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
#include "player.h"
#include "../../source/src/platform/input.h"

#define AT(object, offset) ((object)[(offset) / 4])
#define ADDR(object) ((uint32_t)(uintptr_t)(object))
/* MasterInnards and Mixer fields (rrfx.c names them) */
#define MI_FXON 68
#define MI_LEVEL 228
#define MI_QMODE 236
#define MX_STAT 184
#define ST_CODE 10

/* Beat FX by engine type 1..8 (rrfx.c NAMES): UI code, beat button range, ms
 * range, percent types. Buttons 0..11 = 1/16 1/8 1/4 1/2 3/4 1 2 4 8 16 32 64.
 * Echo and Flanger beats, and Reverb's 1-100 %: manual p.24-25. */
typedef struct { int code, first, last, low, high, percent; } effect;
static const effect FX[9] = {
    { 0, 0, 0, 0, 0, 0 },
    { 3, 0, 0, 1, 100, 1 },           /* Reverb */
    { 4, 0, 9, 10, 16000, 0 },        /* Trans */
    { 7, 0, 9, 10, 4000, 0 },         /* Roll */
    { 5, 0, 11, 10, 32000, 0 },       /* Flanger */
    { 1, 0, 9, 1, 4000, 0 },          /* Echo */
    { 0, 0, 9, 1, 4000, 0 },          /* Delay */
    { 2, 0, 9, 10, 4000, 0 },         /* Spiral */
    { 6, 0, 0, -50, 100, 1 },         /* Pitch: the range is rrfx.c's */
};
static const int BEATS_X16[12] = { 1, 2, 4, 8, 12, 16, 32, 64, 128, 256, 512, 1024 };
#define BEAT_1 5

static struct {
    int type, button[9], percent[9];  /* per type */
    int ms, free;                     /* free: a time between the beat buttons */
    int quantize, select, asked;      /* channel: what runs, and what was asked (taken at the next pass) */
    int bpm_x100, tapped;             /* tapped: the TAP tempo, 0 = AUTO */
    long taps[4]; int ntaps;
} S;

static int fx_bpm(void)
{
    int d = S.select == 0 || S.select == 1 ? S.select : sim_master;
    int bpm = S.tapped ? S.tapped : sim_decks[d].bpm_x100;
    return bpm ? bpm : 12000;
}
static int button_ms(int button) { return (int)((double)BEATS_X16[button] / 16.0 * 6000000.0 / S.bpm_x100 + 0.5); }
static int clamp(int v, int low, int high) { return v < low ? low : v > high ? high : v; }
static void on_the_beat(void)
{
    const effect *e = &FX[S.type];
    S.free = 0;
    if (!e->percent) S.ms = clamp(button_ms(S.button[S.type]), e->low, e->high);
}

/* ------------------------------ engine calls -------------------------------- */
static void f_set_type(void *dj, int type) { (void)dj; if (type >= 1 && type <= 8) { S.type = type; on_the_beat(); } }
static int f_type(void *dj) { (void)dj; return S.type; }
static int f_quantize_valid(void *dj) { (void)dj; return 1; }
static void v_set_quantize(void *dj, int on) { (void)dj; S.quantize = !!on; }
static int f_set_quantize(void *dj, int on) { v_set_quantize(dj, on); return 0; }
static int f_quantize(void *dj) { (void)dj; return S.quantize; }
static void f_set_level(void *dj, uint32_t bits) { (void)dj; (void)bits; }
static int f_percent(void *dj) { (void)dj; return S.percent[S.type]; }
static void v_set_percent(void *dj, int v) { (void)dj; S.percent[S.type] = clamp(v, FX[S.type].low, FX[S.type].high); }
static int f_set_percent(void *dj, int v) { v_set_percent(dj, v); return 0; }
static int f_time(void *dj) { (void)dj; return S.ms; }
static int f_set_time(void *dj, int ms) { (void)dj; S.ms = ms; S.free = 1; return 0; }
static int f_low(void *dj) { (void)dj; return FX[S.type].low; }
static int f_high(void *dj) { (void)dj; return FX[S.type].high; }
static int f_button(void *dj) { (void)dj; return S.button[S.type]; }
static int f_set_button(void *dj, int button, int apply_time) { (void)dj; S.button[S.type] = button; if (apply_time) on_the_beat(); return 0; }
/* MasterInnards::checkBeatGrayOut(ms, step): the nearest beat button. */
static int f_nearest(void *mi, long ms, long step)
{
    (void)mi; (void)step;
    int best = FX[S.type].first;
    for (int b = best; b <= FX[S.type].last; b++) if (labs(button_ms(b) - ms) < labs(button_ms(best) - ms)) best = b;
    return best;
}
static void f_set_select(void *dj, int select) { (void)dj; S.asked = select; }
static int f_select(void *dj) { (void)dj; return S.select; }

/* ------------------------- stock MasterInnards handlers --------------------- */
static int type_of_code(int code) { for (int t = 1; t <= 8; t++) if (FX[t].code == code) return t; return 1; }
/* The switch sends the code of Echo, Reverb or Flanger (rrfx.c current_type). */
static int f_on_type(void *mi, int code)
{
    I32(mi, MI_BTN_HOLD) = MI_BTN_FREE;
    f_set_type(sim_dj, type_of_code(code));
    I32(mi, MI_CODE) = code;
    S.quantize = S.type != 1;                     /* Reverb: no quantize (manual p.25, p.27) */
    return 1;
}
static int f_on_enable(void *mi, int sw) { (void)sw; U8(mi, MI_FXON) ^= 1; return 1; }
static int f_on_beat(void *mi, int dir)
{
    (void)mi;
    const effect *e = &FX[S.type];
    if (e->percent) {                             /* Reverb's percent: steps of 10, an estimate */
        int was = S.percent[S.type];
        v_set_percent(sim_dj, dir > 0 ? was / 10 * 10 + 10 : (was + 9) / 10 * 10 - 10);
        return S.percent[S.type] != was;
    }
    int was = S.button[S.type], now = clamp(was + (dir > 0 ? 1 : -1), e->first, e->last), between = S.free;
    S.button[S.type] = now;
    on_the_beat();
    return now != was || between;
}
static int f_on_channel(void *mi, int sw)         /* accepts 0, 1, 5 only (rr108.h) */
{
    if (sw != 0 && sw != 1 && sw != 5) return 0;
    AT((uint32_t *)mi, MSI_BFXCH) = (uint32_t)sw;
    S.asked = sw;
    return 1;
}
static int g_att;                                 /* AUX gain: 0 = the switch's OFF (param.c) */
static float g_aux = 0.5f;
static int f_on_aux_switch(void *mi, int sw) { (void)mi; g_att = sw; return 1; }
static int f_on_aux_level(void *mi, float v) { (void)mi; g_aux = v; return 1; }
static int f_att(void *dj) { (void)dj; return g_att; }
static float f_trim(void *dj, int ch) { (void)dj; (void)ch; return g_aux; }
static void f_set_color_parameter(void *dj, int ch, float v) { (void)dj; (void)ch; (void)v; }
/* MicInnards: switch 0 off, 1 on, 2 talk over; EQ knobs as float bits. */
static int g_mic_switch;
static float g_mic_eq[3] = { 0.5f, 0.5f, 0.5f };
static int f_mic_enable(void *mi, uint32_t mode) { (void)mi; g_mic_switch = (int)mode; return 1; }
static int f_mic_high(void *mi, uint32_t bits) { (void)mi; memcpy(&g_mic_eq[0], &bits, 4); return 1; }
static int f_mic_low(void *mi, uint32_t bits) { (void)mi; memcpy(&g_mic_eq[2], &bits, 4); return 1; }
static int f_mic_valid(void *dj, int ch) { (void)dj; return ch == 2 ? g_mic_switch : 1; }
static uint32_t f_mic_eq(void *dj, int ch, int band)
{
    (void)dj;
    float v = ch == 2 && band >= 0 && band < 3 ? g_mic_eq[band] : 0.5f;
    uint32_t bits;
    memcpy(&bits, &v, 4);
    return bits;
}

/* ------------------------------- ui::Mixer ---------------------------------- */
static int f_event_code(void *mixer, const void *key, int *x) { (void)mixer; (void)x; return (((const uint8_t *)key)[11] & 15) == 0; }
static void *f_master_stat(void *mixer)
{
    uint8_t *stat = (uint8_t *)mixer + MX_STAT;
    stat[ST_CODE] = (uint8_t)I32(sim_mi, MI_CODE);
    return stat;
}
static int f_update_master(void *mixer, int b) { (void)b; f_master_stat(mixer); return 1; }
static void *f_master_thunk(void *iface) { return f_master_stat((char *)iface - 116); }

/* ------------------------------ Sound Color FX ------------------------------- */
/* Two deck channels with the five stock effect objects (colorfx.c: layout). */
#define CH_SLOTS 44
#define CH_ACTIVE 40
#define CH_RUNS 64
#define CH_NEXT 68
static uint32_t g_channel[2][64], g_color_fx[2][5][16], g_iso[2][28], g_mixer_engine[2], g_channels[2];
static void color_channels(void)
{
    static const uint32_t VPTR[5] = { CFX_VPTR_OFF, CFX_VPTR_FILTER, CFX_VPTR_NOISE, CFX_VPTR_DUBECHO, CFX_VPTR_PITCH };
    const float centre = 0.5f, rate_inverse = 1.0f / 44100.0f;
    g_mixer_engine[0] = ADDR(g_channels); g_mixer_engine[1] = ADDR(g_channels + 2);
    POKE(A_ME_SINGLETON, ADDR(g_mixer_engine));
    POKE(A_TRIM_CURVE + 127 * 4, TRIM_CURVE_G127); POKE(A_TRIM_CURVE + 255 * 4, TRIM_CURVE_G255);
    for (int c = 0; c < 2; c++) {
        uint32_t *ch = g_channel[c];
        g_channels[c] = ADDR(ch);
        ch[0] = MIXCH_VPTR; AT(ch, 20) = (uint32_t)c;
        memcpy(&AT(ch, IC_TRIM), &centre, 4);
        for (int t = 0; t < 5; t++) {
            uint32_t *o = g_color_fx[c][t];
            o[0] = VPTR[t]; o[1] = 44100; memcpy(&o[2], &rate_inverse, 4); o[3] = 256;
            memcpy(&o[4], &centre, 4); memcpy(&o[5], &centre, 4);
            AT(ch, CH_SLOTS + 4 * t) = ADDR(o);
        }
        AT(g_color_fx[c][2], CFX_NOISE_TRIMPTR) = ADDR(ch) + IC_TRIM;
        AT(ch, CH_ACTIVE) = AT(ch, CH_SLOTS);
        g_iso[c][0] = ISO_VPTR; AT(g_iso[c], ISO_GAINTAB) = ISO_TAB_STOCK;
        for (int b = 0; b < 3; b++) memcpy(&AT(g_iso[c], ISO_VOL + 4 * b), &centre, 4);
        AT(ch, IC_ISO) = AT(ch, IC_EQ_ACTIVE) = ADDR(g_iso[c]);
    }
}
static void f_isolator(void *iso, int band, float v) { (void)iso; (void)band; (void)v; }
/* A press selects that effect for both channels, or turns it off again. */
static void color_press(int type)
{
    int next = (int)AT(g_channel[0], CH_NEXT) == type ? 0 : type;
    for (int c = 0; c < 2; c++) AT(g_channel[c], CH_NEXT) = (uint32_t)next;
}
void sim_mixer_leds(int active);
static void f_mixer_led(void *mixer, void *ls) { (void)mixer; (void)ls; sim_mixer_leds((int)AT(g_channel[0], CH_NEXT)); }

const sim_entry SIM_FX_CODE[] = {
    SIM_FN(A_DJ_SETTYPE, f_set_type), SIM_FN(A_DJ_SWITCHMAXMIN, f_set_type), SIM_FN(A_DJ_GETTYPE, f_type), SIM_FN(A_DJ_QVALID, f_quantize_valid),
    SIM_FN2(A_DJ_SETQ, f_set_quantize, v_set_quantize), SIM_FN(A_DJ_ISBFXQ, f_quantize), SIM_FN(A_DJ_SETLEVEL, f_set_level),
    SIM_FN(A_DJ_GETPCT, f_percent), SIM_FN2(A_DJ_SETPCT, f_set_percent, v_set_percent), SIM_FN(A_DJ_GETBFXMINP, f_low), SIM_FN(A_DJ_GETBFXMAXP, f_high),
    SIM_FN(A_DJ_GETBFXTIME, f_time), SIM_FN(A_DJ_SETBFXTIME, f_set_time), SIM_FN(A_DJ_GETBFXMINT, f_low), SIM_FN(A_DJ_GETBFXMAXT, f_high),
    SIM_FN(A_DJ_GETBFXBTN, f_button), SIM_FN(A_DJ_SETBFXBTN, f_set_button), SIM_FN(MI_GRAYOUT2, f_nearest),
    SIM_FN(A_DJ_SETBFXSEL, f_set_select), SIM_FN(A_DJ_GETBFXSEL, f_select),
    SIM_FN(A_DJ_GETAUXATT, f_att), SIM_FN(A_DJ_GETDTRIM, f_trim), SIM_FN(A_DJ_SETCFXPARAM, f_set_color_parameter),
    SIM_FN(DJIF_GETVALID, f_mic_valid), SIM_FN(DJIF_GETEQ, f_mic_eq),
    SIM_FN(MSI_ORIG_TYPE, f_on_type), SIM_FN(MSI_ORIG_ENABLE, f_on_enable), SIM_FN(MSI_ORIG_BEAT, f_on_beat), SIM_FN(MSI_ORIG_BFXCH, f_on_channel),
    SIM_FN(MSI_ORIG_AUXSW, f_on_aux_switch), SIM_FN(MSI_ORIG_AUXLVL, f_on_aux_level),
    SIM_FN(MIC_ORIG_ENABLE, f_mic_enable), SIM_FN(MIC_ORIG_EQHI, f_mic_high), SIM_FN(MIC_ORIG_EQLOW, f_mic_low),
    SIM_FN(MX_ORIG_AEC, f_event_code), SIM_FN(MX_ORIG_LED, f_mixer_led), SIM_FN(MX_ORIG_UPDMASTER, f_update_master),
    SIM_FN(MX_ORIG_GETMASTER, f_master_stat), SIM_FN(MX_ORIG_GETMTHUNK, f_master_thunk), SIM_FN(ISO_FN_VOLCONV, f_isolator),
    { 0, NULL, NULL },
};

/* Power-on: ECHO, MASTER, beat 1, FX off, quantize on, AUX switch and MIC off. */
void sim_fx_reset(void)
{
    memset(&S, 0, sizeof S);
    S.type = 5; S.quantize = 1; S.select = S.asked = 5; S.bpm_x100 = 12000;
    for (int t = 1; t <= 8; t++) { S.button[t] = BEAT_1; S.percent[t] = 50; }
    I32(sim_mi, MI_CODE) = FX[S.type].code; I32(sim_mi, MI_BTN_HOLD) = MI_BTN_FREE; I32(sim_mi, MI_QMODE) = 1;
    AT(sim_mi, MSI_BFXCH) = 5;
    const float level_depth = 512.0f / 1023.0f;     /* the panel's initial LEVEL/DEPTH position */
    memcpy(&AT(sim_mi, MI_LEVEL), &level_depth, sizeof level_depth);
    g_att = 0; g_aux = 0.5f; g_mic_switch = 0;
    on_the_beat();
    color_channels();
}

typedef int (*event_fn)(void *innards, int value);
typedef int (*level_fn)(void *innards, float value);
typedef int (*mic_fn)(void *innards, uint32_t value);
typedef int (*code_fn)(void *mixer, const void *key, int *x);
typedef void *(*stat_fn)(void *mixer);

void sim_fx_tick(void)
{
    S.select = S.asked;                           /* the engine takes a channel a moment later (mixer.c) */
    int bpm = fx_bpm();
    if (bpm != S.bpm_x100) { S.bpm_x100 = bpm; on_the_beat(); }     /* a BPM change goes back to the beat button (fxtime.c, unconfirmed) */
    for (int c = 0; c < 2; c++) {
        uint32_t *ch = g_channel[c], next = AT(ch, CH_NEXT);
        AT(ch, CH_RUNS) = next;
        AT(ch, CH_ACTIVE) = AT(ch, CH_SLOTS + 4 * next);
    }
    SLOT(stat_fn, MX_SLOT_GETMASTER)(sim_mx);    /* refreshes tMasterStat; rrfx puts its choice there */
}

/* SHIFT + BEAT > taps the tempo, SHIFT + BEAT < goes back to AUTO (manual p.23, p.25). */
static void tap_tempo(long now)
{
    if (S.ntaps && now - S.taps[(S.ntaps - 1) % 4] > 2000) S.ntaps = 0;
    S.taps[S.ntaps++ % 4] = now;
    int n = S.ntaps < 4 ? S.ntaps : 4;
    if (n < 2) return;
    long first = S.taps[S.ntaps > 4 ? S.ntaps % 4 : 0];
    if (now > first) S.tapped = clamp((int)(6000000L * (n - 1) / (now - first)), 3000, 30000);
}

int sim_fx_key(const uint8_t *key, int shift)
{
    unsigned id = *(const uint16_t *)(key + 8), op = key[11] & 15;
    int raw = *(const int32_t *)(key + 12), x = 0;
    static const struct { unsigned id; int type; } COLOR[4] = { { 0x50a5u, 3 }, { 0x50a4u, 4 }, { 0x50a6u, 2 }, { 0x50a3u, 1 } };   /* colorfx.c BANK_KEY */
    if (id == 0x4491u || id == 0x4492u) {         /* BEAT < / > (rrfx.c) */
        int right = id == 0x4492u;
        if (shift) {
            if (op == RRP_OP_DOWN) { if (right) tap_tempo(rrm_now_ms()); else { S.tapped = 0; S.ntaps = 0; } }
            return 1;
        }
        if (SLOT(code_fn, MX_SLOT_AEC)(sim_mx, key, &x) && op == RRP_OP_DOWN) SLOT(event_fn, MSI_SLOT_BEAT)(sim_mi, right ? 1 : -1);
        return 1;
    }
    for (int i = 0; i < 4; i++) {
        if (COLOR[i].id != id) continue;
        if (SLOT(code_fn, MX_SLOT_AEC)(sim_mx, key, &x) && op == RRP_OP_DOWN) color_press(COLOR[i].type);
        return 1;
    }
    float v = (float)(raw & 0x3ff) / 1023.0f;
    if (id == RRP_KEY_LVDEPTH) { memcpy(&AT(sim_mi, MI_LEVEL), &v, 4); return 1; }
    if (id == RRP_KEY_AUXLV) { SLOT(level_fn, MSI_SLOT_AUXLVL)(sim_mi, v); return 1; }
    return 0;
}

/* --------------------------------- exports ---------------------------------- */
/* Panel switches without a key id: 0 effect (type 1..8), 1 Beat FX ON/OFF,
 * 2 channel (0, 1, 5), 3 AUX switch (0 OFF, 1 LINE, 2 PORTABLE), 4 MIC switch
 * (0 OFF, 1 ON, 2 TALK OVER), 5 MIC EQ HI, 6 MIC EQ LOW (0..1023). */
EXPORT(studio_switch) void studio_switch(int what, int value)
{
    float v = (float)value / 1023.0f;
    uint32_t bits;
    memcpy(&bits, &v, 4);
    switch (what) {
    case 0: SLOT(event_fn, MSI_SLOT_TYPE)(sim_mi, FX[clamp(value, 1, 8)].code); break;
    case 1: SLOT(event_fn, MSI_SLOT_ENABLE)(sim_mi, 1); break;
    case 2: SLOT(event_fn, MSI_SLOT_BFXCH)(sim_mi, value); break;
    case 3: SLOT(event_fn, MSI_SLOT_AUXSW)(sim_mi, value); break;
    case 4: SLOT(mic_fn, MIC_SLOT_ENABLE)(sim_mic, (uint32_t)value); break;
    case 5: SLOT(mic_fn, MIC_SLOT_EQHI)(sim_mic, bits); break;
    case 6: SLOT(mic_fn, MIC_SLOT_EQLOW)(sim_mic, bits); break;
    }
}
/* What the Beat FX panel shows: 0 name (type 1..8, while choosing: the choice),
 * 1 engine type, 2 ON, 3 beat button, 4 time in ms, 5 percent, 6 is a percent
 * type, 7 quantize, 8 channel (0, 1, 5 master, 2 mic, 6 AUX), 9 BPM x100,
 * 10 tapped tempo, 11 between two beat buttons, 12 level (0..1023),
 * 13 Color FX running (0..4: off, filter, noise, dub echo, pitch). */
EXPORT(studio_fx) int studio_fx(int what)
{
    float level;
    memcpy(&level, &AT(sim_mi, MI_LEVEL), 4);
    int shown = type_of_code(((const uint8_t *)sim_mx)[MX_STAT + ST_CODE]);
    const int v[14] = { shown, S.type, U8(sim_mi, MI_FXON), S.button[S.type], S.ms, S.percent[S.type], FX[shown].percent, S.quantize,
                        S.asked, S.bpm_x100, S.tapped != 0, S.free, (int)(level * 1023.0f + 0.5f), (int)AT(g_channel[0], CH_NEXT) };
    return what >= 0 && what < 14 ? v[what] : 0;
}
