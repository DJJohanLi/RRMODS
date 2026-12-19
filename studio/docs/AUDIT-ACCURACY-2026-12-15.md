# RRMODS Studio: accuracy audit against the manual and the C

Date: 2026-12-15. Report only. Companion to `AUDIT-2026-12-15.md`, which covers code correctness
and safety. Status of each item is tracked in `ROADMAP.md`. "p.N" is a page of the XDJ-RR manual, DRI1568-A.
Line numbers are as of the audit date.

Studio gets the hard parts right:
- The module registry, def_on and dynamic flags match `modules.c`.
- The boot log lines match `rrm_core.c` exactly.
- The Configure loader filter and the 2,047-byte limit match the loader and core.
- The release ZIP facts (SHA-256, sizes, entry list) are correct.
- The Info CPU, load and RAM samples are labelled, and their cited sources say what is claimed.
- The rotary selector now zooms in both STOCK and MODS.
- No Diagnose pattern matches nothing real, and there are no vendor graphics or fonts.

Most of the remaining drift is in three places:
- **Stock hardware details:** the panel order, missing controls, wrong pad-mode values and the stock screen's semantics.
- **JS models of mod behaviour that drifted from the C:** fxtime, the brake, Beat FX selection, and modules set off that still work.
- **Attribution:** no visible XZ (MIT) credit, and the "not affiliated" disclaimer shows on Discover only.

Areas 3 to 7 were audited by two forks that checked against the C and loader sources; I merged their findings here.

## 1. Panel controls vs the manual (p.10-11, 16, 23-24)

**Order and labels**

| # | Severity | What Studio shows | What is true | Fix |
|---|---|---|---|---|
| 1 | wrong | BEAT EFFECTS switch reads ECHO, FLANGER, REVERB (`sim/controller.js:128`; order in `engine.js:50` `STOCK_FX`) | The unit reads ECHO, REVERB, FLANGER: p.23 item 12, and `rrfx.c:6` ("Echo, Reverb, Flanger"). The type numbers 5/1/4 are right; only the order is wrong. | Reorder both. S |
| 2 | wrong | AUX switch reads LINE, OFF, PORT. (`controller.js:115`) | p.23 item 23 shows OFF, LINE, PORTABLE from left to right. | Reorder, and fix the value index in `engine.js:129`. S |
| 3 | nit | Labels "DUB ECHO", "RANGE", "M.TEMPO", "TIME", "MASTER" | The panel prints D.ECHO, TEMPO ±6/±10/±16/WIDE, MASTER TEMPO, TIME MODE/AUTO CUE and MASTER LEVEL. The secondary labels are also missing: AUTO/TAP under the BEAT arrows, HOT CUE2, BEAT LOOP2, SLIP LOOP2, BEAT JUMP2, CALL, HOT CUE DELETE, INST.DOUBLES, IN ADJUST/OUT ADJUST, 4BEAT. | Relabel. S |
| 4 | nit | TRACK SEARCH and SEARCH sit in the top row (`controller.js:38-42`); MASTER sits at the bottom of the Beat FX column (`:132`) | On the unit both SEARCH pairs are in the left column above SHIFT (p.11 items 19-20). MASTER LEVEL is at the top of the right column (p.23 item 8). The code comment admits the panel is "compressed". | Move them, or note the compressed layout in the UI. S |

**Controls missing from the panel**

| # | Severity | What is missing | Why it matters | Fix |
|---|---|---|---|---|
| 5 | missing | CUE/LOOP CALL ◀ (LOOP 1/2X) and ▶ (LOOP 2X), p.11 item 1 | No stored-cue call, no Loop Cut and no Loop Doubling (p.14). | Two buttons per deck, with halve/double in `deck.js`. S-M |
| 6 | missing | The MIC section: OFF/ON/TALK OVER switch, MIC LEVEL, MIC EQ HI/LOW (p.23 items 1-4, front panel) | RRMODS uses the MIC switch and MIC EQ for **FX EQ** (README:26, 172-175). FX EQ cannot be shown or practised, and nothing says so. | Add a small front-panel strip, or an explicit "not simulated" note. M |
| 7 | missing | HEADPHONES MIXING, HEADPHONES LEVEL, CUE 1/2 (p.23 items 18-20); CH and master level meters (items 7, 9); CROSS FADER CURVE (item 24) | None of these are drawn. | Add them dimmed, like TRIM and EQ. S |
| 8 | missing | USB1/2 STOP (p.10 item 4), MASTER REC, TRACK MARK | USB STOP is an RRMODS "way out" key (`input.h:48,56`) and is already in `KEY` (`input.js:45`), but has no control. | Add USB STOP at least. S |

The RR has no SLIP, DIRECTION or VINYL SPEED ADJUST buttons (p.11), so their absence is correct.

**Stock behaviour checked in the simulator (STOCK mode, Playwright)**

| # | Severity | What Studio does | What the manual says | Fix |
|---|---|---|---|---|
| 9 | wrong | BEAT LOOP pads are 1, 2, 4, 8 beats, and so are SLIP LOOP pads (`sim/deck.js:17`, used at `:206`, `:210`) | BEAT LOOP is 2/4/8/16, and BEAT LOOP2 is 1/8, 1/4, 1/2, 1. SLIP LOOP is 1/16, 1/8, 1/4, 1/2, and SLIP LOOP2 is 1, 2, 1/3, 3/4. A slip loop over 8 s does not start (p.15). | Per-mode tables plus the second page on a repeat press. S |
| 10 | missing | Pressing HOT CUE again changes nothing; hot cues are A-D only (`deck.js:19`, `:181-186`) | A repeat press switches to HOT CUE2 (E-H). Holding over 1 s enters call-out mode (p.14-15). | S |
| 11 | wrong | Stock Beat FX: every effect steps 1/8..16 with "BEAT" as the unit (`engine.js:51`, `:418`). REVERB showed "1 BEAT" with QUANTIZE red (screenshot `stock-reverb.png`) | ECHO is 1/16-16 beats, FLANGER 1/16-64, REVERB 1-100 % (p.24-25). REVERB has no quantize (p.27; `rrfx.c:135`). | Per-effect ranges and units; grey out QUANTIZE for REVERB. M |
| 12 | missing | SHIFT + BEAT ◀/▶ just steps the beat (`engine.js:339-355` ignores SHIFT; checked) | SHIFT + ◀ is AUTO BPM mode; SHIFT + ▶ is TAP (p.23 item 10, p.25). | Model it, or explain it. S |
| 13 | missing | TIME MODE hold does nothing (`engine.js:375` only toggles elapsed/remaining) | Holding over 1 s is AUTO CUE on/off. SHIFT + TIME MODE and SHIFT + QUANTIZE act on one deck only (p.17-18, p.27). QUANTIZE is a single global flag (`engine.js:118`). | Add hold support for player-model buttons plus an explain line. S-M |
| 14 | missing | SYNC hold: nothing | Holding over 1 s is instant doubles (p.16). | Explain line. S |
| 15 | missing | LOOP IN hold: nothing (`deck.js:156`) | Holding over 1 s makes a 4-beat loop. IN/OUT during a loop is loop adjust, and LOOP IN while playing is Real Time Cue (p.13). | S-M |
| 16 | wrong | TRACK SEARCH ◀ loads the previous track and wraps round the list (`engine.js:384-390`) | ◀ first returns to the start of the current track; a second press goes to the previous track. Studio's wrap-around is invented (p.12). | S |
| 17 | missing | Performance pads never light (`controller.js:161-179`) | A pad lights when a hot cue is set, and flashes during a beat loop (p.14-15). | S |
| 18 | wrong / nit | Explanation text (`sim/explain.js`) | The MENU text (`:15`) says a press "opens the player's own settings screen". On the unit a press opens the menu screen and a hold over 1 s opens UTILITY (p.16 item 4). In STOCK the text also offers a SHIFT + MENU tip for MODS. BACK in STOCK explains nothing (`:22`) and should mention "hold 1 s: top layer" (p.16 item 6). Source buttons in STOCK say they "close MODS views". | S |
| 19 | nit | Jog step `JOG_SEARCH_MS = 6` (`deck.js:22`) | The manual gives 0.5 frame = 6.7 ms and 1.8 s per rotation (p.13). | Use 6.7 and cite the page. Search speed 8x is invented (labelled only in a code comment). S |

The rotary selector works in both modes: ZOOM changes with turns, and a 1 s hold toggles GRID with a "not simulated" note.

## 2. Stock play screen vs p.17-18

Compared `stock-800.png` against the manual's p.17 diagram.

**Matches:** deck strips with the active tab, beat countdown, red/white beat ticks, loop shading, playhead, the Beat FX panel (name, CH SELECT, PARAMETER/QUANTIZE/BPM, value), ZOOM/GRID, AUTO PLAY, title bars, REMAIN, QUANTIZE:1, TEMPO range, time, pitch, BPM with the MASTER bar, and the loop icon.

| # | Severity | What Studio draws | What is true | Fix |
|---|---|---|---|---|
| 1 | wrong | A.HOTCUE always as a red box (`sim/screen.js:203`) | Red means HOT CUE AUTO LOAD = ON. The default is "rekordbox SETTING", which is white (p.15, p.28). | Default to white, or label it as a fixed sample. S |
| 2 | wrong | "ELAPSED" in elapsed mode (`screen.js:195`) | The display has only REMAIN, which lights for remaining time (item g). There is no ELAPSED legend. | Hide or dim REMAIN instead. S |
| 3 | wrong | Device always "USB 1" (`screen.js:86`) | USB2 sample tracks (`library.js:20-21`, source 3) also show "USB 1" (item 5). | Use `track.source`. S |
| 4 | missing | Overview shows only red memory-cue ticks (`screen.js:180`) | The overview should also carry hot-cue letters and the set cue-point triangle (items c and d). | S |
| 5 | wrong | The played part of the overview waveform is dimmed whatever the time mode (`screen.js:175-176`); the bar under it is static (`:223-231`) | Item i: the address bar under the overview shows played or remaining by mode, with a white position line. It flashes when less than 30 s or 15 s remain. | S-M |
| 6 | nit | Manual loops show "LOOP" (`screen.js:219`) | Item m shows the beat count of the loop. | S |
| 7 | nit | The TEMPO range box is an outline, red only for WIDE (`screen.js:199`) | The diagram shows filled boxes, with ±10 in red. The meaning of red is not stated in the manual, so Studio's "WIDE = red" rule is unverified. | S |
| 8 | unlabelled | TRACK numbers "12" and "21" (`screen.js:38`) | These are copied from the manual's diagram. | Label them as sample numbers, or derive them from library order. S |
| 9 | unlabelled | ((DECKn)) on-air indicator tied to play state; Beat FX BPM taken from the master deck | On-air depends on MASTER output (item a). Beat FX BPM is auto-detected from audio (item u). | S |
| 10 | wrong | Hints say "STOCK is the plain blue waveform" (`sim/hints.js:20`, `:122`) | The stock unit has WAVEFORM COLOR settings (p.27), and the p.17 diagram itself shows colour waveforms. | Reword: Studio draws stock in blue. S |

## 3. Mod behaviour vs the C

1. **wrong:** dynamic modules set off still work in the MODS menu.
   - Studio counts READY as running (`menu_host.c:134,141`, `engine.js:146`).
   - On the unit, `wave`, `keys` and `colorfx` set off return -1 and show as stock, n/a or not set, greyed out (`wave.c:552,564-566`, `keys.c:468,497`, `colorfx.c:614,696`, `menu.c:344-347`).
   - Gate the host's info calls and `threeBand` on the same check. S
2. **wrong:** `menu = off` still runs the menu, the splash and SHIFT + MENU (`menu_host.c:409`, `engine.js:251`). The core skips that module entirely (`rrm_core.c:344`). S
3. **wrong:** screenshot works with `browse = off` (`menu_host.c:230`). The unit returns -1 (`probe.c:139`). The gesture is also tagged with module `menu` (`hints.js:118`). S
4. **wrong:** fxtime is invented.
   - Studio: linear 4 ms per step, 1-4000 ms, starting at 500 (`engine.js:54,294`).
   - C: exponential (×2 per 256 knob units), clamped to the engine's min/max, percent for Reverb and Pitch, starts from the current beat time, and turns FX quantize off (`fxtime.c:84-143`).
   - S-M
5. **wrong:** SHIFT + AUX brake.
   - Studio snaps to `VSA_STEPS` and sets one deck only (`engine.js:301-306`).
   - C: AUX >> 2 (0-255, continuous), sent to every deck whose SHIFT is held (`slip.c:304-307`).
   - Brake D2 also boots at 330 ms (`menu_host.c:155`); the unit starts at 0 (`slip.c:46-48`).
   - S
6. **wrong:** Beat FX selection.
   - Studio commits at 1.2 s while the arrows are still held (`engine.js:228-231`). The C acts on release, after at least 1200 ms (`rrfx.c:289-306`).
   - Not modelled: the 10 s timeout, moving the switch cancels select mode, and the arrows go stock when Beat FX mod is OFF (`rrfx.c:17-18,55,447`).
   - The "Delay?" text has a "?" the unit doesn't show (`engine.js:415` vs `rrfx.c:330-338`).
   - S
7. **missing / unlabelled:** these mod gestures silently do nothing:
   - SHIFT + MEMORY or DELETE (slip, reverse);
   - BEAT LOOP hold 0.5 s (stems);
   - AUX OFF + AUX TRIM (PARAMETER);
   - SHIFT + Beat FX channel switch for MIC/AUX (`mixer.c:18-22` shows "FX: MIC"/"FX: AUX");
   - Mixer > Beat FX channel MIC/AUX doesn't change the panel label (`engine.js:416`).

   Add "not simulated" explanations or the readouts. S
8. **missing:** the simulated log lacks module init lines (`FXTIME_READY`, `BEATX ready`, `KEYS`, `WAVE 3-band`, `SCREEN_READY`, `SLIP_CTL_READY`, `CFX_*`) and setter lines (`MENU_WAVE`, `KEYS notation ->`, `MENU_CFX`, `MENU_RRFX`, `SLIP_KEEP`). The `MENU_SHOT` strings in `menu_host.c:439-441` also drift from `menu.c:1092-1098`, because `studio_tick` copies menu.c's loop. M
9. **nit:**
   - Color FX bank hold is gated more tightly than in the C (`colorfx.c:336`, `menu.c:1017`).
   - `wave_overview = off` is ignored (`screen.js:273` vs `wave.c:578`).
   - `rrfx_select` is never read.
   - SHIFT + pad on jump pages 3 and 4 still jumps; on the unit it turns the page off and acts as a loop move (`jump.c:15-17`).
10. **nit, wording:**
    - `explain.js:22`: BACK must be held, not tapped (`menu.c:156-160`).
    - `hints.js:61`: "a second" should be 1.2 s.
    - `hints.js:15`: "eight extra" should be "eight in total".
    - `hints.js:23`: the deck settings are mostly shared, not "per deck".
    - `hints.js:25`: slip probe performs actions; it is not only a readout.
    - The screenshot text should say it is a .raw file in RAM, at most 9 per power-on (`probe.c:13-24`).
    - `features.js:18,43`: the Beat FX controls omit the BEAT ◀ + ▶ 1.2 s chord, and the mixer controls omit SHIFT + Beat FX channel switch.

**Verified correct:**
- These timings and values:
  - `colorfx` BANK_HOLD 1000 ms and the bank order;
  - `rrfx` HOLD_MS 1200;
  - stems 500 ms and the pad map;
  - jump pages 3 and 4 (±16/32, ±64/128) and the PAGE/JUMP readouts;
  - playhead LEFT at 144;
  - the waveform colours.
- The keys parser copy.
- The `FIRMWARE_DEFAULTS` citations.
- The ON/OFF/READY boot semantics.

## 4. Sample values

- **OK:** Info's CPU, load and RAM are labelled in the status line, the row help, the gesture and Developer tools. The cited sources (`prof.c:15`, `rrm_cpu.c:6,81`) say what is claimed.
  - **nit:** the Info overlay and a downloaded PNG of it carry no "sample" mark. Info shows 94 % rather than 95 % because of rounding.
- **unlabelled:**
  - **Brake ramp times** (`menu-host.js:14-17`, called "documented"): only 0, 330 ms and about 5.5 s are sourced (`slip.c:46,379`, README:186). The other nine values have no source.
  - **fxtime** numbers.
  - **Brake D2** starting at 330 ms.
  - **The 330 ms HOLD** applied to every key. The C sources it for MENU only (`menu.c:196`).
  - **Stock defaults**: MASTER TEMPO on, VINYL on, QUANTIZE on, ±10 range, FX beat "1".
  - **Track numbers 12/21**, on-air and the FX BPM (section 2).
  - **The jog and search scale** ("not measured" appears only in a code comment).
- The sample library is labelled "(SAMPLE DATA)"; its titles are clearly fictional.

## 5. Install and Diagnose

**Correct:**
- The `releases.json` SHA-256, sizes and entries match the ZIPs and `make_release_zip.sh:43`.
- The Configure loader filter equals `autoexec.in.sh:138-139`.
- The 2,047-byte limit matches `rrm_core.c:48,56`.
- The firmware refusal matches `RBP_IDENTITY_REFUSED` (sh:161).
- Only `autoexec.bin`, `RRMODS.txt` and the `RRMODS_BACKUP/<ts>/` backups are written.
- The "power off and on returns to stock" wording is right.
- Every Diagnose regex has a real emitter.

**Findings:**
1. **wrong:** two healthy lines are flagged as errors.
   - `FLAC_STAT … failed 0` (`flac.c:440`) is caught because `ZERO_COUNT` (`diagnostics-parse.js:34`) only exempts "0 failed".
   - `STEMS_CPU … SCHED_IDLE refused` is caught by the `FAILURE` regex (`:32`).
   - Both were reproduced in Node. S
2. **missing:** degradations Diagnose ignores:
   - `PROF_XRUN` and `PROF_AUDIO` underruns (`prof.c:133,144`);
   - `BRW_LOAD … NOT confirmed/NOT loaded`;
   - `MIX_FX_CHECK … NOT TAKEN`;
   - fb1 "not available" and "menu not shown";
   - "not hooked" and "not stock" fallbacks;
   - `CFX_*_SKIPPED`.

   M
3. **missing:**
   - The RESULT codes have no meanings (`diagnostics.js:33`), though README:388-394 explains them. S
   - The loader `SETTING` lines (sh:140), `REQUESTED_TYPE` (sh:158) and `SETTINGS_CHANGED` (`rrm_core.c:316`) are not shown. They are the only proof of the config the player received. S
4. **nit:**
   - The "reinsert to collect logs" advice is imprecise (sh:81-92, 181).
   - The `STEMS_SYNC_OK` regex fails on a negative corr value.
   - "Ready to copy the release settings" shows even when the plan keeps the stick's existing file (`install.js:105`, `:204`).
   - Install never mentions that the player writes `RRMODS_LOG/attempt-N/` to the stick.
   - The CONTRIBUTING log-pattern list is stale.
5. **Could not verify:** the AlphaTheta firmware page (`releases.js:21`: date, file names and sizes) returned HTTP 403.

## 6. Learn and the manual

- Card derivation is correct: all 20 table rows map, and every heading id exists (`npm run check` passed 102/102).
- **nit:**
  - `features.js:74` says "next boot". README:66-68 says the settings apply when the stick is reinserted.
  - Discover has no FX EQ or Backspin/Rev Roll entries.
  - The manual links settings to Configure only when the key is in the release `RRMODS.txt` (`manual.js:40-41`). So `slipkeep`, `wave_overview` and `fxeq_low_hz`/`fxeq_high_hz` are not linked, although Configure has them.
  - An empty "What's inside" card appears under "More in the manual".

## 7. Licensing and attribution

1. **missing:** XZ (MIT) is not credited anywhere a Studio user can see.
   - `menu.wasm` contains XZ's `layered_wave.c`, `ui/pixel_font.h` and `pdb/unicode_fold.h` (`build-menu.sh:32-35`, `browser_host.c:25`).
   - Studio has no notices file. `studio/README.md:127` only says the notices "remain applicable", with no link.
   - The root `THIRD_PARTY_NOTICES.md` has the MIT text, but nothing in the site links to it.
   - Add a footer link naming XZ Mods (MIT). S
2. **missing:** the "Not affiliated" footer sits inside the Discover view (`index.html:40-79`), so Simulate, Configure, Install and Diagnose never show it. Move it outside the views. S
3. **OK:**
   - `studio/assets` has only `favicon.svg`; there is no `@font-face`; `../images` holds RRMODS's own artwork.
   - The vendor names are nominative use.
   - The screen redraw uses original drawing. The only borrowed content is the track numbers 12/21 from the diagram (section 2).
4. **For you to decide:** there is no teufelaudio.com link anywhere now; ARCHITECTURE cites DRI1568-A by title only. The external hosts linked are:
   - `support.alphatheta.com` (firmware);
   - `api.github.com` (Install's only runtime request);
   - `overcue.gg` (via README);
   - the XZ-Mods, xdj-mod-studio and DeckVolve repos (ARCHITECTURE only).

## Top 10 fixes, by accuracy gain per effort

1. Reorder the BEAT EFFECTS and AUX switches (§1 #1-2). S
2. Fix the BEAT LOOP and SLIP LOOP values, and add the second page for all three pad modes, including HOT CUE2 (§1 #9-10). S
3. Gate dynamic modules set off, `menu = off` and screenshot with `browse = off` like the C (§3 #1-3). S
4. Add a visible disclaimer on every section plus an XZ/MIT third-party notices link (§7 #1-2). S
5. Fix the Diagnose false errors (`failed 0`, SCHED_IDLE) and add RESULT-code meanings (§5 #1, #3). S
6. Brake: AUX >> 2 to every held-SHIFT deck, D2 starting at 0, and mark the unsourced ramp times as estimates (§3 #5, §4). S
7. Beat FX: commit on release, no "?", per-effect ranges and units, no quantize on REVERB, SHIFT + BEAT for AUTO/TAP (§1 #11-12, §3 #6). S-M
8. Fix the play-screen semantics: A.HOTCUE white, no "ELAPSED", device from the track's source, hot cues and the cue triangle on the overview (§2 #1-4). S
9. Add "not simulated" explanations for every inert gesture and hold: TIME MODE hold, SYNC hold, LOOP IN hold, MIC/FX EQ, SHIFT + MEMORY/DELETE, stems hold, SHIFT + channel switch (§1 #13-15, §3 #7). S
10. Mirror the fxtime formula from `fxtime.c` with a citation, starting from the beat time (§3 #4). S-M

Next after these: add the CUE/LOOP CALL buttons with loop halve/double (§1 #5, S-M), and the MIC strip (§1 #6, M).

## Could not verify (needs the unit or a network fetch)

- Stock power-on defaults: MASTER TEMPO, VINYL, QUANTIZE, tempo range, Beat FX beat value. The manual doesn't state them.
- What a red TEMPO range box means on the display.
- Which Beat Jump pad maps to which direction, and which Beat Jump page shows when you return to the mode.
- The real HOLD threshold for each key (INFO, BACK, and whether the player sends HOLD at 330 ms for every key).
- The engine's minimum and maximum Beat FX time per effect, and the brake ramp times between the three documented points.
- The AlphaTheta firmware page (HTTP 403).
- Live GitHub release data was not fetched; I compared against the saved list and the local ZIPs.
