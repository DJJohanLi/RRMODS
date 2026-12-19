/* player.h -- RRMODS Studio: what RRMODS' own C files are compiled against in
 * WebAssembly. The modules reach the player through fixed addresses, vtable
 * slots and CALL(); player.c provides those on a simulated player, so the
 * module code runs unchanged (generate.mjs adapts raw calls and thread loops).
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
#ifndef STUDIO_PLAYER_H
#define STUDIO_PLAYER_H
#include "../../source/src/core/rrm.h"

#define EXPORT(name) __attribute__((export_name(#name)))
#define IMPORT(name) __attribute__((import_module("studio"), import_name(#name)))

#undef RRM_BUILD
#define RRM_BUILD "studio"                       /* so a Studio log says what it is */

/* ---- calls into the player ---- */
typedef void (*sim_code)(void);
/* The simulated function at a player address. The same address is called with
 * and without a result in different modules; WebAssembly checks that, so the
 * caller's type picks the variant. */
sim_code sim_find(uint32_t address, int returns_nothing);
sim_code sim_known(uint32_t address, int returns_nothing);     /* the same, NULL when there is none */
#define sim_fn(a) sim_find((uint32_t)(uintptr_t)(a), 0)
#define SIM_NO_RESULT(t) _Generic((t)0, void (*)(void *): 1, void (*)(void *, int): 1, void (*)(void *, uint32_t): 1, \
    void (*)(void *, int, int): 1, void (*)(void *, int, int, int): 1, void (*)(void *, int, float): 1, \
    void (*)(void *, long, int): 1, void (*)(void *, void *): 1, void (*)(int): 1, void (*)(uint32_t): 1, default: 0)
#undef CALL
#define CALL(t, a) ((t)sim_find((uint32_t)(uintptr_t)(a), SIM_NO_RESULT(t)))
/* What a vtable slot holds now: a module's hook, or the stock function. */
#define SLOT(t, slot) ((t)sim_find(*(volatile uint32_t *)(uintptr_t)(slot), SIM_NO_RESULT(t)))
#define POKE(a, w) (*(volatile uint32_t *)(uintptr_t)(a) = (uint32_t)(w))

/* ---- ARM and Linux details without a meaning here ---- */
#define __builtin_return_address(n) ((void *)0x1000)
#define __builtin___clear_cache(from, to) ((void)0)
#define constructor used                         /* the library starts when Studio boots, not on load */
#define __asm__(...)                             /* file-scope ARM code: a glue file replaces it */

/* ---- threads: one pass per wake-up (generate.mjs) ---- */
extern int sim_woken;
void sim_sleep(unsigned us);
#define SIM_SLEEP_FIRST(us) do { if (!sim_woken) { sim_sleep(us); return NULL; } sim_woken = 0; } while (0)
#define SIM_SLEEP_LAST(us) do { sim_sleep(us); return NULL; } while (0)
int sim_thread(void *(*run)(void *), void *arg, int steps);
#define pthread_create(thread, attributes, run, arg) ((void)(thread), (void)(attributes), sim_thread(run, arg, SIM_STEPS_##run))

/* ---- the module list (registry.c, written by generate.mjs) ---- */
typedef struct { const char *name; const rrm_module *real; const char *skip, *about; } sim_module;
extern const sim_module SIM_MODULES[];
extern const int SIM_N_MODULES;
#define SIM_REFUSED (-2)                         /* an init that refuses as it would on a unit */
int  sim_module_init(int i);
void sim_module_poll(int i);
void sim_module_live(int i, void (*live)(int), int on);
int  sim_module_on(const char *name);

/* ---- the simulated player (player.c, player_fx.c) ---- */
#define SIM_FN(address, f) { address, (sim_code)(f), NULL }
#define SIM_FN2(address, f, without_result) { address, (sim_code)(f), (sim_code)(without_result) }
typedef struct { uint32_t address; sim_code call, call_void; } sim_entry;
extern const sim_entry SIM_FX_CODE[];            /* ends with address 0 */

typedef struct {
    int playing, loop, bpm_x100, pad_mode, jump_page, loop_page;
    long ms, total_ms, cue_ms;                                       /* cue_ms -1: no CUE point */
    int track_bpm_x100;                                             /* without the tempo slider */
    int slip, reverse, slipping, vsa, vsa_touch, vsa_release;       /* PlayEngine's own state */
    uint32_t load_state; int kind; uint32_t id; long load_at;       /* the load record */
} sim_deck;
extern sim_deck sim_decks[2];
extern int sim_master;                         /* the master deck, 0 or 1 */
extern uint32_t sim_dj[8], sim_mi[80], sim_mx[128], sim_mic[16];

void sim_player_reset(void);                     /* stock memory, before any module starts */
void sim_fx_reset(void);
void sim_fx_tick(void);
int  sim_stock_key(void *km, void *key);         /* host.c: KeyManager::onKey as shipped */
int  sim_fx_key(const uint8_t *key, int shift);  /* mixer-section keys; 1 = used */
void sim_frames(long now);                       /* LEDs, screen frames and deck records, every pass */
void sim_load(int deck, uint32_t state, int kind, uint32_t id);
const char *sim_track_key(int kind, uint32_t id);   /* library_host.c: a sample track's exported key */
int  sim_track_path(int kind, uint32_t id, char *out, size_t n);
int  sim_stick_file(const char *path, const uint8_t **data, size_t *n);
void sim_stock_column(unsigned deck, unsigned x, unsigned first, unsigned end, float zoom);   /* screen_host.c */
int  sim_unlock(void *window);
void sim_play_frame(void);                       /* screen_host.c: the player draws its PLAY screen */
#define SIM_FB1 40                               /* the fd of /dev/fb1, the overlay plane (screen_host.c) */
int  sim_fb1_ioctl(unsigned long request, void *arg);
void sim_screen_key(unsigned id, unsigned op);   /* player.c: which stock screen a key opens */
int  sim_hook_at(uint32_t site, void **fn);      /* a call-site or inline hook a module put there */
void *rrm_call_on(void *(*fn)(void *), void *arg);  /* the message thread, at once */
#endif
