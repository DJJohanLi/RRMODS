/* What Studio reads from the menu: where it is, its rows, and Info's lines.
 * Rows are read from menu.c's own tables, so a new row needs nothing here. */
EXPORT(studio_menu_open) int studio_menu_open(void) { return g_shown; }
EXPORT(studio_menu_mode) int studio_menu_mode(void) { return g_shown_mode; }
EXPORT(studio_menu_page) int studio_menu_page(void) { return g_page; }
EXPORT(studio_menu_editing) int studio_menu_editing(void) { return g_edit; }
EXPORT(studio_menu_choice) int studio_menu_choice(void) { return g_cand; }
#ifdef RRM_LOOK_H                         /* the menu with two looks: its own lists, the look's words */
EXPORT(studio_menu_row) int studio_menu_row(void) { return *page_cur(g_page); }
EXPORT(studio_menu_rows) int studio_menu_rows(int page) { return page < 0 || page >= PG_N ? 0 : page_items(page); }
static const char *row_label(int page, int row) { return menu_label(page, row); }
static void row_value(int page, int row, char *v, size_t n)
{
    static menu_snap s;
    uint16_t color;
    snap_take(&s);
    const menu_now m = { .page = page, .cur = page == g_page ? *page_cur(page) : -1, .edit = page == g_page && g_edit, .cand = g_cand, .bmods = g_brw_mods, .s = &s };
    g_look->value(&m, row, v, n, &color);
}
EXPORT(studio_menu_style) const char *studio_menu_style(void) { return g_look->name; }
#else
EXPORT(studio_menu_row) int studio_menu_row(void) { return g_page == 2 ? g_dcur : g_page == 3 ? g_xcur : g_cur; }
EXPORT(studio_menu_rows) int studio_menu_rows(int page) { return page == 2 ? (int)(sizeof DLABEL / sizeof *DLABEL) : page == 3 ? (int)(sizeof XLABEL / sizeof *XLABEL) : page == 0 ? IT_N : 0; }
static const char *row_label(int page, int row) { return page == 2 ? DLABEL[row] : page == 3 ? XLABEL[row] : LABEL[row]; }
static void row_value(int page, int row, char *v, size_t n)
{
    static snap s;
    uint16_t color;
    snap_take(&s);
    if (page == 2) dvalue_str(&s, row, v, n, &color);
    else if (page == 3) xvalue_str(&s, row, v, n, &color);
    else value_str(&s, row, v, n, &color);
}
EXPORT(studio_menu_style) const char *studio_menu_style(void) { return ""; }
#endif
EXPORT(studio_menu_label) const char *studio_menu_label(int page, int row)
{
    const char *s = row < 0 || row >= studio_menu_rows(page) ? "" : row_label(page, row);
    return s ? s : "";
}
/* A row's value, in the menu's own words */
EXPORT(studio_menu_page_value) const char *studio_menu_page_value(int page, int row)
{
    static char v[48];
    v[0] = 0;
    if (row >= 0 && row < studio_menu_rows(page)) row_value(page, row, v, sizeof v);
    return v;
}
EXPORT(studio_menu_value) const char *studio_menu_value(int row) { return studio_menu_page_value(0, row); }
EXPORT(studio_info_count) int studio_info_count(void) { return (int)(sizeof g_info / sizeof g_info[0]); }
EXPORT(studio_info_line) const char *studio_info_line(int i)
{
    if (i < 0 || i >= studio_info_count()) return "";
#ifdef RRM_LOOK_H                         /* the two lines each look words for itself */
    static char l[48];
    int on = 0;
    for (int k = 0; k < g_nimod; k++) on += g_imod[k].st > 0;
    if (i == 1) { snprintf(l, sizeof l, "Mods %d on", on); return l; }
    if (i == 5) { snprintf(l, sizeof l, "See-through %d/255", g_alpha); return l; }
#endif
    return g_info[i];
}

/* Brake steps the menu offers, and the time of each (slip.c reads the player's table). */
EXPORT(studio_brake_steps) int studio_brake_steps(void) { return (int)(sizeof VSA_STEPS / sizeof *VSA_STEPS); }
EXPORT(studio_brake_step) int studio_brake_step(int i) { return i >= 0 && i < studio_brake_steps() ? VSA_STEPS[i] : -1; }
EXPORT(studio_vsa_ms) int studio_vsa_ms(int v) { return rrm_vsa_ms(v); }

/* Settings through the modules' own getters and setters. get: -1 = the module is not running. */
enum { S_FX_TYPE, S_FX_ON, S_BANK, S_BANKS, S_COLOR_ON, S_WAVE, S_EXTRA, S_KEYS, S_LEFT, S_EQ, S_FX_CHANNEL, S_KEEP, S_BRAKE_MODE, S_BRAKE1, S_BRAKE2, S_NEEDLE, S_BROWSER, S_N };
static const char *const S_NAME[S_N] = { "beatFxType", "beatFxOn", "colorFxBank", "colorFxBanks", "colorFxOn", "waveform", "beatFxExtra", "keyNotation", "playheadLeft",
    "eq600", "fxChannel", "slipAfterLoad", "brakeMode", "brake1", "brake2", "needleLock", "browserMods" };
EXPORT(studio_setting_count) int studio_setting_count(void) { return S_N; }
EXPORT(studio_setting_name) const char *studio_setting_name(int i) { return i >= 0 && i < S_N ? S_NAME[i] : ""; }
EXPORT(studio_get) int studio_get(int i)
{
    int a = 0, b = 0, c = 0, rc = 0;
    rrm_deckset d;
    memset(&d, 0, sizeof d);
    switch (i) {
    case S_FX_TYPE: case S_FX_ON: rc = rrm_rrfx_info(&a, &b); return rc < 0 ? -1 : i == S_FX_TYPE ? a : b;
    case S_BANK: case S_BANKS: case S_COLOR_ON: rc = rrm_cfx_info(&a, &b, &c); return rc < 0 ? -1 : i == S_BANK ? a : i == S_BANKS ? b : c;
    case S_WAVE: return rrm_wave_info(&a) < 0 ? -1 : a;
    case S_EXTRA: return rrm_beatx_info(&a) < 0 ? -1 : a;
    case S_KEYS: return rrm_keys_info(&a) < 0 ? -1 : a;
    case S_LEFT: return rrm_screen_playhead_info(&a) < 0 ? -1 : a;
    case S_EQ: case S_FX_CHANNEL: rc = rrm_mixer_info(&a, &b); return rc < 0 ? -1 : i == S_EQ ? a : b;
    case S_BROWSER: return g_brw_mods;
    }
    if (i < S_KEEP || i > S_NEEDLE || rrm_deck_info(&d) < 0) return -1;
    return i == S_KEEP ? d.keep : i == S_BRAKE_MODE ? d.mode : i == S_BRAKE1 ? d.vsa[0] : i == S_BRAKE2 ? d.vsa[1] : d.needlelock;
}
EXPORT(studio_set) int studio_set(int i, int v)
{
    switch (i) {
    case S_FX_TYPE: return rrm_rrfx_set_type(v);
    case S_FX_ON: return rrm_rrfx_set_on(v);
    case S_BANK: return rrm_cfx_set_bank(v);
    case S_COLOR_ON: return rrm_cfx_set_on(v);
    case S_WAVE: return rrm_wave_set(v);
    case S_EXTRA: return rrm_beatx_set(v);
    case S_KEYS: return rrm_keys_set(v);
    case S_LEFT: return rrm_screen_set_playhead(v);
    case S_EQ: return rrm_mixer_set_eq(v);
    case S_FX_CHANNEL: return rrm_mixer_set_fx(v);
    case S_KEEP: return rrm_deck_set_keep(v);
    case S_BRAKE_MODE: return rrm_deck_set_mode(v);
    case S_BRAKE1: return rrm_deck_set_vsa(0, v);
    case S_BRAKE2: return rrm_deck_set_vsa(1, v);
    case S_NEEDLE: return rrm_deck_set_needlelock(v);
    case S_BROWSER: g_brw_mods = !!v; return 0;
    }
    return -1;
}
EXPORT(studio_rrfx_name) const char *studio_rrfx_name(int type) { return rrm_rrfx_name(type); }
