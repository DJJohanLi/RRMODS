/* rrm.h -- XDJ-RR Mods (RRMODS) core interface for modules.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * One library is injected into the running player (rbp, firmware 1.08). The
 * core owns logging, the settings from RRMODS.txt, a 250 ms poll thread, the
 * stock-checked vtable patch helper and the shared mixer key hook. Each
 * feature is a module (src/mods/<name>/) registered in src/core/modules.c.
 *
 * Rules for every module (RAM-only safety model):
 *   - check stock values before changing anything; all-or-nothing per module;
 *   - a module that refuses must leave the player exactly stock and must not
 *     stop the other modules;
 *   - never write flash, never restart rbp; power-off returns to stock;
 *   - audio-thread code never allocates, locks or logs.
 */
#ifndef RRM_H
#define RRM_H

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#define RRM_VERSION  "1.1.0"
#define RRM_BUILD    "v1.1.0"                    /* library rrmods_v1.1.0.so   */
#define RRM_DIR      "/dev/shm/rrmods"           /* RAM dir made by autoexec   */
#define RRM_LOG      RRM_DIR "/rrmods.log"
#define RRM_CONFIG   RRM_DIR "/config"           /* sanitised RRMODS.txt       */

/* Every fixed rbp 1.08 address lives in one header (binary is not PIE; SHA1 5501b312...). */
#include "../abi/rr108.h"

#define CALL(t, a) ((t)(uintptr_t)(a))
#define I32(p, o) (*(volatile int32_t *)((char *)(p) + (o)))
#define U8(p, o)  (*(volatile uint8_t *)((char *)(p) + (o)))
#define U32(p, o) (*(volatile uint32_t *)((char *)(p) + (o)))

typedef void *(*fn_getinst)(void);
typedef int   (*fn_aec)(void *, const void *, int *);
typedef void *(*fn_msgcb)(void *);
typedef void *(*fn_callonmsg)(void *, fn_msgcb, void *);
typedef int   (*fn_ismsg)(void *);

/* ---- core services ---- */
long  rrm_now_ms(void);
void  rrm_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int   rrm_is_msg_thread(void);
void *rrm_dj(void);                              /* DjEngineIF instance or NULL */

/* Settings (RRMODS.txt as "key = value" lines). rrm_cfg copies the value of
 * key into out (lower-case, trimmed) and returns 1, or returns 0 if absent. */
int   rrm_cfg(const char *key, char *out, size_t n);
int   rrm_cfg_on(const char *key, int def);      /* on/yes/1 vs off/no/0       */

/* Stock-checked vtable patching. All entries are checked first; if any slot
 * does not hold its expected stock value, nothing is patched (returns -1). */
typedef struct { uint32_t slot, expect; void *fn; const char *what; } rrm_patch;
int   rrm_patch_all(const rrm_patch *p, int n);

/* Mixer key events (ui::Mixer::asEventCode, rbp's key thread). A module
 * subscribes with a handler; handlers run after the stock code, in module
 * order. id = key id (key+8), act = key+11 (0x00 press, 0x02 release, ...).
 * Return the event code to hand back (r = stock result); set *handled to stop
 * later handlers and the debug key log. The hook is installed by
 * rrm_keys_install() (stock-checked) or as part of a module's patch group
 * using rrm_key_patch(). */
typedef int (*rrm_key_fn)(void *mixer, unsigned id, const uint8_t *key, int r, int *handled);
void  rrm_key_subscribe(rrm_key_fn fn);
rrm_patch rrm_key_patch(void);                   /* entry for a patch group    */
int   rrm_keys_install(void);                    /* stand-alone install        */

/* Mixer button LEDs (ui::Mixer::checkLedStat, called on every LED refresh
 * from MixerSkeleton::onLedStatAsked). The core can override single LEDs of
 * the mixer section after the stock code has set them; overrides time out on
 * their own and the LED returns to exactly what stock asked for. Mixer LEDs
 * are 1-bit on the panel (no brightness): off, on, or blinking.
 * LED ids (uif::LedDef::ID): */
#define LED_CFX_FILTER  38u
#define LED_CFX_DUBECHO 41u
#define LED_CFX_PITCH   42u
#define LED_CFX_NOISE   43u
/* deck LEDs (per channel 1 / 2; uif::LedDef::ID, names from PcControlLedData::LedDefID2Text) */
#define LED_HOTCUE      13u
#define LED_BEATLOOP    14u       /* "AutoBeatLoop" */
#define LED_SLIPLOOP    15u
#define LED_BEATJUMP    16u
#define LED_PAD1        17u       /* Pad1-Pad4 = 17-20 */
enum { RRM_LED_STOCK = 0, RRM_LED_DARK = 1, RRM_LED_BLINK = 2, RRM_LED_ON = 3 };
/* mode for id for for_ms (<= 0: until changed); period_ms for BLINK (one
 * on or off phase, like stock's 250). Safe from any thread. */
void  rrm_led_set(unsigned id, int mode, int period_ms, long for_ms);
/* Called on every LED refresh (LED thread) before the overrides are applied. */
typedef void (*rrm_led_tick_fn)(long now_ms);
void  rrm_led_tick_subscribe(rrm_led_tick_fn fn);
int   rrm_leds_install(void);                    /* stock-checked, idempotent  */
void  rrm_leds_report(void);                     /* poll: one-off LED diagnostics */

/* Central key stream: uif::IKeyManager::onKey (ui::KeyManager vtable slot
 * 0x4771d4), every button and knob of the unit (d04/d05 key map). Subscribers
 * run BEFORE the stock code, in subscribe order, and every one sees every key.
 * key: +8 u16 id, +10 channel, +11 op (0 press, 1 long, 2 release, 3 release
 * after long, 4 rotate with +12 delta, 5 analog). Return 1 to hold the key
 * back from the player (stock never sees it), 0 to let it through. Holding a
 * key back is a change of stock behaviour: only the MODS menu does it, only
 * while it is open. */
typedef int (*rrm_onkey_fn)(unsigned id, unsigned ch, unsigned op, const uint8_t *key);
void  rrm_onkey_subscribe(rrm_onkey_fn fn);
int   rrm_onkey_install(void);                   /* stock-checked, idempotent  */
/* A key held back still reaches the player's power manager (its screen-saver and
 * auto-standby timers). Count of keys passed so far: */
unsigned rrm_pm_passed(void);

/* CPU log (rrm_cpu.c): every 10 s a CPU line (player total, per core)
 * and CPU_T lines per busy thread. Our threads tag themselves (name: prctl name,
 * NULL keeps the thread's own name). A span measures CPU per thread between
 * begin and end (the shell's open time). The state text comes from one provider. */
void  rrm_thread_tag(const char *tag, const char *name);
int   rrm_thread_io_low(void);                  /* d30 step 12: the calling thread's disk reads at the lowest best-effort level; 0 = done */
void  rrm_thread_background(const char *who);   /* d33: the calling worker to cpu1 at SCHED_IDLE (logged) */
unsigned long rrm_thread_affinity(void);          /* the calling thread's core mask (raw syscall), 0 unknown */
int   rrm_thread_set_affinity(unsigned long mask); /* the calling thread only; 0 or -errno */
typedef void (*rrm_cpu_state_fn)(char *out, size_t n);
void  rrm_cpu_state_provider(rrm_cpu_state_fn fn);
void  rrm_cpu_span_begin(void);
void  rrm_cpu_span_end(const char *what);
void  rrm_cpu_tick(void);                        /* poll thread, every 250 ms */

/* Inline hook (rrm_hook.c) for a function not reached through a vtable.
 * w0/w1 = the exact stock first two instruction words (else nothing changes).
 * The first instruction becomes a branch to fn; *orig = a trampoline that runs
 * the original. 0 = hooked. */
int   rrm_inline_hook(uint32_t target, uint32_t w0, uint32_t w1, void *fn, void **orig);
/* d27: call-site hook (rrm_hook.c). The BL at `site` must be exactly a BL to `callee`
 * (else nothing changes); it becomes a BL to a stub that puts the caller's sp in r1 and
 * jumps to fn: fn(r0, caller_sp) runs in place of the callee, with the caller's lr, and
 * calls the callee itself. One aligned store. 0 = hooked. */
int   rrm_call_hook(uint32_t site, uint32_t callee, void *fn);
/* d34: the same, but fn(r0, r1, r2, r3, stack...) gets the callee's own arguments unchanged
 * (the stub only jumps); fn calls the callee itself. */
int   rrm_call_hook_plain(uint32_t site, uint32_t callee, void *fn);

/* Beat FX execute (rrm_bfx.c): the 8 Beat FX vtable entries, patched once for
 * every module that needs them (fxeq, beatx). An extra Beat FX (beatx) may
 * take a block over: active(self) -> 1 and exec writes the whole sound. The
 * EQ (fxeq) wraps whatever runs: eq(self, in, out, n, run, mode). */
typedef void (*rrm_fx_exec)(void *self, const float *in, float *out, int n);
enum { RRM_BFX_DIFF = 0, RRM_BFX_FULL = 1 };      /* EQ the difference / the whole sound */
typedef void (*rrm_bfx_eq_fn)(void *self, const float *in, float *out, int n, rrm_fx_exec run, int mode);
int   rrm_bfx_install(void);                     /* stock-checked, idempotent  */
void  rrm_bfx_set_eq(rrm_bfx_eq_fn fn);
void  rrm_bfx_set_extra(int (*active)(void *self), rrm_fx_exec exec);
/* d13: the manager mixes music * G + out (see rrm_bfx.c). rrm_bfx_dry fills
 * G per frame of the coming block (-1: unknown, guess G = 1 for an object
 * called while OFF with a tail (+76), else 0). rrm_bfx_block counts Beat FX
 * blocks (0: not known). feed gets the music of every block. */
int   rrm_bfx_dry(float *g, int n);
uint32_t rrm_bfx_block(void);
void  rrm_bfx_set_feed(void (*fn)(const float *music, int n));
/* riser: inject adds to the Beat FX channel's block in place, after feed and before the stock
 * operateBeatEffect (so with Beat FX OFF it is heard as it is; with Beat FX ON it goes through
 * the effect too). rrm_bfx_op_hooked: 1 if operateBeatEffect is hooked (else inject never runs). */
void  rrm_bfx_set_inject(void (*fn)(float *music, int n));
int   rrm_bfx_op_hooked(void);
void  rrm_bfx_poll(void);                       /* d22: BFX_TAIL lines (poll thread) */

/* Each module's own interface is in src/mods/<module>/<module>.h (d19). */
/* Module states for the info page: name and 1 on / 0 off / -1 refused. */
int   rrm_module_count(void);
const char *rrm_module_state(int i, int *state);
int   rrm_core_ready(void);                       /* v1.0.0: 1 once every module's init has run */
int   rrm_module_loaded(int i);                   /* v1.0.0: 1 = init ran and succeeded (ON or READY) */

/* ---- modules ---- */
#define RRM_MAX_MODULES 24       /* slots in the core's module tables (d30: was 16; 17 modules now) */
typedef struct {
    const char *name;        /* settings key, e.g. "rrfx"                    */
    int  def_on;             /* enabled when RRMODS.txt doesn't mention it    */
    int  (*init)(void);      /* at load, if enabled: 0 = installed            */
    void (*poll)(void);      /* every 250 ms on the poll thread (optional)    */
    int  dynamic;            /* 1: may be switched on/off while running       */
} rrm_module;

#endif /* RRM_H */
