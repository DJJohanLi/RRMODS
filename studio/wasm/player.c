/* player.c -- RRMODS Studio: the simulated XDJ-RR player RRMODS' modules run on.
 *
 * rbp's fixed addresses (source/src/abi/rr108.h) are ordinary WebAssembly
 * memory below the program's own data (build-menu.sh links that above 32 MB).
 * sim_player_reset() writes the stock words and objects the modules check
 * before they change anything; sim_find() maps a player address to the C
 * function that stands in for it. The addresses and layouts all come from
 * rr108.h. No player code is here: what a stand-in does follows the manual,
 * the modules' own notes on rbp, or is a labelled estimate.
 *
 * Deck transport (position, loops, cues) is JavaScript (sim/deck.js), which
 * pushes each deck's state here and takes jumps back through imports.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
#include "player.h"
#include "../../source/src/platform/decks.h"
#include "../../source/src/platform/input.h"
#include "../../source/src/mods/mixer/eq600.h"

/* JavaScript's deck model (sim/engine.js). */
IMPORT(beat_jump) int js_beat_jump(int deck, int beats);
IMPORT(set_position) void js_set_position(int deck, double ms);
IMPORT(brw_loaded) void js_brw_loaded(int deck, int track_id, int kind);

sim_deck sim_decks[2];
int sim_master;
#define SAMPLES(ms) ((long)((double)(ms) * 44.1))

/* ----------------------------- player objects ------------------------------ */
#define AT(object, offset) ((object)[(offset) / 4])
#define ADDR(object) ((uint32_t)(uintptr_t)(object))
uint32_t sim_dj[8], sim_mi[80], sim_mx[128], sim_mic[16];
static uint32_t g_mm[4], g_manager[96], g_watcher[16], g_stat[2][160], g_stat_master[16];
static uint32_t g_ui_player[2][96], g_innards[2][40], g_players[2];
static uint32_t g_engine[8], g_eng_player[2][1024], g_eng_list[2], g_cell[2][4], g_pm[4], g_pm_vt[4];
static uint32_t g_grid[2][6], g_beats[2][2 * 4096];         /* common::BeatPosition and its beats (rr108.h BP_OFFSET, BP_BEATS) */
static uint8_t g_ls_records[LEDSTAT_MAX_RECS * 44];
static uint16_t g_ls_index[59 * 2];
static uint32_t g_ls[5];

#define CHECKED(address, w0, w1) do { POKE((address), (w0)); POKE((address) + 4, (w1)); } while (0)
#define GUARD(address, w2, w3) CHECKED((address) + 8, w2, w3)

/* Stock tables of the channel EQ and isolator: synthetic, with the shapes the
 * mixer module checks for (as source/tests/harness_mixer.c makes them). */
static void stock_eq(void)
{
    static const uint32_t TAB[3] = { EQ_TAB_HI, EQ_TAB_MID, EQ_TAB_LOW };
    for (int b = 0; b < 3; b++)
        for (int r = 0; r < EQ_ROWS; r++)
            eq600_row(b, r < 128 ? -26.0 * (128 - r) / 128.0 : 6.0 * (r - 128) / 127.0, (float *)(uintptr_t)TAB[b] + 5 * r);
    POKE(EQ_LD_MID1, EQ_LD_MID1_W); POKE(EQ_ADD_LOW1, EQ_ADD_LOW_W); POKE(EQ_LD_HI1, EQ_LD_HI1_W);
    POKE(EQ_LD_MID2, EQ_LD_MID2_W); POKE(EQ_ADD_LOW2, EQ_ADD_LOW_W); POKE(EQ_LD_HI2, EQ_LD_HI2_W);
    POKE(EQ_LIT_MIDLOW, EQ_TAB_MID); POKE(EQ_LIT_HI, EQ_TAB_HI); POKE(EQ_VT_EXEC, EQ_FN_EXEC);
    float *iso = (float *)(uintptr_t)ISO_TAB_STOCK;
    for (int i = 0; i < ISO_ROWS; i++)             /* 0 at kill, 1.0 in the centre, +6 dB at the top */
        iso[i] = i < ISO_UNITY_FIRST ? (float)i / ISO_UNITY_FIRST : i <= ISO_UNITY_LAST ? 1.0f : 1.0f + 0.9952623f * (float)(i - ISO_UNITY_LAST) / 123.0f;
    POKE(ISO_TAB_STOCK + 4 * 254, ISO_TOP_W); POKE(ISO_TAB_STOCK + 4 * 255, ISO_TOP_W);
    POKE(ISO_SLOT_VOLCONV, ISO_FN_VOLCONV); POKE(ISO_VOLCONV_LD, ISO_VOLCONV_LD_W); POKE(ISO_CVG_LD, ISO_CVG_LD_W);
}

/* INV_TIME_TBL_: 1 / entry = ms for a full stop or start. Known (rr108.h,
 * slip.c): 0 for values 0-11, 330 ms at 128, 5.54 s at 255. The values in
 * between are Studio's ESTIMATE: an even rise between the known ones. */
static void stock_brake_table(void)
{
    uint32_t *t = (uint32_t *)(uintptr_t)VSA_INV_TIME_TBL;
    double ms = 330.0;
    const double step = 1.02246;                  /* (5540 / 330) ^ (1 / 127) */
    for (int v = 128; v < 256; v++, ms *= step) { float f = (float)(1.0 / ms); memcpy(&t[v], &f, 4); }
    ms = 330.0;
    for (int v = 128; v >= 12; v--, ms /= step) { float f = (float)(1.0 / ms); memcpy(&t[v], &f, 4); }
    for (int v = 0; v < 12; v++) t[v] = 0;
    t[128] = VSA_INV_128; t[255] = VSA_INV_255;
}

/* Glue files (glue/<file>.c) add stock words that only their module names. */
__attribute__((weak)) void sim_stock_screen(void) {}
__attribute__((weak)) void sim_stock_jump(void) {}
__attribute__((weak)) void sim_stock_bfx(void) {}
__attribute__((weak)) void sim_stock_fxeq(void) {}

static void stock_words(void)
{
    /* keys and power manager */
    POKE(KM_SLOT_ONKEY, KM_ORIG_ONKEY);
    CHECKED(A_PM_GET, PMG_W0, PMG_W1); CHECKED(A_PM_ONKEY, PMK_W0, PMK_W1);
    POKE(MX_SLOT_AEC, MX_ORIG_AEC); POKE(MX_SLOT_LED, MX_ORIG_LED);
    POKE(MX_SLOT_UPDMASTER, MX_ORIG_UPDMASTER); POKE(MX_SLOT_GETMASTER, MX_ORIG_GETMASTER); POKE(MX_SLOT_GETMTHUNK, MX_ORIG_GETMTHUNK);
    /* MasterInnards and MicInnards handlers */
    POKE(MSI_SLOT_TYPE, MSI_ORIG_TYPE); POKE(MSI_SLOT_ENABLE, MSI_ORIG_ENABLE); POKE(MSI_SLOT_BEAT, MSI_ORIG_BEAT);
    POKE(MSI_SLOT_BFXCH, MSI_ORIG_BFXCH); POKE(MSI_SLOT_AUXSW, MSI_ORIG_AUXSW); POKE(MSI_SLOT_AUXLVL, MSI_ORIG_AUXLVL);
    POKE(MIC_SLOT_ENABLE, MIC_ORIG_ENABLE); POKE(MIC_SLOT_EQHI, MIC_ORIG_EQHI); POKE(MIC_SLOT_EQLOW, MIC_ORIG_EQLOW);
    POKE(TBEQ_SLOT_EXEC, TBEQ_ORIG_EXEC);
    /* DjEngineIF */
    static const uint32_t FX_SET[] = { A_DJ_SETBFXTIME, A_DJ_SETPCT, A_DJ_SETQ, A_DJ_SETBFXSEL };
    static const uint32_t FX_GET[] = { A_DJ_GETBFXTIME, A_DJ_GETBFXMAXT, A_DJ_GETBFXMINT, A_DJ_GETBFXBTN, A_DJ_GETPCT,
                                       A_DJ_GETBFXMAXP, A_DJ_GETBFXMINP, A_DJ_ISBFXQ, A_DJ_GETBFXSEL };
    for (unsigned i = 0; i < sizeof FX_SET / sizeof *FX_SET; i++) GUARD(FX_SET[i], BFX_SET_W2, BFX_SET_W3);
    for (unsigned i = 0; i < sizeof FX_GET / sizeof *FX_GET; i++) GUARD(FX_GET[i], BFX_GET_W2, BFX_GET_W3);
    GUARD(A_DJ_SETBFXBTN, BFX_SETBTN_W2, BFX_SETBTN_W3); GUARD(MI_GRAYOUT2, MI_GRAYOUT2_W2, MI_GRAYOUT2_W3);
    static const uint32_t DECK_SET[] = { A_DJ_SETSLIPMODE, A_DJ_SETREVERSE, A_DJ_SETVSAVALUE };
    static const uint32_t DECK_GET[] = { A_DJ_ISSLIPMODEON, A_DJ_ISSLIPPING, A_DJ_GETREVERSE, A_DJ_GETVSAVALUE, A_DJ_GETVSATOUCH, A_DJ_GETVSARELEASE };
    for (unsigned i = 0; i < sizeof DECK_SET / sizeof *DECK_SET; i++) GUARD(DECK_SET[i], DJ_SET_W2, DJ_SET_W3);
    for (unsigned i = 0; i < sizeof DECK_GET / sizeof *DECK_GET; i++) GUARD(DECK_GET[i], DJ_GET_W2, DJ_GET_W3);
    GUARD(A_DJ_SETVSAMODE, DJ_SETVSAMODE_W2, DJ_SETVSAMODE_W3);
    CHECKED(A_DJ_BEATJUMP, DJBJ_W0, DJBJ_W1);
    GUARD(FN_PE_QBPM, FN_PE_QBPM_W2, FN_PE_QBPM_W3);
    static const uint32_t LOAD[4] = { LOAD_FN_W0, LOAD_FN_W1, LOAD_FN_W2, LOAD_FN_W3 };
    for (int i = 0; i < 4; i++) POKE(A_LOAD_BY_ID + 4 * i, LOAD[i]);
    /* screen: waveform, overview, key text */
    CHECKED(WV_SETUP, WV_W0, WV_W1);
    CHECKED(OV_FILL, OV_FILL_W0, OV_FILL_W1); CHECKED(OV_UNLOCK_SITE + 4, OV_SITE_NEXT0, OV_SITE_NEXT1);
    CHECKED(KEYS_DECK_UPDATE, KEYS_DU_W0, KEYS_DU_W1); CHECKED(KEYS_POL_SEM, KEYS_PS_W0, KEYS_PS_W1); CHECKED(KEYS_SIG_SEM, KEYS_SS_W0, KEYS_SS_W1);
    POKE(KEYS_SEM_VAR, 1);
    for (int i = 0; i < 24; i++) CHECKED(KEYTAB_ADDR + 8 * i, KEYTAB_STOCK(i), KEYTAB_STOCK_CAM(i));
    POKE(UIP_SLOT_LED, UIP_ORIG_LED);
}

static void write_record(int d);
static void show_screen(int s);
static void objects(void)
{
    POKE(A_MM_INSTANCE, ADDR(g_mm)); POKE(DJIF_CELL, ADDR(sim_dj)); POKE(PE_CELL, ADDR(g_engine));
    POKE(A_UIOBJMGR_HOLDER + 0x110, ADDR(g_manager)); POKE(UI_MANAGER_CELL, ADDR(g_manager));
    AT(g_manager, 0) = UI_MANAGER_VT; AT(g_manager, UIM_STAT_WATCHER) = ADDR(g_watcher); AT(g_manager, 0xe4) = ADDR(sim_mx);
    AT(g_manager, UIM_PLAYERS) = ADDR(g_players); AT(g_manager, UIM_NPLAYERS) = 2;
    AT(g_watcher, 28) = ADDR(g_stat_master);
    AT(sim_mx, 0xa0) = ADDR(sim_mi); AT(sim_mi, 0) = MSI_VPTR;
    AT(g_pm, 0) = ADDR(g_pm_vt); g_pm_vt[3] = A_PM_ONKEY;
    AT(g_engine, PE_PLAYERS) = ADDR(g_eng_list); AT(g_engine, PE_PLAYERS + 4) = ADDR(g_eng_list + 2);
    for (int d = 0; d < 2; d++) {
        g_players[d] = ADDR(g_ui_player[d]);
        AT(g_ui_player[d], 0) = UIP_VTBL; U8(g_ui_player[d], UIP_CH) = (uint8_t)(d + 1); AT(g_ui_player[d], UIP_INNARDS) = ADDR(g_innards[d]);
        AT(g_innards[d], 0) = PI_VTBL; U8(g_innards[d], PI_DECK_BYTE) = (uint8_t)(d + 1);
        AT(g_innards[d], PI_DJ) = ADDR(sim_dj); AT(g_innards[d], PI_PADLIST) = ADDR(g_innards[d]) + PI_PADLIST;
        AT(g_watcher, SW_STAT_DECK0 + 4 * d) = ADDR(g_stat[d]);
        g_eng_list[d] = ADDR(g_eng_player[d]);
        AT(g_eng_player[d], 0) = PLE_VTBL; AT(g_eng_player[d], PL_QCELL) = AT(g_eng_player[d], PL_E9C) = ADDR(g_cell[d]);
    }
}

void sim_player_reset(void)
{
    sim_master = 0;
    for (int d = 0; d < 2; d++) sim_decks[d] = (sim_deck){ .load_state = 1, .vsa_touch = 1, .vsa_release = 1, .cue_ms = -1 };
    stock_words(); objects(); stock_eq(); stock_brake_table(); show_screen(0);
    sim_stock_screen(); sim_stock_jump(); sim_stock_bfx(); sim_stock_fxeq();
    sim_fx_reset();
    for (int d = 0; d < 2; d++) write_record(d);
}

/* -------------------------------- engine calls ------------------------------ */
static void *f_instance(void) { return sim_dj; }
static int g_in_message;
void *rrm_call_on(void *(*fn)(void *), void *arg)
{
    int was = g_in_message;
    g_in_message = 1;
    void *r = fn(arg);
    g_in_message = was;
    return r;
}
static void *f_call_on_message(void *mm, void *(*fn)(void *), void *arg) { (void)mm; return rrm_call_on(fn, arg); }
static int f_is_message(void *mm) { (void)mm; return g_in_message; }
static void *f_pm_get(void) { return g_pm; }
static int f_pm_key(void *pm, const void *key) { (void)pm; (void)key; return 0; }

/* Player::playBeatJump: JavaScript moves the deck; 0 when there is no room. */
static int f_beat_jump(void *dj, int ch, int beats) { (void)dj; return js_beat_jump(ch, beats); }
int jf_bj_thunk(void *player, int beats);
int jf_bj_thunk(void *player, int beats) { return js_beat_jump(player == (void *)g_eng_player[1], beats); }

static void f_set_slip(void *dj, int ch, int on) { (void)dj; sim_decks[ch].slip = !!on; if (!on) sim_decks[ch].slipping = sim_decks[ch].reverse = 0; }
static int f_slip(void *dj, int ch) { (void)dj; return sim_decks[ch].slip; }
static int f_slipping(void *dj, int ch) { (void)dj; return sim_decks[ch].slipping; }
static void f_set_reverse(void *dj, int ch, int on) { (void)dj; sim_decks[ch].reverse = !!on; }
static int f_reverse(void *dj, int ch) { (void)dj; return sim_decks[ch].reverse; }
static void f_set_vsa(void *dj, int ch, int v) { (void)dj; sim_decks[ch].vsa = v; }
static int f_vsa(void *dj, int ch) { (void)dj; return sim_decks[ch].vsa; }
static void f_set_vsa_mode(void *dj, int ch, int touch, int release) { (void)dj; sim_decks[ch].vsa_touch = touch; sim_decks[ch].vsa_release = release; }
static int f_vsa_touch(void *dj, int ch) { (void)dj; return sim_decks[ch].vsa_touch; }
static int f_vsa_release(void *dj, int ch) { (void)dj; return sim_decks[ch].vsa_release; }

static unsigned f_display_bpm(void *pe, int ch, int tempo)
{
    (void)pe;
    int bpm = tempo ? sim_decks[ch].bpm_x100 : sim_decks[ch].track_bpm_x100;
    return bpm ? (unsigned)bpm : PE_BPM_NONE;
}
static long f_position(void *pe, int ch) { (void)pe; return SAMPLES(sim_decks[ch].ms); }
static long f_looping(void *pe, int ch) { (void)pe; return sim_decks[ch].loop; }
static long f_playing(void *pe, int ch) { (void)pe; return sim_decks[ch].playing; }
static long f_slip_on(void *pe, int ch) { (void)pe; return sim_decks[ch].slip; }
static int eng_deck(void *player) { return player == (void *)g_eng_player[1]; }
static void f_set_position(void *player, long samples, int flag) { (void)flag; js_set_position(eng_deck(player), samples / 44.1); }
static void *f_beat_grid(void *player) { uint32_t *g = g_grid[eng_deck(player)]; return g[0] ? g : NULL; }
static long f_bpm(void *player) { return sim_decks[eng_deck(player)].track_bpm_x100; }
static long f_length(void *player) { return SAMPLES(sim_decks[eng_deck(player)].total_ms); }
static int f_reserved(void *player, unsigned what) { (void)player; (void)what; return 0; }

/* ---- loading: decks.c reads the load record and asks by track id ---- */
#define LOAD_MS 250            /* the RR showed the new id within 0.13-0.31 s (decks.c) */
static void write_record(int d)
{
    uint32_t rec = TOTAL_WK + 0x1610u + (uint32_t)d * 0x5cu;       /* decks.h: the load record */
    POKE(rec, sim_decks[d].load_state);
    POKE(rec + 8, (uint32_t)sim_decks[d].kind << 8 | 1u << 16);
    POKE(rec + 12, sim_decks[d].id);
}
/* The deck's key text, in both places the screen reads it from (keys.c). */
static void write_key(int d)
{
    static uint16_t text[16];
    const char *key = sim_decks[d].load_state == 1 ? "" : sim_track_key(sim_decks[d].kind, sim_decks[d].id);
    unsigned n = 0;
    for (; key[n] && n < 15; n++) text[n] = (uint8_t)key[n];
    text[n] = 0;
    uint32_t out = ADDR(text);
    void *hook;                                     /* DsqlKey_GetName, or keys.c's hook on it */
    if (n && sim_hook_at(DKN_ADDR, &hook)) ((int (*)(int, uint32_t *))hook)((int)sim_decks[d].id, &out);
    const uint16_t *w = (const uint16_t *)(uintptr_t)out;
    for (n = 0; w[n] && n < 15; n++) {}
    static const uint32_t REC[2] = { KEYS_LINE_REC, KEYS_GUI_REC };
    for (int i = 0; i < 2; i++) {
        uint8_t *rec = (uint8_t *)(uintptr_t)(REC[i] + (uint32_t)d * KEYS_REC_N);
        memset(rec, 0, KEYS_REC_N);
        rec[8] = 15; rec[32] = (uint8_t)n;
        memcpy(rec + 34, w, n * 2);
    }
}
static int f_key_name(int id, uint32_t *out) { (void)id; (void)out; return 0; }   /* write_key made the text */

static void set_reader(int d);
void sim_load(int deck, uint32_t state, int kind, uint32_t id)
{
    sim_deck *s = &sim_decks[deck];
    s->load_state = state; s->kind = kind; s->id = id; s->load_at = rrm_now_ms();
    if (state != 18) s->slip = s->reverse = s->slipping = 0;       /* every load turns slip mode off (slip.c) */
    write_record(deck);
    write_key(deck);
    set_reader(deck);
}
/* The player takes the call; a playing deck keeps its track. */
static int f_load_by_id(int deck, const uint8_t *mid, int mode)
{
    (void)mode;
    uint32_t id = (uint32_t)mid[4] | (uint32_t)mid[5] << 8 | (uint32_t)mid[6] << 16 | (uint32_t)mid[7] << 24;
    if (sim_decks[deck].playing) return 1;
    sim_load(deck, 7, mid[1], id);
    js_brw_loaded(deck, (int)id, mid[1]);
    return 1;
}

/* ---- screen frames, semaphores, LEDs ---- */
static uint32_t f_messages(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { (void)b; (void)c; (void)d; return a; }
static int f_semaphore(int id) { (void)id; return 0; }
static void f_deck_update(int deck) { (void)deck; }
static void f_draw(uint32_t a) { (void)a; }
static void f_player_led(void *player, void *ls);

static const sim_entry CODE[] = {
    SIM_FN(A_DJ_GETINSTANCE, f_instance), SIM_FN(A_MM_CALLONMSG, f_call_on_message), SIM_FN(A_MM_ISMSGTHREAD, f_is_message),
    SIM_FN(A_PM_GET, f_pm_get), SIM_FN(A_PM_ONKEY, f_pm_key), SIM_FN(KM_ORIG_ONKEY, sim_stock_key),
    SIM_FN(A_DJ_BEATJUMP, f_beat_jump), SIM_FN(A_DJ_SETSLIPMODE, f_set_slip), SIM_FN(A_DJ_ISSLIPMODEON, f_slip), SIM_FN(A_DJ_ISSLIPPING, f_slipping),
    SIM_FN(A_DJ_SETREVERSE, f_set_reverse), SIM_FN(A_DJ_GETREVERSE, f_reverse), SIM_FN(A_DJ_SETVSAVALUE, f_set_vsa), SIM_FN(A_DJ_GETVSAVALUE, f_vsa),
    SIM_FN(A_DJ_SETVSAMODE, f_set_vsa_mode), SIM_FN(A_DJ_GETVSATOUCH, f_vsa_touch), SIM_FN(A_DJ_GETVSARELEASE, f_vsa_release),
    SIM_FN(FN_PE_QBPM, f_display_bpm), SIM_FN(A_PE_GETPOS, f_position), SIM_FN(A_PE_ISLOOP, f_looping), SIM_FN(A_PE_ISPLAY, f_playing), SIM_FN(A_PE_ISSLIPON, f_slip_on),
    SIM_FN(A_PL_SETPOS, f_set_position), SIM_FN(A_PL_BEATPOS, f_beat_grid), SIM_FN(A_PL_QBPM, f_bpm), SIM_FN(A_PL_TOTLEN, f_length), SIM_FN(A_PL_ISRESERVED, f_reserved),
    SIM_FN(A_LOAD_BY_ID, f_load_by_id), SIM_FN(DKN_ADDR, f_key_name),
    SIM_FN(KEYS_FRAME_FN, f_messages), SIM_FN(KEYS_POL_SEM, f_semaphore), SIM_FN(KEYS_SIG_SEM, f_semaphore), SIM_FN(KEYS_DECK_UPDATE, f_deck_update),
    SIM_FN(GT_DRAW_FN, f_draw), SIM_FN(DS_GR_UNLOCK, sim_unlock), SIM_FN(WV_SETUP, sim_stock_column), SIM_FN(UIP_ORIG_LED, f_player_led),
    { 0, NULL, NULL },
};

/* The deck's reader, whose first bytes are the playing file's path (decks.c, wave.c). */
static char g_reader[2][2][512];
static uint32_t g_reader_owner[2][PCMR_CUE_POS / 4 + 1];
static void set_reader(int d)
{
    static int turn;
    char *impl = g_reader[d][turn ^= 1];           /* every load gives a new reader */
    if (sim_decks[d].load_state == 1 || sim_track_path(sim_decks[d].kind, sim_decks[d].id, impl, sizeof g_reader[0][0])) impl = NULL;
    AT(g_reader_owner[d], 4) = ADDR(impl);
    AT(g_eng_player[d], 0xc8) = ADDR(g_reader_owner[d]);
}

sim_code sim_known(uint32_t address, int returns_nothing)
{
    if (address < 0x8000u) return (sim_code)(uintptr_t)address;       /* a module's own function (a table index) */
    for (int t = 0; t < 2; t++)
        for (const sim_entry *e = t ? SIM_FX_CODE : CODE; e->address; e++)
            if (e->address == address) return returns_nothing && e->call_void ? e->call_void : e->call;
    return NULL;
}
sim_code sim_find(uint32_t address, int returns_nothing)
{
    sim_code f = sim_known(address, returns_nothing);
    if (!f) rrm_log("STUDIO the simulated player has no function at 0x%x", address);
    return f;                                     /* NULL traps; JavaScript then blocks that module (studio_fault) */
}

/* ----------------------------------- LEDs ----------------------------------- */
/* A LedStat as the player fills it on every refresh (layout: rrm_leds.c, stemctl.c). */
static void led_on(unsigned id, unsigned channel)
{
    unsigned used = ((uint16_t *)g_ls)[2];
    if (used >= LEDSTAT_MAX_RECS) return;
    uint32_t *r = (uint32_t *)(g_ls_records + 44 * used);
    memset(r, 0, 44);
    r[0] = id; r[1] = channel; r[4] = 1;
    ((uint16_t *)g_ls)[2] = (uint16_t)(used + 1);
    g_ls_index[2 * id + (channel ? channel - 1 : 0)] = (uint16_t)(used + 1);
}
static void f_player_led(void *player, void *ls)
{
    (void)ls;
    int d = U8(player, UIP_CH) - 1, mode = sim_decks[d].pad_mode;
    led_on(mode <= 1 ? LED_HOTCUE : mode == 2 ? LED_BEATLOOP : mode == 3 ? LED_SLIPLOOP : LED_BEATJUMP, (unsigned)d + 1);
}
typedef void (*led_fn)(void *object, void *ls);
static void leds(long now)
{
    memset(g_ls_index, 0, sizeof g_ls_index);
    g_ls[0] = (uint32_t)now; ((uint16_t *)g_ls)[2] = 0; g_ls[2] = ADDR(g_ls_records);
    ((uint16_t *)g_ls)[6] = 59; ((uint16_t *)g_ls)[7] = 2; g_ls[4] = ADDR(g_ls_index);
    SLOT(led_fn, MX_SLOT_LED)(sim_mx, g_ls);
    for (int d = 0; d < 2; d++) SLOT(led_fn, UIP_SLOT_LED)(g_ui_player[d], g_ls);
}
void sim_mixer_leds(int active);
void sim_mixer_leds(int active)                   /* stock: the running Color FX's button is lit */
{
    static const unsigned ID[5] = { 0, LED_CFX_FILTER, LED_CFX_NOISE, LED_CFX_DUBECHO, LED_CFX_PITCH };
    for (int t = 1; t < 5; t++) { led_on(ID[t], 0); if (t != active) ((uint32_t *)(g_ls_records + 44 * (((uint16_t *)g_ls)[2] - 1)))[4] = 0; }
}
/* An LED's state: -1 not set by anyone, 0 off, 1 on, 2 blinking, with the blink period in ms << 8. channel 0 = mixer. */
EXPORT(studio_led) int studio_led(unsigned id, unsigned channel)
{
    if (id >= 59 || channel > 2) return 0;
    unsigned at = g_ls_index[2 * id + (channel ? channel - 1 : 0)];
    if (!at) return -1;
    const uint32_t *r = (const uint32_t *)(g_ls_records + 44 * (at - 1));
    return (int)(r[4] | r[7] << 8);
}

/* ------------------------------- which screen -------------------------------- */
/* The stock screens Studio knows of but does not draw. Which key opens and closes
 * which: Operating Instructions p.16; that a second press goes back, and that a
 * track loaded from the browser brings the PLAY screen, are ESTIMATES. */
enum { PLAY, BROWSE, TAG_LIST, INFO, UTILITY };
static int g_screen;
static void show_screen(int s)
{
    g_screen = s;
    POKE(UI_BROWSE, s == BROWSE || s == TAG_LIST ? UIB_MODE_LIST : 1);      /* rr108.h: 2 = a browse list on screen. 1 elsewhere: the bench's value */
    POKE(UI_BROWSE + 0x24, s == INFO);                                        /* browse.c: track details shown */
}
void sim_screen_key(unsigned id, unsigned op)
{
    int to = id == RRP_KEY_BROWSE ? BROWSE : id == RRP_KEY_TAGLIST ? TAG_LIST : id == RRP_KEY_INFO ? INFO : 0;
    if (op == RRP_OP_HOLD && id == RRP_KEY_MENU) show_screen(UTILITY);
    if (op != RRP_OP_DOWN) return;
    if (to) show_screen(g_screen == to ? PLAY : to);
    else if (id == RRP_KEY_BACK || id == RRP_KEY_LOAD || (id == RRP_KEY_MENU && g_screen == UTILITY)) show_screen(PLAY);
}
EXPORT(studio_stock_screen) int studio_stock_screen(void) { return g_screen; }
/* platform/stockui.h: the simulated player has no warnings or errors, so none is ever up. */
int rrp_stock_message(void);
int rrp_stock_message(void) { return 0; }

/* ---------------------------------- frames ---------------------------------- */
static void deck_objects(int d)
{
    sim_deck *s = &sim_decks[d];
    if (s->load_state == 7 && rrm_now_ms() - s->load_at >= LOAD_MS) { s->load_state = 18; write_record(d); }
    AT(g_stat[d], PS_MODE) = s->playing ? 2 : 4;
    AT(g_stat[d], PS_MODE + 4) = (uint32_t)s->total_ms; AT(g_stat[d], PS_MODE + 8) = (uint32_t)s->ms;
}
void sim_frames(long now)
{
    static long last_frame;
    for (int d = 0; d < 2; d++) deck_objects(d);
    sim_fx_tick();
    leds(now);
    if (now - last_frame < 50) return;             /* the GUI draws 20 frames a second (rr108.h, gui_task) */
    last_frame = now;
    if (g_screen == PLAY) sim_play_frame();
    void *hook;
    if (sim_hook_at(GT_DRAW_SITE, &hook)) ((void (*)(uint32_t, uint32_t))hook)(0, 0); else f_draw(0);
    if (sim_hook_at(KEYS_FRAME_SITE, &hook)) ((uint32_t (*)(uint32_t, uint32_t, uint32_t, uint32_t))hook)(0, 0, 0, 0);
}

/* --------------------------------- exports ---------------------------------- */
/* JavaScript's deck state, before each key and each pass. pad_mode: 0 hot cue,
 * 2 beat loop, 3 slip loop, 4 beat jump (PlayerInnards); pages 0 or 1. */
EXPORT(studio_deck) void studio_deck(int d, int playing, double ms, double total_ms, double bpm, int loop, int pad_mode, int jump_page, int loop_page, int slipping)
{
    if (d < 0 || d > 1) return;
    sim_deck *s = &sim_decks[d];
    s->playing = playing; s->ms = (long)ms; s->total_ms = (long)total_ms; s->bpm_x100 = (int)(bpm * 100 + 0.5);
    s->loop = loop; s->slipping = slipping;
    s->pad_mode = pad_mode; s->jump_page = jump_page; s->loop_page = loop_page;
    AT(g_innards[d], PI_PADMODE) = (uint32_t)pad_mode;
    U8(g_innards[d], PI_PAGE_BEATLOOP) = (uint8_t)loop_page; U8(g_innards[d], PI_PAGE_BEATJUMP) = (uint8_t)jump_page;
    deck_objects(d);
}
/* The track on the deck: its BPM without the slider, its beat grid (a steady one: every sample track has
 * a fixed tempo) and the deck's CUE point in ms (-1 none), which the deck's reader has buffered. */
EXPORT(studio_deck_track) void studio_deck_track(int d, double bpm, double first_beat_ms, double cue_ms)
{
    if (d < 0 || d > 1) return;
    sim_deck *s = &sim_decks[d];
    int x100 = (int)(bpm * 100 + 0.5);
    s->cue_ms = (long)cue_ms;
    AT(g_reader_owner[d], PCMR_CUE_STATE) = cue_ms >= 0 ? PCMR_CUE_READY : 0;
    AT(g_reader_owner[d], PCMR_CUE_POS) = cue_ms >= 0 ? (uint32_t)SAMPLES(cue_ms) : 0;
    static struct { double bpm, first; long total; } built[2];
    if (built[d].bpm == bpm && built[d].first == first_beat_ms && built[d].total == s->total_ms) return;
    built[d].bpm = bpm; built[d].first = first_beat_ms; built[d].total = s->total_ms;
    s->track_bpm_x100 = x100;
    uint32_t n = 0, room = sizeof g_beats[0] / 8;
    for (double ms = first_beat_ms; bpm > 0 && n < room && ms < s->total_ms; n++, ms = first_beat_ms + n * 60000.0 / bpm) {
        g_beats[d][2 * n] = (uint32_t)x100 << 16;   /* +0: not known what it holds; +2: BPM x 100 */
        g_beats[d][2 * n + 1] = (uint32_t)(ms + 0.5);
    }
    AT(g_grid[d], 0) = n > 1; AT(g_grid[d], BP_OFFSET) = 0;
    AT(g_grid[d], BP_BEATS) = ADDR(g_beats[d]); AT(g_grid[d], BP_BEATS + 4) = ADDR(g_beats[d]) + 8 * n;
}
EXPORT(studio_master_deck) void studio_master_deck(int d) { sim_master = d == 1; }
/* A track put on a deck without the browser: state 18 loaded, 1 empty. */
EXPORT(studio_deck_load) void studio_deck_load(int d, uint32_t state, int kind, uint32_t id) { if (d == 0 || d == 1) sim_load(d, state, kind, id); }
/* PlayerInnards as a module left it: stemctl puts the pad mode back after a long press. */
EXPORT(studio_deck_pad_mode) int studio_deck_pad_mode(int d) { return d == 0 || d == 1 ? (int)(AT(g_innards[d], PI_PADMODE) | (uint32_t)U8(g_innards[d], PI_PAGE_BEATLOOP) << 8) : 0; }
/* What the modules set on the deck: 0 slip mode, 1 reverse, 2 brake value, 3 brake on touch, 4 on release. */
EXPORT(studio_deck_state) int studio_deck_state(int d, int what)
{
    const sim_deck *s = &sim_decks[d == 1];
    const int v[5] = { s->slip, s->reverse, s->vsa, s->vsa_touch, s->vsa_release };
    return what >= 0 && what < 5 ? v[what] : 0;
}
/* Slip reverse ends by itself after 8 beats (slip.c). */
EXPORT(studio_deck_end_reverse) void studio_deck_end_reverse(int d) { sim_decks[d == 1].reverse = 0; }
/* The key text the play screen draws for a deck (keys.c may have changed it). */
EXPORT(studio_deck_key) const char *studio_deck_key(int d)
{
    static char out[16];
    const uint8_t *rec = (const uint8_t *)(uintptr_t)(KEYS_GUI_REC + (uint32_t)(d == 1) * KEYS_REC_N);
    const uint16_t *w = (const uint16_t *)(const void *)(rec + 34);
    int i = 0;
    for (; i < 15 && i < rec[32]; i++) out[i] = (char)w[i];
    out[i] = 0;
    return out;
}
