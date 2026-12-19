# RRMODS Studio — audit and remediation roadmap

Date: 2026-12-15
Detailed evidence: [`AUDIT-2026-12-15.md`](AUDIT-2026-12-15.md)

This is the actionable tracker for the fresh Studio audit. Check an item only when its code and regression coverage are complete. No production RRMODS behavior or on-device graphics should change as part of this Studio remediation.

## Original audit baseline (15 December 2026)

- [x] `npm run check`: 102 Node tests pass; 73 JavaScript files parse.
- [x] `npm run check:browser`: 11 Chrome steps pass with the locally supplied Playwright/Chrome.
- [x] Native C rendering path confirmed for production `menu.c`, `browser.c` and XZ waveform painter.
- [x] Review found no obvious malicious behavior, log/config upload, inspected DOM-XSS path, root-file allowlist bypass or release-digest bypass.

## Phase 1 — state and evidence correctness

- [x] **A01 — unify deck records.** Synchronize state/kind/id between JavaScript and C at boot, browser-load completion and external track changes. Cover initial markers, TRACK SEARCH during browsing, and interleaved browser/external loads. Done 2026-12-17: `sim/engine.js`; `tests/sim-modules.test.js`.
- [x] **A02 — bind diagnostics to an attempt/boot.** Never combine an old `CORE_READY` with a later failed/already-loaded attempt. Detect reset/attempt boundaries and contradictions, show unknown/warning rather than false success, and preserve timestamps/thread IDs. Evidence: `js/diagnostics-parse.js:296-352`.
- [x] **A03 — honor `menu = off`.** Do not initialize or dispatch keys/ticks to an off menu; keep independent browse behavior separate. Done 2026-12-17: the real core starts the modules; `tests/sim-modules.test.js`.
- [x] **A04 — record/replay the complete session.** Add `endTime` and advance replay through it before comparison. Cover delayed load confirmation, screenshots, holds and readout expiry. Done 2026-12-17: `sim/replay.js`; `tests/sim-replay.test.js`.

## Phase 2 — install and configuration safety

- [x] **B01 — one full effective-config validator.** Apply complete range/enum/dependency checks to direct imports and revalidate immediately before the first USB mutation, including edits made while a manifest is open. Evidence: `js/install.js:95-105`, `:188-210`.
- [x] **B02 — recover every post-write failure.** Wrap all verification/read-back exceptions in a partial/uncertain-install result with completed files, checked backups and restore instructions. Cover noop/deletion read-back rejection. Evidence: `js/install-usb.js:128-152`, `:198-200`, `js/install.js:212-224`.
- [x] **B03 — enforce effective loader configuration.** Block installation when module switches are beyond line 40 or relevant keys/values are lost by the core's 2,047-byte read. Keep export/preview warnings distinct from install blocking. Evidence: `js/config.js:445-499`, `js/install.js:97-105`.
- [x] **B04 — canonicalize duplicate unknown-key editing.** Mixed-case duplicate keys must edit the effective line and survive reparse. Evidence: `js/config.js:300-318`, `:357-369`. **Closed 2026-12-17:** Not a bug: the old code already edits the last, effective line. Round-trip test added.
- [x] **B05 — preserve unknown-value grammar.** Handle leading `=`, `;`, `#`, whitespace, newlines, BOM/NUL and repeated parse/edit/export cycles without silently changing meaning. Evidence: `js/config-rows.js:63-70`, `js/config.js:357-381`.

## Phase 3 — emulator fidelity and lifecycle

- [x] **C01 — replay mode transitions.** Store initial MODS/STOCK mode and record/replay transitions, or explicitly forbid them during recording. Define reboot/config behavior too. Done 2026-12-17: `sim/replay.js`; `tests/sim-replay.test.js`.
- [x] **C02 — own overlay pixels safely.** Copy or acquire the C view after all possible waveform allocations; add a WASM memory-growth composition test. Done 2026-12-17: `sim/menu-host.js`; `tests/simulator.test.js`.
- [x] **C03 — cancel jog touch correctly.** Clear touch state when VINYL is disabled and always handle release; avoid stuck transport. Done 2026-12-17: `sim/deck.js`; `tests/sim-player.test.js`.
- [x] **C04 — release keys at lifecycle boundaries.** Cancel keyboard/latch ownership on focus loss, route change, reboot and mode switch; reconcile visible latches with engine state. Done 2026-12-17: `sim/engine.js`, `sim/ui.js`; `tests/sim-player.test.js`.
- [x] **C05 — enforce `browse = off`.** No browser evidence, library worker activity, screenshot success or Screenshot hint while browse is off. Done 2026-12-17: real `browse.c`; `tests/sim-modules.test.js`.
- [x] **C06 — bound and yield replay.** Limit duration/input counts/payload fields and process imported recordings in yielding chunks with cancellation. Done 2026-12-17: `sim/replay.js`; `tests/sim-replay.test.js`.
- [x] **C07 — throttle static/offscreen rendering.** Use dirty checks and visibility/lifecycle controls rather than repainting paused/offscreen frames. Keep immediate feedback on input. Done 2026-12-17: `sim/ui.js`; `tests/simulator.test.js`.
- [x] **C08 — disclose bounded logs.** Preserve or mark omitted boot evidence and include explicit truncation metadata in exports/Diagnose hand-off. Done 2026-12-17: `sim/log-panel.js`; `tests/sim-replay.test.js`.
- [x] **C09 — show the correct source.** USB2 fixtures must display USB2, not the hardcoded USB1 label. Done 2026-12-17: `sim/screen.js`; `tests/sim-player.test.js`.

## Phase 4 — accessibility, diagnostics and deployment

- [x] **D01 — make skip/focus navigation real.** `#main` must not route to Discover; move focus appropriately on section changes and mobile navigation. Evidence: `index.html:21`, `js/app.js:86-89`, `:170-171`.
- [x] **D02 — handle missing-WASM failure without unhandled rejection.** Keep the useful fallback notice and collect errors on every browser-test page/context. Done 2026-12-17: `sim/ui.js`, `js/app.js`; every page is watched in `tests/browser-check.mjs`; `tests/browser/phone.mjs`.
- [x] **D03 — retain raw log text.** Keep exact timestamps, thread IDs, whitespace and source text alongside normalized parsing fields. Evidence: `js/diagnostics-parse.js:87-90`, `js/diagnostics.js:49-54`.
- [x] **D04 — parse ready-state stems telemetry.** Match `STEMS_CACHE deck N ready: play page ...` and add real-format fixtures. Evidence: `js/diagnostics-parse.js:55-60`, `:254-258`. **Closed 2026-12-17:** Not a bug: the ready line was already parsed. Test added; negative correlation values are now read too.
- [x] **D05 — disclose preference persistence.** Explain Hints/log-panel storage scope and offer clear-preferences if retained. Evidence: `sim/ui.js:27`, `:82`, `:176-180`, `sim/log-panel.js:15`, `:48-49`, `:99-106`.
- [ ] **D06 — strengthen test/deployment contracts.** Required integrations must fail rather than skip; remove order dependence where practical; add real File System Access/FAT32 coverage, clean-checkout/subpath deployment checks, and expected release asset name/host validation. Document that live release provenance is HTTPS/digest verification, not publisher signing. **2026-12-17:** done except the skip in `tests/browser/simulator-log.mjs`; FAT32 needs a real stick.

## Phase 5: accuracy against the manual and the C

Evidence: [`AUDIT-ACCURACY-2026-12-15.md`](AUDIT-ACCURACY-2026-12-15.md). Overlaps: E03 includes A03 and C05; E08 includes C09.

- [x] **E01: switch order.** BEAT EFFECTS reads ECHO, REVERB, FLANGER; AUX reads OFF, LINE, PORTABLE. (§1 #1-2)
- [x] **E02: pad modes.** BEAT LOOP 2/4/8/16 and SLIP LOOP 1/16 to 1/2, second pages on a repeat press (HOT CUE2, BEAT LOOP2, SLIP LOOP2), slip loop limit of 8 s, pads light. (§1 #9-10, #17)
- [x] **E03: off means off.** `wave`, `keys`, `colorfx`, `menu` and `browse` set off behave as in the C. (§3 #1-3)
- [x] **E04: attribution.** "Not affiliated" and an XZ Mods (MIT) notice on every section. (§7 #1-2)
- [x] **E05: Diagnose truth.** No false errors on healthy `FLAC_STAT` and `SCHED_IDLE` lines; underruns and fallbacks shown; RESULT meanings; loader SETTING lines. (§5 #1-3)
- [x] **E06: brake.** AUX >> 2 to every deck with SHIFT held; deck 2 starts at 0; unsourced ramp times marked as estimates. (§3 #5, §4)
- [x] **E07: Beat FX.** Commit on release, 10 s timeout, switch cancels, no "?"; ranges and units per stock effect; no quantize on REVERB; SHIFT + BEAT is AUTO/TAP. (§1 #11-12, §3 #6)
- [x] **E08: play screen meaning.** A.HOTCUE white, no ELAPSED legend, device from the track, hot cues and cue triangle on the overview, address bar, loop beat count. (§2)
- [x] **E09: nothing is silent.** Every inert gesture or hold works or says it is not simulated. (§1 #13-15, §3 #7)
- [x] **E10: fxtime from `fxtime.c`.** (§3 #4)
- [x] **E11: missing controls.** CUE/LOOP CALL with halve and double, MIC section, USB STOP, headphones, meters, crossfader curve. (§1 #5-8)
- [ ] **E12: wording, labels and log lines.** The remaining nits, module init and setter log lines, Learn fixes, labelled samples. (§1 #3-4, #16, #18-19, §3 #8-10, §4, §5 #4, §6) Left: MASTER REC and TRACK MARK, the HOT CUE DELETE and IN/OUT ADJUST labels.

Needs a unit to settle, so Studio labels these as estimates: stock power-on defaults, the red tempo-range box,
HOLD time per key, Beat FX time limits per effect, and the brake ramp between its three documented points.

## Existing backlog retained

Release preparation (2026-12-18):

- [x] Compare unfamiliar settings with the loader's effective values before USB writes and show the target and settings in the review.
- [x] Fix the bundled-WASM drift test's simulated-pointer comparison and identify live build fallback status.
- [x] Add the Emulator build selector, snapshot packager, local build switching and PR/Pages workflow definition.
- [x] Expose the C-derived Beat FX and Color FX state, control positions and deck modes in the live effects panel, outside the player screen.
- [ ] Run the workflow on GitHub and enable an approved Pages publication. Test assisted writes on a physical FAT32 stick.

- Pixel/key-sequence oracle against RRMODS host-test fixtures.
- More lessons and two-finger touch coverage.
- Complete enum/range and malformed-config coverage.
- More representative real diagnostic fixtures without private paths.
- Performance timeline in Diagnose, including `PROF_AUDIO`/`PROF_XRUN` when implemented.
- Clearly labelled simulated performance samples and export of Studio's own Performance panel.
- Static link/asset checker and clean GitHub Pages deployment decision/workflow.
- Future RRMODS-only ideas: bounded Stress test diagnostics and live MODS ON/OFF soft bypass. These are not Studio implementation tasks and do not change firmware behavior here.

## Device-only CDJ View and beatmatch proposals

These RRMODS on-device features belong in separate hardware development work. Beatmatch practice is a setting inside RRMODS and uses the real loaded decks; Studio's synthetic tracks are not its implementation or evidence of hardware support.

## Verification rule for every completed item

- Add a regression test that failed before the fix where feasible.
- Run `npm run check` and the relevant browser step, then `npm run check:browser` before hand-off.
- Preserve local-file privacy, root-file allowlisting, complete effective-config validation, release integrity, explicit confirmation, backups and read-back recovery.
- Do not run RRMODS debug/research/injection scripts or modify production firmware as part of Studio work.
- Do not commit, push or create a PR unless explicitly requested.
