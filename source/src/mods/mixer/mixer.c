/* mixer.c -- XDJ-RR Mods mixer module (d40): DJM-600 style channel EQ, Beat FX on MIC / AUX,
 * mic peak log.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Settings:  mixer = on          (default off: nothing below runs)
 *            eqcurve = djm600    (default stock; the MODS menu > Mixer changes it for this boot)
 *            mic_peaks = on      (default off; the mic peak log)
 * Addresses: rr108.h "d40".
 *
 * 1. Channel EQ (UTILITY EQ CURVE = EQ). The stock EQ reads its three 256-step coefficient tables
 *    through two literal words in Equalizer::execute. We build our own tables at load (eq600.c):
 *    steps 0..130 copied from the stock tables (cut side and centre bit-exact stock), 131..255
 *    redrawn with the same shape and twice the stock dB (+6 -> +12 dB). DJM600 = the two words
 *    point at our tables; STOCK = the stock values back. execute reloads the words every block, so
 *    a change lands on the next block. No audio-thread code of ours; the isolator, the mic EQ and
 *    AUX (no EQ stage) are not touched. Nothing of Pioneer's is in the repo: the copy is made in RAM.
 * 2. Beat FX on MIC / AUX. The engine runs Beat FX on the mic (select 2) or AUX (select 6); only
 *    the panel switch handler refuses those values. SHIFT + moving the Beat FX channel switch to
 *    position 0 picks MIC, to position 1 AUX (the stock handler runs first; the positions' panel
 *    labels are *unconfirmed*, logged). Moving the switch without SHIFT is all stock. The menu line
 *    does the same (and SWITCH = back to the switch's own value). Readout "FX: MIC" / "FX: AUX".
 * 3. Mic peak log: the mic's TwoBandEqualizer execute is wrapped (stock first; only the mic has one,
 *    CODE: InputChannel ctor 0x77414) to keep the peaks of its input and output and the samples at
 *    or over 1.0 (full scale, *unconfirmed* at this point of the chain); the poll thread logs a line every
 *    2 s while the mic carries sound. Audio thread: no locks, no allocation, no log.
 */
#include "../../core/rrm.h"
#include "../../platform/input.h"
#include "../menu/menu.h"
#include "mixer.h"
#include "eq600.h"
#define logmsg rrm_log

static int g_running;                            /* init succeeded */

/* --------------------------------- small helpers ---------------------------------------- */
static int store_word(uint32_t addr, uint32_t w)
{
    volatile uint32_t *t = (volatile uint32_t *)(uintptr_t)addr;
    if (*t == w) return 0;
    uintptr_t pg = addr & ~0xfffu;
    if (mprotect((void *)pg, 4096, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) return -1;
    __atomic_store_n(t, w, __ATOMIC_SEQ_CST);
    __builtin___clear_cache((char *)t, (char *)(t + 1));
    mprotect((void *)pg, 4096, PROT_READ | PROT_EXEC);
    return 0;
}
static int word_is(uint32_t a, uint32_t w) { return *(const volatile uint32_t *)(uintptr_t)a == w; }
static float db_f(float a)                       /* 20 log10(a), a > 0; no libm */
{
    if (!(a > 1e-10f)) return -200.0f;
    union { float f; uint32_t u; } v = { a };
    int e = (int)((v.u >> 23) & 0xff) - 127;
    v.u = (v.u & 0x007fffffu) | 0x3f800000u;      /* m in [1, 2) */
    float m = v.f, z = (m - 1) / (m + 1), z2 = z * z;
    float ln = 2 * z * (1 + z2 * (1.0f / 3 + z2 * (1.0f / 5 + z2 * (1.0f / 7 + z2 / 9)))) + e * 0.69314718f;
    return ln * 8.6858896f;                      /* 20 / ln 10 */
}

/* ------------------------------------ 1. channel EQ --------------------------------------- */
static float g_hi[EQ_ROWS * 5] __attribute__((aligned(8)));
static float g_ml[2 * EQ_ROWS * 5] __attribute__((aligned(8)));   /* MID, then LOW at +0x1400 */
static int g_eq_ok, g_eq_on;
static pthread_mutex_t g_eqmx = PTHREAD_MUTEX_INITIALIZER;

static int eq_code_ok(void)
{
    return word_is(EQ_VT_EXEC, EQ_FN_EXEC) && word_is(EQ_LD_MID1, EQ_LD_MID1_W) && word_is(EQ_LD_MID2, EQ_LD_MID2_W) &&
           word_is(EQ_LD_HI1, EQ_LD_HI1_W) && word_is(EQ_LD_HI2, EQ_LD_HI2_W) &&
           word_is(EQ_ADD_LOW1, EQ_ADD_LOW_W) && word_is(EQ_ADD_LOW2, EQ_ADD_LOW_W) &&
           EQ_TAB_LOW == EQ_TAB_MID + EQ_LOW_OFF && sizeof g_hi == EQ_LOW_OFF;
}
static uint32_t ours_hi(void) { return (uint32_t)(uintptr_t)g_hi; }
static uint32_t ours_ml(void) { return (uint32_t)(uintptr_t)g_ml; }

static int eq_init(void)
{
    if (!eq_code_ok()) { logmsg("MIX_EQ_REFUSED Equalizer::execute not as expected -- EQ stock"); return -1; }
    if (!word_is(EQ_LIT_HI, EQ_TAB_HI) || !word_is(EQ_LIT_MIDLOW, EQ_TAB_MID)) {
        logmsg("MIX_EQ_REFUSED table words 0x%x / 0x%x not stock -- EQ stock",
               *(volatile uint32_t *)(uintptr_t)EQ_LIT_HI, *(volatile uint32_t *)(uintptr_t)EQ_LIT_MIDLOW);
        return -1;
    }
    static const char *const NM[3] = { "HI", "MID", "LOW" };
    const float *stock[3] = { (const float *)(uintptr_t)EQ_TAB_HI, (const float *)(uintptr_t)EQ_TAB_MID,
                              (const float *)(uintptr_t)EQ_TAB_LOW };
    float *out[3] = { g_hi, g_ml, g_ml + EQ_ROWS * 5 };
    for (int b = 0; b < 3; b++) {
        char why[128];
        if (eq600_build(b, stock[b], out[b], 2.0, why, sizeof why) != 0) {
            logmsg("MIX_EQ_REFUSED %s table: %s -- EQ stock", NM[b], why);
            return -1;
        }
    }
    g_eq_ok = 1;
    logmsg("MIX_EQ_READY tables built: HI %+.1f dB at 13 kHz, MID %+.1f dB at 1 kHz, LOW %+.1f dB at 70 Hz (full right; stock %+.1f / %+.1f / %+.1f); full left and centre stock",
           eq600_gain_db(g_hi + 255 * 5, 13000), eq600_gain_db(g_ml + 255 * 5, 1000), eq600_gain_db(g_ml + (256 + 255) * 5, 70),
           eq600_gain_db(stock[0] + 255 * 5, 13000), eq600_gain_db(stock[1] + 255 * 5, 1000), eq600_gain_db(stock[2] + 255 * 5, 70));
    return 0;
}

/* ---- 1b. ISOLATOR (d41): the same setting raises the ISOLATOR boost to +12 dB ----
 * Each deck's Isolator reads its gain table through its own pointer (+96); we point it at a table
 * built in RAM from the stock one (steps 0-131 copied: kill and centre bit-exact; above, each gain
 * squared = twice the stock dB). volumeConvert reads the pointer on every knob move and on every
 * UTILITY EQ CURVE change (CODE, rr108.h "d41"), so the boost follows the mode on its own. After a
 * switch the poll thread (within 250 ms) has the message thread run volumeConvert once more for each
 * active isolator with its stored knob values, so the knobs' current positions take the new table
 * without a knob move. Not from init: the library loads on a thread that is not the message thread.
 * The panel's knob moves most likely run on another thread (d40 log: panel handlers on a thread
 * other than the message thread; *unconfirmed* for the EQ knobs): if a knob moves during our call,
 * we read the band value again after it and call once more if it changed, so the last call carries
 * the newest value. */
#define ISO_MAX 8
static float g_iso_tab[ISO_ROWS] __attribute__((aligned(8)));
static void *g_iso_ch[ISO_MAX], *g_iso[ISO_MAX];
static int g_iso_n, g_iso_ok;
typedef void (*fn_volconv)(void *self, int band, float v);

static uint32_t ours_iso(void) { return (uint32_t)(uintptr_t)g_iso_tab; }
static int iso_code_ok(void)
{
    return word_is(ISO_SLOT_VOLCONV, ISO_FN_VOLCONV) && word_is(ISO_VOLCONV_LD, ISO_VOLCONV_LD_W) &&
           word_is(ISO_CVG_LD, ISO_CVG_LD_W) && word_is(ISO_TAB_STOCK + 4 * 254, ISO_TOP_W) &&
           word_is(ISO_TAB_STOCK + 4 * 255, ISO_TOP_W) && ISO_ROWS == ISO600_ROWS &&
           ISO_UNITY_FIRST == ISO600_UNITY_FIRST && ISO_UNITY_LAST == ISO600_UNITY_LAST;
}

static int iso_init(void)
{
    if (!iso_code_ok()) { logmsg("MIX_ISO_REFUSED Isolator code or gain table not as expected -- ISOLATOR stock"); return -1; }
    char why[128];
    if (iso600_build((const float *)(uintptr_t)ISO_TAB_STOCK, g_iso_tab, why, sizeof why) != 0) {
        logmsg("MIX_ISO_REFUSED gain table: %s -- ISOLATOR stock", why); return -1;
    }
    void *me = *(void **)(uintptr_t)A_ME_SINGLETON;
    if (!me) { logmsg("MIX_ISO_REFUSED no MixerEngine -- ISOLATOR stock"); return -1; }
    void **b = *(void ***)me, **e = *(void ***)((char *)me + 4);
    if (!b || e < b || e - b > 16) { logmsg("MIX_ISO_REFUSED mixer input list looks wrong -- ISOLATOR stock"); return -1; }
    int n = 0;
    for (void **p = b; p < e; p++) {
        if (!*p || U32(*p, 0) != MIXCH_VPTR) continue;                /* decks only (AUX runs no EQ) */
        void *iso = (void *)(uintptr_t)U32(*p, IC_ISO);
        if (!iso || U32(iso, 0) != ISO_VPTR || U32(iso, ISO_GAINTAB) != ISO_TAB_STOCK) {
            logmsg("MIX_ISO_REFUSED deck channel %d: isolator %p vptr 0x%x table 0x%x not stock -- ISOLATOR stock",
                   n, iso, iso ? U32(iso, 0) : 0, iso ? U32(iso, ISO_GAINTAB) : 0);
            return -1;
        }
        if (n == ISO_MAX) { logmsg("MIX_ISO_REFUSED more than %d deck channels -- ISOLATOR stock", ISO_MAX); return -1; }
        g_iso_ch[n] = *p; g_iso[n] = iso; n++;
    }
    if (!n) { logmsg("MIX_ISO_REFUSED no deck channel -- ISOLATOR stock"); return -1; }
    g_iso_n = n; g_iso_ok = 1;
    logmsg("MIX_ISO_READY %d deck isolators; gain table built: full right %+.1f dB (stock %+.1f), kill and centre stock",
           n, iso600_db(g_iso_tab[ISO_ROWS - 1]), iso600_db(((const float *)(uintptr_t)ISO_TAB_STOCK)[ISO_ROWS - 1]));
    return 0;
}

static volatile int g_iso_refreshed, g_iso_pending;
static void *msg_isorefresh(void *arg)            /* message thread */
{
    (void)arg;
    int k = 0;
    for (int i = 0; i < g_iso_n; i++) {
        void *iso = g_iso[i];
        uint32_t t = U32(iso, ISO_GAINTAB);
        if (U32(g_iso_ch[i], IC_EQ_ACTIVE) != (uint32_t)(uintptr_t)iso || U32(iso, 0) != ISO_VPTR ||
            (t != ISO_TAB_STOCK && t != ours_iso())) continue;
        for (int band = 0; band < 3; band++) {
            uint32_t u = U32(iso, ISO_VOL + 4 * band);
            for (int tries = 0; tries < 2; tries++) {
                float v;
                memcpy(&v, &u, 4);
                if (!(v >= 0.0f && v <= 1.0f)) break;                  /* never pass an odd value on */
                CALL(fn_volconv, ISO_FN_VOLCONV)(iso, band, v);
                uint32_t u2 = U32(iso, ISO_VOL + 4 * band);            /* a knob move meanwhile? */
                if (u2 == u) break;
                u = u2;
            }
        }
        k++;
    }
    g_iso_refreshed = k;
    return NULL;
}

/* Under g_eqmx. 0 = done. */
static int iso_set(int on)
{
    uint32_t want = on ? ours_iso() : ISO_TAB_STOCK;
    for (int i = 0; i < g_iso_n; i++) {
        uint32_t t = U32(g_iso[i], ISO_GAINTAB);
        if (U32(g_iso[i], 0) != ISO_VPTR || (t != ISO_TAB_STOCK && t != ours_iso())) {
            logmsg("MIX_ISO_REFUSED deck isolator %d changed by someone else (vptr 0x%x, table 0x%x) -- left alone",
                   i, U32(g_iso[i], 0), t);
            for (int j = 0; j < g_iso_n; j++)                          /* ours goes back to stock */
                if (U32(g_iso[j], 0) == ISO_VPTR && U32(g_iso[j], ISO_GAINTAB) == ours_iso()) {
                    __atomic_store_n((volatile uint32_t *)((char *)g_iso[j] + ISO_GAINTAB), ISO_TAB_STOCK, __ATOMIC_SEQ_CST);
                    logmsg("MIX_ISO deck isolator %d back on the stock table", j);
                    g_iso_pending = 1;
                }
            g_iso_ok = 0;
            return -1;
        }
    }
    for (int i = 0; i < g_iso_n; i++) __atomic_store_n((volatile uint32_t *)((char *)g_iso[i] + ISO_GAINTAB), want, __ATOMIC_SEQ_CST);
    g_iso_pending = 1;
    logmsg("MIX_ISO %s (%d deck isolators, table 0x%x)", on ? "DJM600: boost to +12 dB" : "STOCK", g_iso_n, want);
    return 0;
}

static void iso_poll(void)                       /* poll thread */
{
    if (!g_iso_pending) return;
    g_iso_pending = 0;
    void *mm = *(void **)(uintptr_t)A_MM_INSTANCE;
    if (!mm) { logmsg("MIX_ISO_KNOBS no message thread -- the new table applies at the next knob move"); return; }
    g_iso_refreshed = -1;
    CALL(fn_callonmsg, A_MM_CALLONMSG)(mm, msg_isorefresh, NULL);   /* waits for the message thread; no lock held */
    int k = g_iso_refreshed;
    if (k < 0) logmsg("MIX_ISO_KNOBS the message thread did not run the re-read -- the table applies at the next knob move");
    else logmsg("MIX_ISO_KNOBS %d of %d deck isolators re-read the knobs (only those active on a known table)", k, g_iso_n);
}

int rrm_mixer_set_eq(int on)
{
    if (!g_running || (!g_eq_ok && !g_iso_ok)) return -1;
    on = on ? 1 : 0;
    pthread_mutex_lock(&g_eqmx);
    int rc = 0, done = 0;
    if (g_eq_ok) {
        uint32_t hi = on ? ours_hi() : EQ_TAB_HI, ml = on ? ours_ml() : EQ_TAB_MID;
        uint32_t ch = *(volatile uint32_t *)(uintptr_t)EQ_LIT_HI, cm = *(volatile uint32_t *)(uintptr_t)EQ_LIT_MIDLOW;
        if ((ch != EQ_TAB_HI && ch != ours_hi()) || (cm != EQ_TAB_MID && cm != ours_ml())) {
            logmsg("MIX_EQ_REFUSED table words changed by someone else (0x%x / 0x%x) -- left alone", ch, cm);
            g_eq_ok = 0; rc = -1;
        } else if (store_word(EQ_LIT_MIDLOW, ml) != 0 || store_word(EQ_LIT_HI, hi) != 0) {
            int er = errno;
            store_word(EQ_LIT_MIDLOW, EQ_TAB_MID); store_word(EQ_LIT_HI, EQ_TAB_HI);   /* all-or-nothing */
            uint32_t h2 = *(volatile uint32_t *)(uintptr_t)EQ_LIT_HI, m2 = *(volatile uint32_t *)(uintptr_t)EQ_LIT_MIDLOW;
            logmsg("MIX_EQ_REFUSED mprotect errno %d -- words now 0x%x / 0x%x (%s)", er, h2, m2,
                   h2 == EQ_TAB_HI && m2 == EQ_TAB_MID ? "stock" : "NOT STOCK");
            g_eq_ok = 0; rc = -1;
        } else {
            done = 1;
            logmsg("MIX_EQ %s (HI 0x%x, MID+LOW 0x%x)", on ? "DJM600: boost to +12 dB" : "STOCK", hi, ml);
        }
    }
    if (g_iso_ok) { if (iso_set(on) == 0) done = 1; else rc = -1; }
    if (done) g_eq_on = on;
    pthread_mutex_unlock(&g_eqmx);
    return rc;
}

/* ------------------------------------ 2. Beat FX on MIC / AUX ------------------------------ */
typedef int  (*fn_bfxch)(void *mi, int sw);
typedef void (*fn_setsel)(void *dj, int sel);
typedef int  (*fn_getsel)(void *dj);
static int g_fx_ok;
static volatile int g_shift[3];
static volatile unsigned g_fx_bad;

static void *find_mi(void)
{
    void *mgr = *(void **)(uintptr_t)(A_UIOBJMGR_HOLDER + 0x110);
    if (!mgr) return NULL;
    void *mixer = *(void **)((char *)mgr + 0xe4);
    if (!mixer) return NULL;
    void *mi = *(void **)((char *)mixer + 0xa0);
    return mi && *(uint32_t *)mi == MSI_VPTR ? mi : NULL;
}
static int get_sel(void)
{
    void *dj = rrm_dj();
    return dj ? CALL(fn_getsel, A_DJ_GETBFXSEL)(dj) : -1;
}
static int sel_to_fx(int sel) { return sel == BFXSEL_MIC ? MIX_FX_MIC : sel == BFXSEL_AUX ? MIX_FX_AUX : MIX_FX_SWITCH; }
const char *rrm_mixer_fx_name(int w) { return w == MIX_FX_MIC ? "MIC" : w == MIX_FX_AUX ? "AUX" : "SWITCH"; }

/* d41: the engine takes a select later (CODE: BeatEffectManager::setBeatEffectSelectChannel 0x6abdc
 * stores the request at +4; getBeatEffectSelectChannel 0x6abd4 reads +0; operateBeatEffect copies
 * +4 to +0 when a fade ends, 0x6b954-0x6b968, in the audio path and only while the selected
 * channel's update runs it). How long that takes: *unconfirmed* (d40 run 1: taken within 1.4 s).
 * So nothing reads the select back right after setting it: the log says what was asked; the poll
 * thread looks every 250 ms and logs one MIX_FX_CHECK line when the engine reports the value
 * ("taken within N ms"), or NOT TAKEN after 3 s. Until then rrm_mixer_info reports the value
 * asked (the menu steps from it). */
#define FX_CHECK_MS  250
#define FX_GIVEUP_MS 3000
static volatile int g_ask = -1;                  /* last select asked by us or by the stock switch */
static volatile long g_ask_at;                   /* when; 0 = no check pending                     */
static void ask_note(int sel) { g_ask = sel; __atomic_store_n(&g_ask_at, rrm_now_ms(), __ATOMIC_SEQ_CST); }
static int cur_sel(void)                          /* the asked value while its check is pending */
{
    return g_ask_at && g_ask >= 0 ? g_ask : get_sel();
}

/* Engine select on the calling thread (the stock handler's thread, or the message thread). */
static int apply_fx(int which, const char *why)
{
    void *dj = rrm_dj(), *mi = find_mi();
    if (!dj) return -1;
    int sel;
    if (which == MIX_FX_MIC) sel = BFXSEL_MIC;
    else if (which == MIX_FX_AUX) sel = BFXSEL_AUX;
    else {                                        /* back to what the switch chose */
        sel = mi ? (int)U32(mi, MSI_BFXCH) : -1;
        if (sel != 0 && sel != 1 && sel != 5) { logmsg("MIX_FX SWITCH refused: switch value %d unknown", sel); return -1; }
    }
    int was = cur_sel();
    CALL(fn_setsel, A_DJ_SETBFXSEL)(dj, sel);
    ask_note(sel);
    logmsg("MIX_FX %s: Beat FX select asked %d (was %d)", why, sel, was);
    if (which != MIX_FX_SWITCH) rrm_menu_readout_text(which == MIX_FX_MIC ? "FX: MIC" : "FX: AUX");
    return 0;
}

static int g_last_sw = -1;                       /* last switch value seen (log on change only) */
static int h_bfxch(void *mi, int sw)
{
    int was = cur_sel();
    int r = CALL(fn_bfxch, MSI_ORIG_BFXCH)(mi, sw);           /* stock first, always */
    if (!mi || *(uint32_t *)mi != MSI_VPTR) { g_fx_bad++; return r; }
    int shift = g_shift[1] || g_shift[2];
    if (shift && (sw == 0 || sw == 1)) apply_fx(sw == 0 ? MIX_FX_MIC : MIX_FX_AUX, sw == 0 ? "SHIFT + switch 0" : "SHIFT + switch 1");
    else {
        if ((sw == 0 || sw == 1 || sw == 5) && (sw != g_last_sw || shift || sel_to_fx(was) != MIX_FX_SWITCH))
            ask_note(sw);                         /* stock accepted it (CODE: 0, 1, 5 only); a repeat is not a new ask */
        if (sw != g_last_sw || shift || sel_to_fx(was) != MIX_FX_SWITCH)   /* the handler may be called again with the same value */
            logmsg("MIX_FX switch %d%s: stock (Beat FX select was %d)", sw, shift ? " with SHIFT" : "", was);
    }
    g_last_sw = sw;
    return r;
}

static void fx_check(void)                       /* poll thread, every 250 ms */
{
    long at = g_ask_at;
    if (!at) return;
    long age = rrm_now_ms() - at;
    if (age < FX_CHECK_MS) return;
    int asked = g_ask, now = get_sel();
    if (now != asked && age < FX_GIVEUP_MS) return;                    /* not yet: look again */
    if (!__atomic_compare_exchange_n(&g_ask_at, &at, 0L, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) return;   /* asked again meanwhile */
    if (now == asked) logmsg("MIX_FX_CHECK Beat FX select %d taken within %ld ms", asked, age);
    else logmsg("MIX_FX_CHECK Beat FX select now %d (asked %d) NOT TAKEN after %ld ms", now, asked, age);
}

static int mix_key(unsigned id, unsigned ch, unsigned op, const uint8_t *key)
{
    (void)key;
    if (id == RRP_KEY_SHIFT) rrp_shift_track(g_shift, ch, op);
    return 0;                                     /* never held back */
}

static volatile int g_setfx_rc;
static void *msg_setfx(void *arg) { g_setfx_rc = apply_fx((int)(intptr_t)arg, "menu"); return NULL; }
int rrm_mixer_set_fx(int which)
{
    if (!g_running || !g_fx_ok || which < MIX_FX_SWITCH || which > MIX_FX_AUX) return -1;
    void *mm = *(void **)(uintptr_t)A_MM_INSTANCE;
    if (!mm) return -1;
    g_setfx_rc = -1;
    CALL(fn_callonmsg, A_MM_CALLONMSG)(mm, msg_setfx, (void *)(intptr_t)which);   /* waits for the message thread */
    return g_setfx_rc;
}

static int fx_init(void)
{
    if (!word_is(A_DJ_SETBFXSEL + 8, BFXSEL_W2) || !word_is(A_DJ_SETBFXSEL + 12, BFXSEL_W3) ||
        !word_is(A_DJ_GETBFXSEL + 8, GETBFXSEL_W2) || !word_is(A_DJ_GETBFXSEL + 12, GETBFXSEL_W3)) {
        logmsg("MIX_FX_REFUSED engine calls not stock -- Beat FX channel stock"); return -1;
    }
    if (!rrm_dj()) { logmsg("MIX_FX_REFUSED no DjEngineIF -- Beat FX channel stock"); return -1; }
    if (rrm_onkey_install() != 0) { logmsg("MIX_FX_REFUSED KeyManager::onKey not stock -- Beat FX channel stock"); return -1; }
    rrm_patch p = { MSI_SLOT_BFXCH, MSI_ORIG_BFXCH, (void *)h_bfxch, "MasterInnards::onEv_BeatEffectCh" };
    if (rrm_patch_all(&p, 1) != 0) { logmsg("MIX_FX_REFUSED switch handler not stock -- Beat FX channel stock"); return -1; }
    rrm_onkey_subscribe(mix_key);
    g_fx_ok = 1;
    void *mi = find_mi();
    logmsg("MIX_FX_READY SHIFT + Beat FX channel switch to position 0 = MIC, 1 = AUX; now select %d, switch %d",
           get_sel(), mi ? (int)U32(mi, MSI_BFXCH) : -1);
    return 0;
}

/* ------------------------------------ 3. mic peaks ----------------------------------------- */
typedef void (*fn_exec)(void *self, const float *in, float *out, int n);
typedef uint32_t (*fn_geteq)(void *dj, int ch, int band);
typedef int (*fn_getvalid)(void *dj, int ch);
static int g_pk_ok;
static volatile float g_pk_in, g_pk_out;
static volatile unsigned g_ov_in, g_ov_out, g_pk_blocks, g_pk_odd;
static volatile int g_pk_reset;

static void h_tbeq(void *self, const float *in, float *out, int n)
{
    if (!self || *(uint32_t *)self != TBEQ_VPTR || !in || !out || n <= 0 || n > 8192) {
        g_pk_odd++;
        CALL(fn_exec, TBEQ_ORIG_EXEC)(self, in, out, n);
        return;
    }
    if (g_pk_reset) { g_pk_in = g_pk_out = 0; g_ov_in = g_ov_out = 0; g_pk_blocks = 0; g_pk_reset = 0; }
    float pi = g_pk_in, po = g_pk_out;
    unsigned oi = 0, oo = 0;
    for (int i = 0; i < 2 * n; i++) { float a = in[i] < 0 ? -in[i] : in[i]; if (a > pi) pi = a; if (a >= 1.0f) oi++; }
    CALL(fn_exec, TBEQ_ORIG_EXEC)(self, in, out, n);
    for (int i = 0; i < 2 * n; i++) { float a = out[i] < 0 ? -out[i] : out[i]; if (a > po) po = a; if (a >= 1.0f) oo++; }
    g_pk_in = pi; g_pk_out = po; g_ov_in += oi; g_ov_out += oo; g_pk_blocks++;
}

static int pk_init(void)
{
    rrm_patch p = { TBEQ_SLOT_EXEC, TBEQ_ORIG_EXEC, (void *)h_tbeq, "TwoBandEqualizer::execute (mic EQ)" };
    if (rrm_patch_all(&p, 1) != 0) { logmsg("MIX_PEAK_REFUSED mic EQ vtable not stock -- no mic peak log"); return -1; }
    g_pk_ok = 1;
    logmsg("MIX_PEAK_READY mic EQ input / output peaks every 2 s while the mic carries sound (above -50 dBFS); dBFS and over: 1.0 = full scale (unconfirmed at this point of the chain)");
    return 0;
}

static void pk_poll(void)
{
    static long last;
    static unsigned lines;
    static float run_in, run_out;
    static unsigned run_oi, run_oo, run_s;
    long now = rrm_now_ms(), every = lines < 300 ? 2000 : 10000;
    if (now - last < every) return;
    last = now;
    /* reset still pending = no mic EQ block since the last poll (mic channel not running) */
    int fresh = !g_pk_reset;
    float pi = fresh ? g_pk_in : 0, po = fresh ? g_pk_out : 0;
    unsigned oi = fresh ? g_ov_in : 0, oo = fresh ? g_ov_out : 0, bl = fresh ? g_pk_blocks : 0;
    g_pk_reset = 1;
    if (pi > 0.00316f) {                          /* -50 dBFS */
        void *dj = rrm_dj();
        float e[3] = { -1, -1, -1 }; int st = -1;
        if (dj) {
            for (int b = 0; b < 3; b++) { uint32_t u = CALL(fn_geteq, DJIF_GETEQ)(dj, DJ_CH_MIC, b); memcpy(&e[b], &u, 4); }
            st = CALL(fn_getvalid, DJIF_GETVALID)(dj, DJ_CH_MIC);
        }
        lines++;
        logmsg("MIC_PEAK in %.1f dBFS out %.1f dBFS, over in %u out %u (%u blocks); mic EQ bands 0/1/2 %.3f %.3f %.3f; mic %d%s",
               (double)db_f(pi), (double)db_f(po), oi, oo, bl, (double)e[0], (double)e[1], (double)e[2], st,
               lines == 300 ? " (from now on every 10 s)" : "");
        if (pi > run_in) run_in = pi;
        if (po > run_out) run_out = po;
        run_oi += oi; run_oo += oo; run_s += (unsigned)(every / 1000);
    } else if (run_s) {                           /* the mic went quiet: one summary */
        logmsg("MIC_PEAK_RUN %u s: max in %.1f dBFS out %.1f dBFS, over in %u out %u",
               run_s, (double)db_f(run_in), (double)db_f(run_out), run_oi, run_oo);
        run_in = run_out = 0; run_oi = run_oo = run_s = 0;
    }
    if (g_pk_odd) { logmsg("MIC_PEAK_ODD %u calls with an unexpected object or size (passed to stock)", g_pk_odd); g_pk_odd = 0; }
}

/* ------------------------------------ module ------------------------------------------------ */
int rrm_mixer_info(int *eq, int *fx)
{
    if (!g_running) return -1;
    if (eq) *eq = g_eq_ok || g_iso_ok ? g_eq_on : -1;
    if (fx) *fx = g_fx_ok ? sel_to_fx(cur_sel()) : -1;
    return 0;
}

static int mixer_init(void)
{
    char v[16];
    int want_eq = rrm_cfg("eqcurve", v, sizeof v) && !strcmp(v, "djm600");
    int e = eq_init(), i = iso_init(), f = fx_init(), p = rrm_cfg_on("mic_peaks", 0) ? pk_init() : 1;
    if (e != 0 && i != 0 && f != 0 && p != 0) { logmsg("MIX_REFUSED nothing installed"); return -1; }
    g_running = 1;
    if ((e == 0 || i == 0) && want_eq) rrm_mixer_set_eq(1);
    logmsg("MIX_READY EQ %s, ISOLATOR %s, Beat FX channel %s, mic peak log %s", e ? "refused" : g_eq_on ? "DJM600" : "STOCK",
           i ? "refused" : g_eq_on ? "DJM600" : "STOCK", f ? "refused" : "ready", p == 0 ? "on" : p < 0 ? "refused" : "off");
    return 0;
}

static void mixer_poll(void)
{
    static unsigned last_bad;
    if (g_pk_ok) pk_poll();
    if (g_fx_ok) fx_check();
    if (g_iso_n) iso_poll();                     /* also after a refusal put a table back */
    if (g_fx_bad != last_bad) { logmsg("MIX_FX_ODD %u switch events on an unexpected object (stock ran)", g_fx_bad); last_bad = g_fx_bad; }
}

const rrm_module rrm_mod_mixer = { "mixer", 0, mixer_init, mixer_poll, 0 };
