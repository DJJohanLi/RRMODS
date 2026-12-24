/* modules.c -- the modules built into this XDJ-RR Mods library, in order.
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 *
 * Order matters for key events: earlier modules see a key first.
 */
#include "rrm.h"

extern const rrm_module rrm_mod_rrfx;      /* src/mods/rrfx: all 8 Beat FX          */
extern const rrm_module rrm_mod_colorfx;   /* src/mods/colorfx: new Sound Color FX  */
extern const rrm_module rrm_mod_menu;      /* src/mods/menu: on-screen MODS menu      */
extern const rrm_module rrm_mod_fxtime;    /* src/mods/fxtime: free Beat FX time on SHIFT + LEVEL/DEPTH (d28) */
extern const rrm_module rrm_mod_mixer;     /* src/mods/mixer: DJM-600 channel EQ, Beat FX on MIC / AUX, mic peaks (d40) */
extern const rrm_module rrm_mod_jump;      /* src/mods/jump: beat jump page 3 (d35)    */
extern const rrm_module rrm_mod_wave;      /* src/mods/wave: scrolling waveform (d09 watch) */
extern const rrm_module rrm_mod_prof;      /* src/mods/prof: watch-only frame and audio probe (d34) */
extern const rrm_module rrm_mod_screen;    /* src/mods/screen: playhead LEFT, screen refresh rate (d31) */
extern const rrm_module rrm_mod_param;     /* src/mods/param: AUX knob = Color FX PARAMETER (d23) */
extern const rrm_module rrm_mod_fxeq;      /* src/mods/fxeq: mic EQ knobs on the effects */
extern const rrm_module rrm_mod_midiso;    /* src/mods/midiso: AUX knob = mid isolator on both decks (needs parameter) */
extern const rrm_module rrm_mod_riser;     /* src/mods/riser: MIC LEVEL = noise wash with its own hall, into the master */
extern const rrm_module rrm_mod_keys;      /* src/mods/keys: key notation                */
extern const rrm_module rrm_mod_beatx;     /* src/mods/beatx: Backspin, Rev Roll (d13)   */
extern const rrm_module rrm_mod_flac;      /* src/mods/flac: FLAC playback (d14)         */
extern const rrm_module rrm_mod_browse;    /* src/mods/browse: browser probe (d16)       */
extern const rrm_module rrm_mod_slip;      /* src/mods/slip: slip reverse probe (d24 step 6) */
extern const rrm_module rrm_mod_slipctl;   /* src/mods/slip: slip controls on SHIFT (d26)      */
extern const rrm_module rrm_mod_stemprobe; /* src/mods/stems: stems unit test, watch only (d29) */
extern const rrm_module rrm_mod_stems;     /* src/mods/stems: stems playback (d30, in steps) */
extern const rrm_module rrm_mod_pmwatch;   /* src/mods/pmwatch: standby diagnostic, read only (d42) */
extern const rrm_module rrm_mod_observe;   /* src/mods/observe: watch only (d04)      */
extern const rrm_module rrm_mod_ledtest;   /* src/mods/ledtest: LED test (d02)       */

const rrm_module *const rrm_modules[] = {
    &rrm_mod_rrfx,
    &rrm_mod_colorfx,
    &rrm_mod_menu,
    &rrm_mod_fxtime,                       /* after menu: uses its readout */
    &rrm_mod_mixer,                        /* after menu: uses its readout */
    &rrm_mod_jump,                         /* after menu: uses its readout */
    &rrm_mod_wave,
    &rrm_mod_screen,
    &rrm_mod_prof,
    &rrm_mod_fxeq,
    &rrm_mod_param,
    &rrm_mod_midiso,                       /* after param (uses its AUX hooks) and mixer (checks the EQ slot word first) */
    &rrm_mod_keys,
    &rrm_mod_beatx,
    &rrm_mod_riser,                        /* after fxeq / beatx: shares the core's Beat FX hook */
    &rrm_mod_flac,
    &rrm_mod_browse,
    &rrm_mod_slipctl,
    &rrm_mod_slip,
    &rrm_mod_stemprobe,
    &rrm_mod_stems,
    &rrm_mod_ledtest,
    &rrm_mod_pmwatch,
    &rrm_mod_observe,
    NULL
};
