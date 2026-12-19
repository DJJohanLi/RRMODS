/* stems_host.c -- RRMODS Studio: the stems module without its audio half.
 * Holding BEAT LOOP, the four pads, the mutes and the LEDs are RRMODS' own
 * stemctl.c; this file tells it which deck has a track with stems, as stems.c's
 * worker and poll do. Nothing is mixed: Studio plays no audio.
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
#include "player.h"
#include "../../source/src/mods/stems/stemctl.h"

int sim_track_stems(int kind, uint32_t id);        /* library_host.c */
void sct_start(int ok) __attribute__((weak));      /* newer stemctl.c: its thread waits until stems.c says the hooks are in */
static struct { uint32_t state, id; int kind; } g_seen[2];

static int g_off;                                  /* stems = off while running */

static void stems_poll(void)
{
    if (g_off) return;
    for (int d = 0; d < 2; d++) {
        const sim_deck *s = &sim_decks[d];
        if (s->load_state == g_seen[d].state && s->id == g_seen[d].id && s->kind == g_seen[d].kind) continue;
        int was = g_seen[d].state == 18;
        g_seen[d].state = s->load_state; g_seen[d].id = s->id; g_seen[d].kind = s->kind;
        if (s->load_state == 18) {
            int has = sim_track_stems(s->kind, s->id);
            sct_load(d);
            sct_bank(d, has);
            rrm_log("STEMS_BANK deck %d id %u: %s (Studio sample data, no sound)", d + 1, s->id, has ? "listed in index.json" : "none");
        } else if (was) {
            sct_reset(d, s->load_state == 7 ? "track load" : "track unloaded");
            sct_bank(d, 0);
        }
    }
    sct_poll();
}
static int stems_init(void)
{
    if (rrm_cfg_on("stemprobe", 0)) { rrm_log("STEMS refused: stemprobe is on (both hook getStreamAt); set stemprobe = off to use stems"); return SIM_REFUSED; }
    rrm_patch patch[] = { sct_led_patch() };
    if (rrm_patch_all(patch, 1) || rrm_onkey_install() || sct_init()) return -1;
    if (sct_start) sct_start(1);
    rrm_log("STEMS on in Studio: no sound; hold BEAT LOOP %d ms = pads 1 vocal, 2 harmonics, 3 drums, 4 bypass", SCT_HOLD_MS);
    return 0;
}
/* stems = off while running: as stems.c does it, without the sound */
void sct_pause(int off) __attribute__((weak));
void sim_stems_live(int on)
{
    if (sct_pause) sct_pause(!on);
    g_off = !on;
    for (int d = 0; d < 2; d++) if (on) g_seen[d].state = 0; else sct_bank(d, 0);
}
const rrm_module rrm_mod_stems = { "stems", 0, stems_init, stems_poll, 0 };

/* For the panel: bit 0 stems pads on, 1-3 muted (vocal, drums, harmonics), 4 bypass. */
EXPORT(studio_stems) int studio_stems(int d)
{
    int on = 0, bypass = 0;
    unsigned muted = 0;
    if (d == 0 || d == 1) sct_state(d, &on, &muted, &bypass);
    return (on ? 1 : 0) | (int)(muted & 7) << 1 | (bypass ? 16 : 0);
}
