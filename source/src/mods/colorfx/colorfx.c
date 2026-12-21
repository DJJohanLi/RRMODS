/* colorfx.c -- Color FX module of XDJ-RR Mods: new Sound Color FX in stock slots.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Effects: crush, sweep, space, noiseplus, pitchplus, jet, gatecomp, filterecho (d24),
 * tremolo, zip, classicsweep, vowel (d25, bank 4), in
 * stock Color FX slots of the deck channels (names: whole words, any case).
 * Setting:  colorfx = crush pitch, sweep noise      (effect [button], ...) = bank 1
 *           colorfx = off                           (default: stock)
 *           colorfx = stock                         (bank 1 all stock)
 *           colorfx_bank2 / _bank3 / _bank4 = ...    (banks; hold a Color FX button
 *                                                    1 s to switch, see "banks")
 * Changing the setting and re-inserting the stick takes effect at once.
 * The dynamic module: it is always loaded, and acts only on its setting.
 *
 * How the engine uses Color FX (firmware 1.08):
 *   MixerEngine::_singletonInstance -> MixerEngine; +0/+4 = vector<InputChannel*>
 *   holding subclasses: MixerChannel (one per deck, id = deck index), MicChannel,
 *   AuxChannel, UsbChannel. Only MixerChannels are touched.
 *   InputChannel +40 = active SoundColorFx*, executed on the audio thread.
 *   InputChannel +44..+60 = the 5 objects, engine type 0..4:
 *     0 Off  1 Filter  2 Noise  3 DubEcho  4 Pitch   (+44 +48 +52 +56 +60)
 *   Selecting type t (audio thread, switchNextSoundColorFx): copies sampling
 *   rate, block size, COLOR and parameter from the old object into slot[t],
 *   calls slot[t]->initialize() and makes it active. So a pointer stored into
 *   slot[t] takes effect the next time that button is pressed.
 *
 * SAFETY: RAM-only; one aligned pointer store per channel. Before any store,
 * every channel's InputChannel vptr and all 5 slot vptrs must be stock
 * (all-or-nothing). Our objects are never freed, so a channel that is still
 * playing one after a revert keeps a valid object until its button changes.
 * initialize() and execute() never allocate, lock or log.
 */
#include "../../core/rrm.h"
#include "../colorfx/colorfx.h"
#include "../fxeq/fxeq.h"
#include "../param/param.h"
#include "cfx_dsp.h"
#include "../../platform/decks.h"
#define logmsg rrm_log
#define now_ms rrm_now_ms

#define IC_ID            20            /* InputChannel::getId()                        */
#define IC_ACTIVE        40            /* active SoundColorFx*                          */
#define IC_SLOTS         44            /* 5 x SoundColorFx*                             */
#define IC_CUR_TYPE      64            /* type running (audio thread)                  */
#define IC_NEXT_TYPE     68            /* type selected (setSoundColorFxType)          */
#define CFX_NSLOT        5
static const uint32_t CFX_STOCK_VPTR[CFX_NSLOT] = {
    CFX_VPTR_OFF, CFX_VPTR_FILTER, CFX_VPTR_NOISE, CFX_VPTR_DUBECHO, CFX_VPTR_PITCH };   /* vtable + 8 */
static const char *const CFX_SLOTNAME[CFX_NSLOT] = { "off", "filter", "noise", "dubecho", "pitch" };


#define CFX_MAXCH        4
#define CFX_MAXOBJ       160           /* objects are never freed; cap re-installs       */
#define CFX_MAXMEM       (8u << 20)    /* delay memory, never freed either: 8 MB in all  */
#define CFX_MEM_FS       48000.0f      /* memory sized for at least this rate            */

enum { CFXK_CRUSH = 1, CFXK_SWEEP, CFXK_SPACE, CFXK_NOISEP, CFXK_PITCHP, CFXK_JET, CFXK_GCOMP, CFXK_FECHO,
       CFXK_TREM, CFXK_ZIP, CFXK_CSWEEP, CFXK_VOWEL, CFXK_N };
/* setting names (whole words, any case; none is another's prefix-word or a slot name) */
static const char *const CFX_KINDNAME[CFXK_N] = { "?", "CRUSH", "SWEEP", "SPACE", "NOISEPLUS", "PITCHPLUS",
                                                  "JET", "GATECOMP", "FILTERECHO", "TREMOLO", "ZIP", "CLASSICSWEEP", "VOWEL" };
/* default button: 1 filter, 2 noise, 3 dubecho, 4 pitch (d24 banks 2-3 layout; d25 bank 4) */
static const int CFX_KIND_DEFSLOT[CFXK_N] = { 0, 4, 2, 3, 2, 4, 1, 1, 3, 3, 4, 2, 1 };

/* Same layout as a stock SoundColorFx for the first 32 bytes. */
typedef struct cfx_obj {
    const uint32_t *vptr;     /* +0                                        */
    int32_t  fs;              /* +4  AbstractEffector: sampling rate (Hz)   */
    float    inv_fs;          /* +8                                         */
    int32_t  nsamples;        /* +12 block size                             */
    float    color;           /* +16 SoundColorFx: COLOR 0..1 (0.5 centre)  */
    float    param;           /* +20                                        */
    int32_t  status;          /* +24 1 = no on/off handshake (like Off)     */
    int32_t  r28;             /* +28                                        */
    /* ---- RRFX ---- */
    int      kind, ch;
    union { cfx_crush crush; cfx_sweep sweep; cfx_space space; cfx_noise noise;
            cfx_pitch pitch; cfx_jet jet; cfx_gcomp gcomp; cfx_fecho fecho;
            cfx_trem trem; cfx_zip zip; cfx_csweep csweep; cfx_vowel vowel; } u;
    float   *mem;              /* delay memory (calloc at install, never freed)  */
    int      memcap;           /* floats                                         */
    const volatile float *trim;   /* Noise+: the channel's TRIM value (NULL = TRIM centre) */
    volatile float bpm;        /* Filter Echo, Gate/Comp, Sweep (d25 bank 4: Tremolo, Zip): deck BPM from the poll thread (0 = none yet) */
    /* audio-thread statistics (single writer; read by the poll thread) */
    volatile uint32_t blocks, frames, inits, max_us;
    volatile uint32_t timed;   /* blocks with the clock on: one in CFX_TIME_EVERY, ns and max_us are theirs */
    uint32_t until;            /* audio thread: blocks until the next timed one */
    volatile uint64_t ns;
    volatile int32_t nmin, nmax;
    uint32_t last_blocks, last_frames, last_timed;  /* poll thread only */
    uint64_t last_ns;
} cfx_obj;

_Static_assert(offsetof(cfx_obj, fs) == 4 && offsetof(cfx_obj, nsamples) == 12 &&
               offsetof(cfx_obj, color) == 16 && offsetof(cfx_obj, status) == 24 &&
               offsetof(cfx_obj, kind) == 32, "cfx_obj must start like SoundColorFx");

/* The clock is a raw system call, twice per block and deck. One block in 17 is enough for the CFX_CPU line
 * (about 200 of 3,445 blocks in 5 s at 64 frames); 17 is odd, so that the timed blocks do not keep step
 * with work done every 2nd, 4th ... block. */
#define CFX_TIME_EVERY 17
static int64_t cfx_now_ns(void)
{
    struct { int32_t sec, nsec; } ts = {0, 0};
    syscall(263, 1 /* CLOCK_MONOTONIC */, &ts);
    return (int64_t)ts.sec * 1000000000LL + ts.nsec;
}

/* ---- the 12 virtual methods (ARM C++ ABI: this in r0; dtors return this) ---- */
static cfx_obj *cfx_m_dtor(cfx_obj *o) { return o; }
static cfx_obj *cfx_m_deldtor(cfx_obj *o) { return o; }        /* never free: static use */
static float cfx_safe_fs(const cfx_obj *o) { return (o->fs >= 8000 && o->fs <= 192000) ? (float)o->fs : 44100.0f; }
/* Noise+: stock's TRIM gain, DigitalTrimCurve[(unsigned)((0.5 + v*1023) / 4)] (CODE, rbp 0x9f68c) */
static float cfx_trim_gain(const cfx_obj *o)
{
    if (!o->trim) return CFX_NOISE_TRIM0;
    float v = *o->trim;
    if (!(v >= 0.0f && v <= 1.0f)) return CFX_NOISE_TRIM0;
    unsigned i = (unsigned)((0.5f + v * 1023.0f) * 0.25f);
    return ((const float *)(uintptr_t)A_TRIM_CURVE)[i > 255 ? 255 : i];
}
/* Delay memory (floats) each kind needs at rate fs; 0 = none. */
static int cfx_kind_floats(int kind, float fs)
{
    if (kind == CFXK_SPACE)  return cfx_space_floats(fs);
    if (kind == CFXK_PITCHP) return cfx_pitch_floats(fs);
    if (kind == CFXK_JET)    return cfx_jet_floats(fs);
    if (kind == CFXK_FECHO)  return cfx_fecho_floats(fs);
    if (kind == CFXK_ZIP)    return cfx_zip_floats(fs);
    return 0;
}
static void cfx_m_initialize(cfx_obj *o)
{
    float p = rrm_param_amount(), fs = cfx_safe_fs(o);   /* PARAMETER (d23): start where the knob is */
    switch (o->kind) {
    case CFXK_CRUSH:  cfx_crush_init(&o->u.crush, fs, o->color); cfx_crush_param(&o->u.crush, p, 1); break;
    case CFXK_SWEEP:  cfx_sweep_init(&o->u.sweep, fs, o->color); cfx_sweep_bpm(&o->u.sweep, o->bpm); cfx_sweep_param(&o->u.sweep, p, 1); break;
    case CFXK_SPACE:  cfx_space_init(&o->u.space, fs, o->color, o->mem, o->memcap); cfx_space_param(&o->u.space, p, 1); break;
    case CFXK_NOISEP: cfx_noise_init(&o->u.noise, fs, o->color); cfx_noise_trim(&o->u.noise, cfx_trim_gain(o));
                      cfx_noise_param(&o->u.noise, p, 1); break;
    case CFXK_PITCHP: cfx_pitch_init(&o->u.pitch, fs, o->color, o->mem, o->memcap); cfx_pitch_param(&o->u.pitch, p, 1); break;
    case CFXK_JET:    cfx_jet_init(&o->u.jet, fs, o->color, o->mem, o->memcap); cfx_jet_param(&o->u.jet, p, 1); break;
    case CFXK_GCOMP:  cfx_gcomp_init(&o->u.gcomp, fs, o->color); cfx_gcomp_bpm(&o->u.gcomp, o->bpm);
                      cfx_gcomp_param(&o->u.gcomp, p, 1); break;
    case CFXK_FECHO:  cfx_fecho_init(&o->u.fecho, fs, o->color, o->mem, o->memcap); cfx_fecho_bpm(&o->u.fecho, o->bpm);
                      cfx_fecho_param(&o->u.fecho, p, 1); break;
    case CFXK_TREM:   cfx_trem_init(&o->u.trem, fs, o->color); cfx_trem_bpm(&o->u.trem, o->bpm); cfx_trem_param(&o->u.trem, p, 1); break;
    case CFXK_ZIP:    cfx_zip_init(&o->u.zip, fs, o->color, o->mem, o->memcap); cfx_zip_bpm(&o->u.zip, o->bpm);
                      cfx_zip_param(&o->u.zip, p, 1); break;
    case CFXK_CSWEEP: cfx_csweep_init(&o->u.csweep, fs, o->color); cfx_csweep_param(&o->u.csweep, p, 1); break;
    case CFXK_VOWEL:  cfx_vowel_init(&o->u.vowel, fs, o->color); cfx_vowel_param(&o->u.vowel, p, 1); break;
    }
    o->inits++;
}
static void cfx_m_execute(cfx_obj *o, const float *in, float *out, int n)
{
    if (n <= 0) return;
    int timed = o->until == 0;                       /* also the first block */
    int64_t t0 = timed ? cfx_now_ns() : 0;
    o->until = timed ? CFX_TIME_EVERY - 1 : o->until - 1;
    float p = rrm_param_amount(), c = o->color;      /* PARAMETER (AUX knob, switch OFF); COLOR as stored */
    switch (o->kind) {
    case CFXK_CRUSH:  cfx_crush_set(&o->u.crush, c); cfx_crush_param(&o->u.crush, p, 0); cfx_crush_process(&o->u.crush, in, out, n); break;
    case CFXK_SWEEP:  cfx_sweep_set(&o->u.sweep, c); cfx_sweep_bpm(&o->u.sweep, o->bpm);
                      cfx_sweep_param(&o->u.sweep, p, 0); cfx_sweep_process(&o->u.sweep, in, out, n); break;
    case CFXK_SPACE:  cfx_space_set(&o->u.space, c); cfx_space_param(&o->u.space, p, 0); cfx_space_process(&o->u.space, in, out, n); break;
    case CFXK_NOISEP: cfx_noise_set(&o->u.noise, c); cfx_noise_trim(&o->u.noise, cfx_trim_gain(o));
                      cfx_noise_param(&o->u.noise, p, 0); cfx_noise_process(&o->u.noise, in, out, n); break;
    case CFXK_PITCHP: cfx_pitch_set(&o->u.pitch, c); cfx_pitch_param(&o->u.pitch, p, 0); cfx_pitch_process(&o->u.pitch, in, out, n); break;
    case CFXK_JET:    cfx_jet_set(&o->u.jet, c); cfx_jet_param(&o->u.jet, p, 0); cfx_jet_process(&o->u.jet, in, out, n); break;
    case CFXK_GCOMP:  cfx_gcomp_set(&o->u.gcomp, c); cfx_gcomp_bpm(&o->u.gcomp, o->bpm);
                      cfx_gcomp_param(&o->u.gcomp, p, 0); cfx_gcomp_process(&o->u.gcomp, in, out, n); break;
    case CFXK_FECHO:  cfx_fecho_set(&o->u.fecho, c); cfx_fecho_bpm(&o->u.fecho, o->bpm);
                      cfx_fecho_param(&o->u.fecho, p, 0); cfx_fecho_process(&o->u.fecho, in, out, n); break;
    case CFXK_TREM:   cfx_trem_set(&o->u.trem, c); cfx_trem_bpm(&o->u.trem, o->bpm);
                      cfx_trem_param(&o->u.trem, p, 0); cfx_trem_process(&o->u.trem, in, out, n); break;
    case CFXK_ZIP:    cfx_zip_set(&o->u.zip, c); cfx_zip_bpm(&o->u.zip, o->bpm);
                      cfx_zip_param(&o->u.zip, p, 0); cfx_zip_process(&o->u.zip, in, out, n); break;
    case CFXK_CSWEEP: cfx_csweep_set(&o->u.csweep, c); cfx_csweep_param(&o->u.csweep, p, 0); cfx_csweep_process(&o->u.csweep, in, out, n); break;
    case CFXK_VOWEL:  cfx_vowel_set(&o->u.vowel, c); cfx_vowel_param(&o->u.vowel, p, 0); cfx_vowel_process(&o->u.vowel, in, out, n); break;
    default:          memmove(out, in, (size_t)n * 2 * sizeof(float));
    }
    if (o->kind && in != out) rrm_fxeq_apply(o, in, out, n);   /* FX EQ (mic knobs, mic OFF) */
    if (timed) {
        int64_t dt = cfx_now_ns() - t0;
        if (dt < 0) dt = 0;
        o->ns += (uint64_t)dt;
        uint32_t us = (uint32_t)(dt / 1000);
        if (us > o->max_us) o->max_us = us;
        o->timed++;
    }
    if (o->blocks == 0 || n < o->nmin) o->nmin = n;
    if (n > o->nmax) o->nmax = n;
    o->frames += (uint32_t)n;
    o->blocks++;
}
static void cfx_m_noop(cfx_obj *o) { (void)o; }               /* changeColorValue/Parameter */
static int  cfx_m_true(cfx_obj *o) { (void)o; return 1; }     /* changeCfxStatus_On/Off   */

/* [-2] offset-to-top, [-1] typeinfo, then the 12 slots in stock order. */
static uint32_t g_cfx_vt[14];
static void cfx_vt_build(void)
{
    g_cfx_vt[0]  = 0;
    g_cfx_vt[1]  = A_TI_SCFX;
    g_cfx_vt[2]  = (uint32_t)(uintptr_t)cfx_m_dtor;       /* [0]  ~D1                    */
    g_cfx_vt[3]  = (uint32_t)(uintptr_t)cfx_m_deldtor;    /* [1]  ~D0                    */
    g_cfx_vt[4]  = (uint32_t)(uintptr_t)cfx_m_execute;    /* [2]  execute(in,out,n)      */
    g_cfx_vt[5]  = A_SCFX_ADJUST;                         /* [3]  adjustParameter (stock) */
    g_cfx_vt[6]  = A_AE_GETSR;                            /* [4]  getSamplingRate        */
    g_cfx_vt[7]  = A_AE_GETNS;                            /* [5]  getNumSamples          */
    g_cfx_vt[8]  = A_AE_GETINVSR;                         /* [6]  getInverseSamplingRate */
    g_cfx_vt[9]  = (uint32_t)(uintptr_t)cfx_m_initialize; /* [7]  initialize             */
    g_cfx_vt[10] = (uint32_t)(uintptr_t)cfx_m_noop;       /* [8]  changeColorValue       */
    g_cfx_vt[11] = (uint32_t)(uintptr_t)cfx_m_noop;       /* [9]  changeColorParameter   */
    g_cfx_vt[12] = (uint32_t)(uintptr_t)cfx_m_true;       /* [10] changeCfxStatus_On     */
    g_cfx_vt[13] = (uint32_t)(uintptr_t)cfx_m_true;       /* [11] changeCfxStatus_Off    */
}

/* ------------------------------ install state ----------------------------- */
#define CFX_NBANK 4
static struct {
    int n;                             /* channels installed on (0 = nothing)          */
    void *ic[CFX_MAXCH];
    int kind[CFX_NBANK][CFX_NSLOT];    /* per bank and slot: 0 = stock, else ours      */
    cfx_obj *obj[CFX_NBANK][CFX_MAXCH][CFX_NSLOT];
    uint32_t orig[CFX_MAXCH][CFX_NSLOT];
    int bank;                          /* 0..3 = bank 1..4 currently in the slots      */
    int banks_on;                      /* hold gesture active (a colorfx_bankN is set)  */
    int paused;                        /* switched off from the MODS menu: stock in slots */
    int last_type[CFX_MAXCH], last_active[CFX_MAXCH];
    long last_cpu_ms;
    int objs_used;
    cfx_obj *all[CFX_MAXOBJ];          /* every object ever created (never freed)      */
    size_t mem_used;                   /* delay memory ever allocated (bytes)          */
    int bpm_logged[CFX_MAXCH];
    float bpm_last[CFX_MAXCH];
    long bpm_log_ms[CFX_MAXCH];
    char want[4 * 96 + 8];             /* last request acted on                        */
} g_cfx = { .last_type = {-9, -9, -9, -9}, .last_active = {-9, -9, -9, -9} };
/* g_cfx is changed by the poll thread (settings) and the LED thread (bank
 * gesture); both hold this lock. The audio thread only reads the slots. */
static pthread_mutex_t g_cfx_mx = PTHREAD_MUTEX_INITIALIZER;

#define ICW(ic, off) (*(volatile uint32_t *)((char *)(ic) + (off)))

static const char *cfx_class(uint32_t vptr)
{
    return vptr == MIXCH_VPTR ? "MixerChannel" : vptr == MICCH_VPTR ? "MicChannel" :
           vptr == AUXCH_VPTR ? "AuxChannel" : vptr == USBCH_VPTR ? "UsbChannel" : "unknown";
}

static float cfx_deck_bpm(int ch, unsigned *raw, int *unit) { return rrp_deck_bpm(ch, raw, unit); }
/* kinds that follow the deck BPM */
static int cfx_kind_bpm(int k) { return k == CFXK_FECHO || k == CFXK_GCOMP || k == CFXK_SWEEP || k == CFXK_TREM || k == CFXK_ZIP; }

/* Collect the deck channels (MixerChannel); <0 if the engine isn't there or
 * looks wrong. The first call logs the whole channel list once. */
static int cfx_channels(void **ic)
{
    static int logged;
    void *me = *(void **)(uintptr_t)A_ME_SINGLETON;
    if (!me) return -1;
    void **b = *(void ***)me, **e = *(void ***)((char *)me + 4);
    if (!b || e < b || e - b > 16) return -2;
    int n = 0;
    for (void **p = b; p < e; p++) {
        if (!*p) continue;
        uint32_t vp = ICW(*p, 0);
        if (!logged) logmsg("CFX_ENGINE entry %d: %p %s id=%d", (int)(p - b), *p, cfx_class(vp), (int)ICW(*p, IC_ID));
        if (vp != MIXCH_VPTR) continue;
        if (n == CFX_MAXCH) return -3;
        ic[n++] = *p;
    }
    logged = 1;
    return n;
}

/* Our object -> its kind (>0); else the slot index holding p, as -10-s; else -1. */
static int cfx_which(void *ic, uint32_t p)
{
    for (int i = 0; i < g_cfx.objs_used; i++) if ((uint32_t)(uintptr_t)g_cfx.all[i] == p) return g_cfx.all[i]->kind;
    for (int s = 0; s < CFX_NSLOT; s++) if (ICW(ic, IC_SLOTS + 4 * s) == p) return -10 - s;
    return -1;
}
static const char *cfx_which_name(int w)
{
    if (w > 0 && w < CFXK_N) return CFX_KINDNAME[w];
    if (w <= -10 && w > -10 - CFX_NSLOT) return CFX_SLOTNAME[-10 - w];
    return "?";
}

static int cfx_stock_ok(void *ic, char *why, size_t wl)
{
    if (ICW(ic, 0) != MIXCH_VPTR) { snprintf(why, wl, "MixerChannel vptr 0x%x", ICW(ic, 0)); return 0; }
    for (int s = 0; s < CFX_NSLOT; s++) {
        uint32_t p = ICW(ic, IC_SLOTS + 4 * s);
        if (!p || *(uint32_t *)(uintptr_t)p != CFX_STOCK_VPTR[s]) {
            snprintf(why, wl, "slot %s object 0x%x vptr 0x%x", CFX_SLOTNAME[s], p, p ? *(uint32_t *)(uintptr_t)p : 0);
            return 0;
        }
    }
    if (cfx_which(ic, ICW(ic, IC_ACTIVE)) == -1) { snprintf(why, wl, "active 0x%x not a known object", ICW(ic, IC_ACTIVE)); return 0; }
    return 1;
}

/* The pointer slot s of channel i holds in bank b. */
static uint32_t cfx_bank_ptr(int b, int i, int s)
{
    if (b < 0) return g_cfx.orig[i][s];          /* -1: the stock objects (menu off) */
    return g_cfx.kind[b][s] ? (uint32_t)(uintptr_t)g_cfx.obj[b][i][s] : g_cfx.orig[i][s];
}

/* Put bank b into the slots (lock held). A slot whose effect is running right
 * now (type running == type selected == s, active == the old object) is
 * switched over the way the RR switches Color FX: the running-type field is
 * set to a different type, so the engine's own operateSoundColorFx fades the
 * old object out and switchNextSoundColorFx brings in slot s (now the new
 * object) with the same COLOR knob value and fades it in. The slot store
 * comes first, so whatever order the audio thread sees, it ends on the new
 * object. */
static void cfx_put_slots(int b, const char *why)
{
    for (int i = 0; i < g_cfx.n; i++) {
        void *ic = g_cfx.ic[i];
        for (int s = 1; s < CFX_NSLOT; s++) {
            uint32_t want = cfx_bank_ptr(b, i, s), have = ICW(ic, IC_SLOTS + 4 * s);
            if (want == have) continue;
            int ok = have == g_cfx.orig[i][s];
            for (int k = 0; k < CFX_NBANK && !ok; k++) ok = have == (uint32_t)(uintptr_t)g_cfx.obj[k][i][s] && g_cfx.obj[k][i][s];
            if (!ok) { logmsg("CFX_BANK_SKIPPED ch=%d slot=%s holds 0x%x, not ours -- left alone", i, CFX_SLOTNAME[s], have); continue; }
            __atomic_store_n((volatile uint32_t *)((char *)ic + IC_SLOTS + 4 * s), want, __ATOMIC_SEQ_CST);
            int run = ICW(ic, IC_ACTIVE) == have && ICW(ic, IC_CUR_TYPE) == (uint32_t)s && ICW(ic, IC_NEXT_TYPE) == (uint32_t)s;
            if (run) __atomic_store_n((volatile uint32_t *)((char *)ic + IC_CUR_TYPE), 0u, __ATOMIC_SEQ_CST);
            int wk = cfx_which(ic, want), hk = cfx_which(ic, have);
            logmsg("CFX_BANK ch=%d slot=%s %s -> %s%s (%s)", i, CFX_SLOTNAME[s],
                   hk > 0 ? CFX_KINDNAME[hk] : "stock", wk > 0 ? CFX_KINDNAME[wk] : "stock",
                   run ? ", running: engine switches it over now" : "", why);
        }
    }
}
static void cfx_put_bank(int b, const char *why)
{
    if (g_cfx.paused) { g_cfx.bank = b; logmsg("CFX_BANK %d chosen while off (menu) -- applies when on", b + 1); return; }
    cfx_put_slots(b, why);
    g_cfx.bank = b;
}

/* kinds[b][s] = effect for slot s in bank b (0 = stock). Bank 1 goes into the
 * slots. All channels or nothing. */
static void cfx_install(int kinds[CFX_NBANK][CFX_NSLOT])
{
    void *ic[CFX_MAXCH];
    int n = cfx_channels(ic), ns = 0;
    for (int b = 0; b < CFX_NBANK; b++) for (int s = 1; s < CFX_NSLOT; s++) if (kinds[b][s]) ns++;
    if (n <= 0) { logmsg("CFX_REFUSED no MixerEngine/deck channels (n=%d)", n); return; }
    if (g_cfx.objs_used + n * ns > CFX_MAXOBJ) { logmsg("CFX_REFUSED object budget used up -- reboot"); return; }
    char why[96];
    for (int i = 0; i < n; i++)                       /* all-or-nothing gate */
        if (!cfx_stock_ok(ic[i], why, sizeof why)) {
            logmsg("CFX_REFUSED channel %d (id %d): %s -- nothing changed", i, (int)ICW(ic[i], IC_ID), why);
            return;
        }
    /* Noise+ TRIM link (all channels or none): the stock Noise object's +28 must point at
     * the channel's TRIM value (as stock reads it), and DigitalTrimCurve must be stock. */
    int trim_ok = *(const uint32_t *)(uintptr_t)(A_TRIM_CURVE + 127 * 4) == TRIM_CURVE_G127 &&
                  *(const uint32_t *)(uintptr_t)(A_TRIM_CURVE + 255 * 4) == TRIM_CURVE_G255;
    for (int i = 0; i < n && trim_ok; i++) {
        uint32_t nz = ICW(ic[i], IC_SLOTS + 4 * 2);
        float tv = *(const volatile float *)((char *)ic[i] + IC_TRIM);
        if (!nz || *(const uint32_t *)(uintptr_t)nz != CFX_VPTR_NOISE ||
            ICW((void *)(uintptr_t)nz, CFX_NOISE_TRIMPTR) != (uint32_t)(uintptr_t)((char *)ic[i] + IC_TRIM) || !(tv >= 0.0f && tv <= 1.0f)) trim_ok = 0;
    }
    /* delay memory: sized for max(rate, 48 kHz), checked against the budget before anything */
    size_t need = 0;
    for (int b = 0; b < CFX_NBANK; b++)
        for (int s = 1; s < CFX_NSLOT; s++) {
            float fs = (float)((const cfx_obj *)(uintptr_t)ICW(ic[0], IC_SLOTS + 4 * s))->fs;
            if (!(fs >= 8000.0f && fs <= 192000.0f)) fs = 44100.0f;
            if (kinds[b][s]) need += (size_t)n * (size_t)cfx_kind_floats(kinds[b][s], fs > CFX_MEM_FS ? fs : CFX_MEM_FS) * sizeof(float);
        }
    if (g_cfx.mem_used + need > CFX_MAXMEM) {
        logmsg("CFX_REFUSED delay memory budget used up (%u + %u > %u bytes) -- reboot", (unsigned)g_cfx.mem_used, (unsigned)need, CFX_MAXMEM);
        return;
    }
    static cfx_obj *obj[CFX_NBANK][CFX_MAXCH][CFX_NSLOT];
    memset(obj, 0, sizeof obj);
    for (int b = 0; b < CFX_NBANK; b++)
        for (int i = 0; i < n; i++)
            for (int s = 1; s < CFX_NSLOT; s++) {
                if (!kinds[b][s]) continue;
                if (!(obj[b][i][s] = calloc(1, sizeof(cfx_obj)))) { logmsg("CFX_REFUSED out of memory -- nothing changed"); return; }
                float fs = (float)((const cfx_obj *)(uintptr_t)ICW(ic[i], IC_SLOTS + 4 * s))->fs;
                if (!(fs >= 8000.0f && fs <= 192000.0f)) fs = 44100.0f;
                int fl = cfx_kind_floats(kinds[b][s], fs > CFX_MEM_FS ? fs : CFX_MEM_FS);
                if (fl && !(obj[b][i][s]->mem = calloc((size_t)fl, sizeof(float)))) {
                    logmsg("CFX_REFUSED out of memory (%d floats) -- nothing changed", fl);   /* objects so far leak: never freed by design */
                    return;
                }
                obj[b][i][s]->memcap = fl;
                g_cfx.mem_used += (size_t)fl * sizeof(float);
            }
    for (int b = 0; b < CFX_NBANK; b++)
        for (int i = 0; i < n; i++)
            for (int s = 1; s < CFX_NSLOT; s++) {
                cfx_obj *o = obj[b][i][s];
                if (!o) continue;
                const cfx_obj *src = (const cfx_obj *)(uintptr_t)ICW(ic[i], IC_SLOTS + 4 * s);  /* stock header */
                o->vptr = &g_cfx_vt[2];
                o->fs = src->fs; o->inv_fs = src->inv_fs; o->nsamples = src->nsamples;
                o->color = src->color; o->param = src->param;
                o->status = 1; o->r28 = 0;
                o->kind = kinds[b][s]; o->ch = (int)ICW(ic[i], IC_ID);
                o->trim = trim_ok ? (const volatile float *)((char *)ic[i] + IC_TRIM) : NULL;
                cfx_m_initialize(o);
                o->inits = 0;
                g_cfx.all[g_cfx.objs_used++] = o;
            }
    for (int i = 0; i < n; i++) {
        g_cfx.ic[i] = ic[i];
        for (int s = 1; s < CFX_NSLOT; s++) g_cfx.orig[i][s] = ICW(ic[i], IC_SLOTS + 4 * s);
        for (int b = 0; b < CFX_NBANK; b++) for (int s = 1; s < CFX_NSLOT; s++) g_cfx.obj[b][i][s] = obj[b][i][s];
    }
    for (int b = 0; b < CFX_NBANK; b++) for (int s = 0; s < CFX_NSLOT; s++) g_cfx.kind[b][s] = kinds[b][s];
    for (int i = 0; i < n; i++)
        for (int s = 1; s < CFX_NSLOT; s++) {
            cfx_obj *o = obj[0][i][s];
            if (!o) continue;
            volatile uint32_t *p = (volatile uint32_t *)((char *)ic[i] + IC_SLOTS + 4 * s);
            __atomic_store_n(p, (uint32_t)(uintptr_t)o, __ATOMIC_SEQ_CST);
            logmsg("CFX_INSTALLED ch=%d id=%d slot=%s -> %s 0x%x -> %p fs=%d n=%d color=%.3f%s",
                   i, o->ch, CFX_SLOTNAME[s], CFX_KINDNAME[o->kind], g_cfx.orig[i][s], (void *)o,
                   o->fs, o->nsamples, (double)o->color,
                   ICW(ic[i], IC_ACTIVE) == g_cfx.orig[i][s] ? " (slot active: press its button off and on)" : "");
        }
    int noisep = 0;
    for (int b = 0; b < CFX_NBANK; b++) for (int s = 1; s < CFX_NSLOT; s++) if (kinds[b][s] == CFXK_NOISEP) noisep = 1;
    if (noisep) logmsg("CFX_TRIM %s", trim_ok ? "Noise+ follows each channel's TRIM (stock link checked)"
                                              : "stock TRIM link not found -- Noise+ uses TRIM centre");
    logmsg("CFX_MEM delay memory %u bytes this install, %u of %u in all", (unsigned)need, (unsigned)g_cfx.mem_used, CFX_MAXMEM);
    for (int i = 0; i < n; i++) g_cfx.bpm_logged[i] = 0;
    g_cfx.bank = 0;
    g_cfx.n = n;
    g_cfx.last_cpu_ms = now_ms();
}

static void cfx_revert(const char *why)
{
    if (g_cfx.paused) { cfx_put_slots(g_cfx.bank, "back on before revert"); g_cfx.paused = 0; }
    for (int i = 0; i < g_cfx.n; i++) {
        for (int s = 1; s < CFX_NSLOT; s++) {
            if (!g_cfx.kind[g_cfx.bank][s]) continue;
            volatile uint32_t *p = (volatile uint32_t *)((char *)g_cfx.ic[i] + IC_SLOTS + 4 * s);
            uint32_t mine = cfx_bank_ptr(g_cfx.bank, i, s);
            if (*p == mine) {
                __atomic_store_n(p, g_cfx.orig[i][s], __ATOMIC_SEQ_CST);
                logmsg("CFX_REVERTED ch=%d slot=%s -> stock 0x%x%s (%s)", i, CFX_SLOTNAME[s], g_cfx.orig[i][s],
                       ICW(g_cfx.ic[i], IC_ACTIVE) == mine ? "; still playing until its button changes" : "", why);
            } else {
                logmsg("CFX_REVERT_SKIPPED ch=%d slot=%s holds 0x%x, not ours -- left alone", i, CFX_SLOTNAME[s], *p);
            }
        }
        for (int b = 0; b < CFX_NBANK; b++) for (int s = 1; s < CFX_NSLOT; s++) g_cfx.obj[b][i][s] = NULL;
        g_cfx.ic[i] = NULL;
    }
    for (int b = 0; b < CFX_NBANK; b++) for (int s = 0; s < CFX_NSLOT; s++) g_cfx.kind[b][s] = 0;
    g_cfx.n = 0;
    g_cfx.bank = 0;
}

/* Length of 'w' if p starts with it as a whole word (any case), else 0. */
static size_t cfx_word(const char *p, const char *w)
{
    size_t L = strlen(w);
    if (strncasecmp(p, w, L) != 0) return 0;
    char c = p[L];
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ? 0 : L;
}
/* Parse "crush [slot]; sweep [slot]" (';' ',' or newline between entries).
 * Default slots: CFX_KIND_DEFSLOT. Returns entries, -1 if invalid. */
static int cfx_parse(const char *str, int *kinds)
{
    for (int s = 0; s < CFX_NSLOT; s++) kinds[s] = 0;
    int count = 0;
    const char *p = str;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == ';' || *p == ',' || *p == '\r' || *p == '\n') p++;
        if (!*p) break;
        int kind = 0;
        for (int k = 1; k < CFXK_N; k++) { size_t L = cfx_word(p, CFX_KINDNAME[k]); if (L) { kind = k; p += L; break; } }
        if (!kind) return -1;
        while (*p == ' ' || *p == '\t' || *p == '=') p++;
        int slot = CFX_KIND_DEFSLOT[kind];
        for (int s = 1; s < CFX_NSLOT; s++) { size_t L = cfx_word(p, CFX_SLOTNAME[s]); if (L) { slot = s; p += L; break; } }
        if (*p && *p != ' ' && *p != '\t' && *p != ';' && *p != ',' && *p != '\r' && *p != '\n') return -1;
        if (kinds[slot]) return -1;                    /* two effects for one slot */
        kinds[slot] = kind;
        count++;
    }
    return count ? count : -1;
}

/* ------------------------------- banks ---------------------------------- */
/* Hold a Color FX button 1 s = bank: D.ECHO 1, PITCH 2, NOISE 3, FILTER 4.
 * The press itself still does what stock does (selects that effect); after
 * 1 s the bank changes and the effect on that button becomes the new bank's.
 * Indicator: the other three Color FX LEDs dark, the held one blinks fast,
 * for 2 s; then the LEDs are stock again. */
#define BANK_HOLD_MS   1000
#define BANK_SHOW_MS   2000
#define BANK_BLINK_MS  80             /* 4 LED refreshes per phase at ~49/s: even */
static const unsigned BANK_KEY[CFX_NBANK] = { 0x50a5u, 0x50a4u, 0x50a6u, 0x50a3u };
static const unsigned BANK_LED[CFX_NBANK] = { LED_CFX_DUBECHO, LED_CFX_PITCH, LED_CFX_NOISE, LED_CFX_FILTER };
static const char *const BANK_BTN[CFX_NBANK] = { "D.ECHO", "PITCH", "NOISE", "FILTER" };
static volatile long g_down[CFX_NBANK];
static volatile int  g_fired[CFX_NBANK];
static volatile int  g_gesture;                 /* banks_on and hooks installed */
static int g_hooks;                             /* key + LED hooks in place     */

static int cfx_key(void *mixer, unsigned id, const uint8_t *key, int r, int *handled)
{
    (void)mixer; (void)handled;
    if (!g_gesture || key[10] != 0x01) return r;
    for (int k = 0; k < CFX_NBANK; k++) {
        if (BANK_KEY[k] != id) continue;
        if ((key[11] & 0x0f) == 0) { if (!g_down[k]) { g_fired[k] = 0; g_down[k] = now_ms(); } }
        else g_down[k] = 0;
    }
    return r;                                   /* the stock action is unchanged */
}

/* LED thread, every LED refresh (~20 ms). */
static void cfx_led_tick(long now)
{
    if (!g_gesture) return;
    for (int k = 0; k < CFX_NBANK; k++) {
        long d = g_down[k];
        if (!d || g_fired[k] || now - d < BANK_HOLD_MS) continue;
        g_fired[k] = 1;
        for (int j = 0; j < CFX_NBANK; j++)
            rrm_led_set(BANK_LED[j], j == k ? RRM_LED_BLINK : RRM_LED_DARK, BANK_BLINK_MS, BANK_SHOW_MS);
        pthread_mutex_lock(&g_cfx_mx);
        if (!g_cfx.n) logmsg("CFX_BANK_HOLD %s -> bank %d: Color FX not installed, nothing to switch", BANK_BTN[k], k + 1);
        else if (g_cfx.bank == k) logmsg("CFX_BANK_HOLD %s -> bank %d (already)", BANK_BTN[k], k + 1);
        else {
            logmsg("CFX_BANK_HOLD %s -> bank %d (was %d): filter=%s noise=%s dubecho=%s pitch=%s", BANK_BTN[k], k + 1,
                   g_cfx.bank + 1, CFX_KINDNAME[g_cfx.kind[k][1]], CFX_KINDNAME[g_cfx.kind[k][2]],
                   CFX_KINDNAME[g_cfx.kind[k][3]], CFX_KINDNAME[g_cfx.kind[k][4]]);
            cfx_put_bank(k, "hold");
        }
        pthread_mutex_unlock(&g_cfx_mx);
    }
}

/* Hooks for the gesture: only when a bank 2-4 is set; once per boot. */
static void cfx_gesture_enable(void)
{
    static int tried;
    if (tried) return;
    tried = 1;
    if (rrm_keys_install() != 0 || rrm_leds_install() != 0) {
        logmsg("CFX_BANKS_REFUSED key/LED hooks not stock -- bank 1 only");
        return;
    }
    rrm_key_subscribe(cfx_key);
    rrm_led_tick_subscribe(cfx_led_tick);
    g_hooks = 1;
    logmsg("CFX_BANKS_READY hold D.ECHO/PITCH/NOISE/FILTER 1 s = bank 1/2/3/4");
}

/* One bank's setting: "" / "stock" = all stock, else a list. -1 = invalid. */
static int cfx_parse_bank(const char *v, int *kinds)
{
    for (int s = 0; s < CFX_NSLOT; s++) kinds[s] = 0;
    if (!v[0] || !strcmp(v, "stock")) return 0;
    return cfx_parse(v, kinds);
}

static void cfx_trim(char *v)
{
    size_t L = strlen(v);
    while (L && (v[L - 1] == ';' || v[L - 1] == ',' || v[L - 1] == ' ')) v[--L] = 0;
}

/* Called every 250 ms from the poll thread. */
static void cfx_poll(void)
{
    pthread_mutex_lock(&g_cfx_mx);
    char v[CFX_NBANK][96], want[sizeof g_cfx.want] = "";
    int have[CFX_NBANK] = { 0 }, banks = 0;
    have[0] = rrm_cfg("colorfx", v[0], sizeof v[0]);
    if (!have[0] || !strcmp(v[0], "off") || !strcmp(v[0], "no")) v[0][0] = 0, have[0] = 0;
    else if (!strcmp(v[0], "on") || !strcmp(v[0], "yes")) strcpy(v[0], "crush pitch, sweep noise");
    for (int b = 1; b < CFX_NBANK; b++) {
        char key[24]; snprintf(key, sizeof key, "colorfx_bank%d", b + 1);
        have[b] = have[0] && rrm_cfg(key, v[b], sizeof v[b]);
        if (!have[b]) v[b][0] = 0; else banks = 1;
    }
    if (have[0]) {
        for (int b = 0; b < CFX_NBANK; b++) cfx_trim(v[b]);
        snprintf(want, sizeof want, "%s|%s|%s|%s", v[0], v[1], v[2], v[3]);
    }
    if (strcmp(want, g_cfx.want) != 0) {
        strcpy(g_cfx.want, want);
        if (g_cfx.n) {
            if (g_cfx.bank) cfx_put_bank(0, "setting changed");   /* back to bank 1 first */
            cfx_revert(want[0] ? "setting changed" : "colorfx = off");
        }
        g_cfx.banks_on = 0;
        if (want[0]) {
            int kinds[CFX_NBANK][CFX_NSLOT], ok = 1, any = 0;
            for (int b = 0; b < CFX_NBANK; b++) {
                int c = cfx_parse_bank(v[b], kinds[b]);
                if (c < 0) ok = 0;
                if (c > 0) any = 1;
                if (b == 0 || have[b])
                    logmsg("CFX_REQUEST bank %d '%s' -> %s filter=%s noise=%s dubecho=%s pitch=%s", b + 1,
                           v[b][0] ? v[b] : "stock", c >= 0 ? "OK" : "INVALID",
                           CFX_KINDNAME[kinds[b][1]], CFX_KINDNAME[kinds[b][2]], CFX_KINDNAME[kinds[b][3]], CFX_KINDNAME[kinds[b][4]]);
            }
            if (!ok) logmsg("CFX_REFUSED invalid setting -- all Color FX stock");
            else if (!any) logmsg("CFX_IDLE every bank is stock -- nothing installed");
            else {
                cfx_install(kinds);
                if (g_cfx.n && banks) { g_cfx.banks_on = 1; cfx_gesture_enable(); }
            }
        }
    }
    g_gesture = g_hooks && g_cfx.banks_on;
    /* channel state: which Color FX each channel is running (log on change) */
    void *ic[CFX_MAXCH];
    int n = cfx_channels(ic);
    for (int i = 0; i < n; i++) {
        int t = (int)ICW(ic[i], IC_CUR_TYPE);
        int a = cfx_which(ic[i], ICW(ic[i], IC_ACTIVE));
        if (t != g_cfx.last_type[i] || a != g_cfx.last_active[i]) {
            g_cfx.last_type[i] = t; g_cfx.last_active[i] = a;
            logmsg("CFX_STATE ch=%d id=%d type=%d running=%s", i, (int)ICW(ic[i], IC_ID), t, cfx_which_name(a));
        }
    }
    /* deck BPM (with tempo) from the player's beat grid, MixerChannel id = player ch: Filter Echo,
     * Gate/Comp and Sweep (hit gate hold), Tremolo, Zip */
    for (int i = 0; i < g_cfx.n; i++) {
        int id = (int)ICW(g_cfx.ic[i], IC_ID);
        unsigned raw = 0; int unit = 0;
        float bpm = cfx_deck_bpm(id, &raw, &unit);
        if (bpm > 0.0f) {
            for (int b = 0; b < CFX_NBANK; b++) for (int s = 1; s < CFX_NSLOT; s++) {
                cfx_obj *o = g_cfx.obj[b][i][s];
                if (o && cfx_kind_bpm(o->kind)) o->bpm = bpm;
            }
        }
        /* light logging: the first reading, then only a change of 1 BPM or more, at most every 2 s */
        long t = now_ms();
        float last = g_cfx.bpm_last[i];
        int changed = (bpm > 0.0f) != (last > 0.0f) || (bpm > 0.0f && (bpm - last > 1.0f || last - bpm > 1.0f));
        if (changed && (!g_cfx.bpm_logged[i] || t - g_cfx.bpm_log_ms[i] >= 2000)) {
            g_cfx.bpm_last[i] = bpm; g_cfx.bpm_log_ms[i] = t;
            if (bpm > 0.0f)
                logmsg("CFX_BPM ch=%d id=%d player %d: %.2f BPM (raw %u, x%d)%s", i, id, id, (double)bpm, raw, unit,
                       g_cfx.bpm_logged[i] ? "" : " (first reading)");
            else if (g_cfx.bpm_logged[i])
                logmsg("CFX_BPM ch=%d id=%d player %d: none (raw 0x%x) -> echo keeps %s", i, id, id, raw, last > 0.0f ? "the last BPM" : "128 BPM");
            g_cfx.bpm_logged[i] = 1;
        }
    }
    /* CPU of our objects, every 5 s while they ran */
    long now = now_ms();
    if (now - g_cfx.last_cpu_ms >= 5000) {
        g_cfx.last_cpu_ms = now;
        for (int i = 0; i < g_cfx.objs_used; i++) {
            cfx_obj *o = g_cfx.all[i];
            uint32_t b = o->blocks, f = o->frames; uint64_t ns = o->ns;
            uint32_t db = b - o->last_blocks, df = f - o->last_frames;
            uint64_t dns = ns - o->last_ns;
            uint32_t tm = o->timed, dt = tm - o->last_timed;
            o->last_blocks = b; o->last_frames = f; o->last_ns = ns; o->last_timed = tm;
            if (!db) continue;
            double avg = dt ? (double)dns / dt : 0.0;        /* ns per timed block; the load is that for every block */
            double audio_ns = (double)df * 1e9 / (o->fs > 0 ? o->fs : 44100);
            char ex[48] = "";
            if (cfx_kind_bpm(o->kind)) snprintf(ex, sizeof ex, " bpm=%.1f", (double)o->bpm);
            if (o->kind == CFXK_SWEEP || o->kind == CFXK_GCOMP) {   /* hit gate: hits seen in all (d25) */
                uint32_t h = o->kind == CFXK_SWEEP ? o->u.sweep.hit.hits : o->u.gcomp.hit.hits;
                snprintf(ex + strlen(ex), sizeof ex - strlen(ex), " hits=%u", h);
            }
            if (o->kind == CFXK_NOISEP) snprintf(ex, sizeof ex, " trim=%.4f", (double)cfx_trim_gain(o));
            logmsg("CFX_CPU %s id=%d blocks=%u frames=%u timed=%u avg=%.1fus max=%uus n=%d..%d load=%.2f%% inits=%u color=%.3f%s",
                   CFX_KINDNAME[o->kind], o->ch, db, df, dt, avg / 1000.0, o->max_us, o->nmin, o->nmax,
                   audio_ns > 0 ? 100.0 * avg * db / audio_ns : 0.0, o->inits, (double)o->color, ex);
            o->max_us = 0;
        }
    }
    pthread_mutex_unlock(&g_cfx_mx);
}

static int cfx_init(void) { cfx_vt_build(); return 0; }

/* ---------------------------- MODS menu controls ---------------------------- */
int rrm_cfx_info(int *bank, int *banks, int *on)
{
    pthread_mutex_lock(&g_cfx_mx);
    int n = g_cfx.n;
    *bank = g_cfx.bank; *banks = g_cfx.banks_on; *on = !g_cfx.paused;
    pthread_mutex_unlock(&g_cfx_mx);
    return n ? 0 : -1;
}

int rrm_cfx_set_on(int on)
{
    pthread_mutex_lock(&g_cfx_mx);
    int rc = -1;
    if (g_cfx.n) {
        rc = 0;
        if (on && g_cfx.paused) {
            g_cfx.paused = 0;
            cfx_put_slots(g_cfx.bank, "menu: Color FX on");
            logmsg("MENU_CFX ON bank %d", g_cfx.bank + 1);
        } else if (!on && !g_cfx.paused) {
            cfx_put_slots(-1, "menu: Color FX off");
            g_cfx.paused = 1;
            logmsg("MENU_CFX OFF (stock effects; bank %d kept)", g_cfx.bank + 1);
        }
    }
    pthread_mutex_unlock(&g_cfx_mx);
    return rc;
}

int rrm_cfx_set_bank(int b)
{
    if (b < 0 || b >= CFX_NBANK) return -1;
    pthread_mutex_lock(&g_cfx_mx);
    int rc = -1;
    if (g_cfx.n && (g_cfx.banks_on || b == 0)) {
        rc = 0;
        if (g_cfx.bank != b) { logmsg("MENU_CFX_BANK %d -> %d", g_cfx.bank + 1, b + 1); cfx_put_bank(b, "menu"); }
    }
    pthread_mutex_unlock(&g_cfx_mx);
    return rc;
}

const rrm_module rrm_mod_colorfx = { "colorfx", 0, cfx_init, cfx_poll, 1 };
