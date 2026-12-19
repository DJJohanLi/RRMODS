# RRMODS Studio architecture

Studio is a static companion for RRMODS on the XDJ-RR with firmware 1.08. Serve the public files from the repository layout so relative links resolve to the original manual, release and artwork.
Studio runs without a build step, backend, account, analytics or external runtime assets.
The browser holds files and session state until the user exports them or explicitly confirms
a supported USB write.

## Application structure

| Section | Entry point (mounts) | Pure modules (Node-tested) | Styles | Responsibility |
| --- | --- | --- | --- | --- |
| Discover | `js/features.js` `mountFeatureShowcase` | | `css/discover.css` | Compare stock and MODS capabilities and link to practice. |
| Learn | `js/features.js` `mountFeatureDirectory`, `js/manual.js` (`manual-contents.js`) | `js/readme.js`, `js/markdown.js` | `css/learn.css` | Feature cards derived from `README.md` at runtime, and the README rendered as the manual. |
| Emulator | `sim/ui.js` `mountSimulator`, `js/lessons.js` | `sim/engine.js` and friends | `sim/simulator.css`, `sim/panel.css` | Run the RRMODS C code on a simulated XDJ-RR, with lessons, a log strip and developer tools. |
| Configure | `js/config-panel.js` (`config-rows.js`, `config-banks.js`, `config-review.js`) | `js/config.js`, `js/config-groups.js`, `js/config-details.js`, `js/config-derived.js`, `js/config-source.js`, `js/config-install.js`, `js/config-io.js` | `css/configure.css` | Edit, review, validate and export `RRMODS.txt`; pass supported visual settings to the simulator. |
| Install | `js/install.js` (`release-picker.js`) | `js/releases.js`, `js/release-verify.js`, `js/install-plan.js`, `js/install-usb.js`, `js/zip.js` | `css/install.css` | Guide manual preparation and optionally verify a ZIP and inspect or prepare a selected USB directory. |
| Diagnose | `js/diagnostics.js` | `js/diagnostics-parse.js`, with `-lines`, `-attempt`, `-issues`, `-results`, `-telemetry` and `-report` | `css/diagnose.css` | Explain local logs, show evidence and explicitly export a redacted Markdown report. |

Shared: `js/dom.js` (`el`, `routeLink`, `escapeHtml`, `download`), `js/repo-files.js` (fetching `README.md`,
the release `RRMODS.txt` and the C source), `js/preferences.js`, `js/lightbox.js` and `css/base.css`. Each file starts with a short header
saying what it owns.

`js/app.js` holds one `SECTIONS` table (route, root element, mount function). It mounts a section the
first time its route is shown and preserves its in-memory state across navigation. A mount function
returns the section's API object, kept in `mounted[route]`. Navigation moves focus to what it shows: the
linked heading or card, the emulator itself (its shortcuts need focus), else the section's title.
Examples include `#emulate/color-fx` for a lesson, `#learn/keys` for a feature entry,
`#learn/manual/troubleshooting` for a manual section (older `#learn/reference/<section>` links still land) and
`#configure/menu_alpha` for a setting.
A lesson reboots the emulator with the current `RRMODS.txt`. Leaving Emulator pauses its virtual clock.
The emulator's log strip hands its `rrmods_log.txt`-format text to Diagnose through
`mountSimulator(root, { onOpenLog })`; `app.js` routes it to `mounted.diagnose.loadLog(text, { source: "simulator" })`.
A manual heading stays at the top while README images above it load (`manual.js` re-targets the scroll).
While reading, `manual-contents.js` marks the Contents entry in view (`aria-current="location"`) and
keeps the address bar on that section with `history.replaceState`, which adds no history and does not
route; a pinned deep link keeps its address until the reader scrolls.
Configure's "Install with these settings" sets Install's "Use the configuration from Configure". Install
reads Configure through `getConfig()` (`{ text, changes, problem }`) when it verifies and again when it
plans, and an edit in Configure drops an earlier verification and closes an open review, so the stick
gets the latest text. `confirmInstall` runs the same check (`recheck`) once more right before its first write.

### Learn reads the README

Learn has no copy of the manual. `js/readme.js` fetches `README.md` and derives the feature cards:
each `###` heading is a card under its `##` section, with the section's first sentences as the
summary and the matching row of the README's first table as "How". `##` sections without `###`
headings are listed after them. `js/features.js` keeps only what the README lacks: Discover's
showcase copy and the lesson or tool for a feature, tied to README heading ids. The manual view
renders the same file with `js/markdown.js` and links setting names to Configure when the release
`RRMODS.txt` or the schema has them. A new README feature appears without a Studio edit, also in
Discover's "Also in RRMODS" list. A reworded heading falls back to the closest title.

### What follows the repository, and what does not

| Source | Read at runtime for |
| --- | --- |
| `README.md` | Learn, the manual, Discover's list, Configure's Details, the meaning of `RESULT=` codes |
| `source/config/RRMODS.txt` | Configure's start state, rows and help for new keys, the version Studio shows |
| `source/build.sh` and the C files it lists | Configure's rows for modules and settings not in `RRMODS.txt` |
| `source/src` through `wasm/menu.wasm` (read when it is built) | The emulator: every module with its text and default, the MODS menu's rows, effect names, brake steps |
| GitHub Releases | Install's versions, digests and notes |

Written by hand on purpose: the settings schema (strict checks and better wording for known keys), the
showcase and lessons, the emulator's stock player, demos and lessons, and everything a write depends on: the two root files,
the release file allowlist, the release host and name, and firmware 1.08.

`tools/pack-site.mjs` collects the static site's public inputs from the selected checkout and builds a
catalogue of complete snapshots. `builds.json` identifies each build by source version and commit and
links to other approved snapshots if present. `js/release-picker.js` is shared by Emulator, Configure
and Install, and navigates between complete snapshots. Releases without
a source build are available in Install and disabled in the other two views, with source availability
help. In local development the picker switches between live source and the saved WASM.
The `Studio` Actions workflow rebuilds and checks the WASM before it packages a site. Each snapshot contains a corresponding source archive from the same build inputs and links to it and its Git revision in Licences and notices.

## Emulator

```
 RRMODS.txt ─ loader.js ────────┐                       sim/ui.js (mount, frame loop)
                                ▼                         │
 controls.js / controller.js ─► engine.js ─ key() ───────► menu-host.js ─► menu.wasm
   (buttons, jog, selector,     │  virtual clock, player     (StudioMenu)     RRMODS' core and modules
    HOLD latching)              │  HOLD, long presses          ▲  │           (production, unchanged)
                                ├─ deck.js, pads.js ── state ──┘  │              │ player addresses
                                │  transport, tempo, loops  ◄─ jumps, slip, brake ▼
                                │                                             player.c, player_fx.c
                                └─ screenState() ─► screen.js ─► wave.js ─► wave.c, layered_wave.c (XZ)
                                                     stock layout   lanes, overview
                                                     + fb1 overlay at its global alpha
```

- **C code in WebAssembly.** RRMODS' own core (`rrm_core.c`) and modules run on a simulated player.
  `wasm/generate.mjs` reads the module list, the settings' comments and the C when the build runs, and
  adapts two things only: a call through a fixed player address goes to `sim_find()`, and a thread's
  endless loop runs one pass per wake-up. `wasm/player.c` (engine, decks, keys, LEDs, frames) and
  `player_fx.c` (Beat FX, Color FX, mic, AUX) put the stock words and objects the modules check at their
  real addresses in low memory and stand in for the functions behind them. What those do follows the
  manual and the modules' notes, or is labelled an estimate. `host.c` is Linux: clock, files, threads, log,
  hooks. `library_host.c`, `screen_host.c` and `stems_host.c` stand in for the sticks, the fb1 device (RRMODS' own
  `display.c` drives it) and the stems audio. `glue/*.c` is added at the end of the C file it is named after, to
  export its tables; a file its glue no longer fits is built without it, and the build says so.
- **Old and new source.** Studio follows the source it sits next to, also one without a newer feature. Look at the
  source (`#ifdef` on a header's guard in `glue/`, `hasModule()` in the tests), never at a version number. Tests of a
  feature skip only when its module or page is not in the source.
- **Code Studio cannot run.** A module that does not compile, refuses the simulated player or calls a
  function it lacks still starts as ON, so the rest of RRMODS sees what it would on a unit. It is marked
  "not simulated", the log says why (`STUDIO ...`), and Hints shows its text from `RRMODS.txt` or
  `modules.c`. A fault while running restarts RRMODS without that module; the decks play on.
- **Input.** `sim/input.js` holds the firmware key IDs and operations. `StudioEngine.key()` sends each
  event through the key stream RRMODS hooks, then to the player model if no module kept it. The engine
  sends the player's HOLD at 330 ms, except for a key a module kept (`input.h`) and the mixer section.
- **JavaScript models the stock player only**: transport, cues, loops, pads, long presses and the panel's
  switches, after the Operating Instructions. Deck state is pushed to the C before each call; slip,
  reverse, brake, jumps and loads are taken back after it.
- **Screen.** `sim/screen.js` redraws the stock 800×480 layout: waveform window 536×268 at
  132,18, lane centres 65 and 201, playhead at column 268 (CENTRE) or 144 (LEFT), Beat FX
  panel, deck panels from y 312 with 300×34 overviews. It then composites the plane the C code
  drew at the plane's position with one global alpha. A frame is drawn only when `screenKey()` changed and the
  player is in view.
- **Determinism.** Nothing reads wall-clock time except the frame loop, which only decides how
  far to step: the clock moves in fixed 5 ms steps, with the C passes every 15 ms. `reset`, `step`, `key`,
  `player` and `snapshot` are deterministic, so a replay (`sim/replay.js`) reproduces a session exactly. `StudioMenu.start` restores pristine
  WASM memory instead of re-instantiating; caches that live in that memory check
  `menu.generation`.
- **Tools.** `sim/perf.js` times each frame (C painter, C menu passes, composite). `sim/dev-panel.js`
  shows key events and C log lines, firmware key IDs on the controls, boot with any config, and
  record/replay. `dev-server.mjs` with `dev-menu.mjs` rebuilds `menu.wasm` from the checkout.

`js/lessons.js` advances steps from `snapshot()` (the C menu's page, row label, edit state and
settings, plus the deck models) and highlights the controls named by `data-control`.
Walkthroughs for hardware-only behaviour use a manual Next button.

### Sources for the preview

- The control labels and grouping follow the XDJ-RR Operating Instructions (Pioneer DJ, DRI1568-A, 2018),
  "Part names and functions": power and USB sections p. 10, deck section p. 11, browse section p. 16,
  mixer/effect section p. 23. Display icons are on p. 32. The manual is cited, not bundled. (The
  hardware-diagram PDF cited here earlier now redirects to a generic support page.)
- The [RRMODS manual](../../README.md) and [release configuration](../../source/config/RRMODS.txt) establish supported behavior, shortcuts and bank assignments.
- [XZ Mods release notes](https://github.com/OpticMystic/XZ-Mods/releases) are a reference for a compact Beat FX readout and distinct deck layouts.
- [XDJ-700 Mod Studio](https://github.com/inter55/xdj-mod-studio) distinguishes RGB and 3-band drawing and labels emulator versus hardware evidence. Studio uses original graphics.
- [DeckVolve](https://github.com/DeckVolve/emulators#mods) separates waveform refresh and live clocks from hardware mods. That distinction informs the emulator redraw rules.

The Studio notation bug came from fixture defaults and conversion code. The separate [RRMODS hardware report #1](https://github.com/DJJohanLi/RRMODS/issues/1)
concerns stock browsing on the device.

## Configuration, USB and logs

The config model preserves comments, unknown keys, ordering and duplicates where possible.
`config.js` is an overlay, not a gate: `config-derived.js` describes a key it lacks from the
comments in `RRMODS.txt` and the C source, and such facts only warn. Configure starts from `source/config/RRMODS.txt`, so Studio must be served from the repository
root; keys missing from the file use the player's built-in defaults. The reviewed raw export and
the "Export loader copy" button in Review serve different purposes. The latter
reflects the loader's character filter and 40-line limit. Both show a warning when the
sanitized file exceeds the core's 2,047-byte read. Before an install, `config-install.js` turns
those warnings into refusals: an invalid known setting, or any setting the loader or core would drop
or change, stops it. Unfamiliar settings can be installed when their effective values are preserved.

Install defaults to the active source's published release when available, otherwise the newest
installable stable release. The shared selector starts with the saved catalogue and asks the GitHub Releases API for tags, dates, notes and each ZIP's published
SHA-256; when GitHub cannot be reached it uses `js/releases.json`, which `npm run releases`
(`tools/update-releases.mjs`) rebuilds from the same API and the release ZIPs. That file also
holds each version's ZIP file list and the firmware its RRMODS.txt states. Studio checks a
ZIP against that version's SHA-256, its own allowed entries and per-entry CRC
(`js/zip.js`). Only `RRMODS-<tag>.zip` on the RRMODS release page counts, and where GitHub and the
saved list disagree on a digest, the version cannot be installed. The verified archive must explicitly
name firmware 1.08 in its configuration header, and conflicting firmware metadata blocks installation. Releases are not signed, so trust
ends at GitHub. The ZIP provided with the site can be verified directly; a downloaded ZIP can also
be imported. The same verified files provide a standalone RRMODS.txt download, with the chosen
configuration applied. Configure settings are offered only for the active source release. In browsers with File System Access, the
assisted flow requires a full backup acknowledgement, a fresh target inspection and explicit
confirmation of the named-file manifest. It verifies all known-file backups before changing
the USB root, then reads the changes back; a read-back that fails or cannot be done ends in recovery
steps, never in success. It only targets `autoexec.bin` and `RRMODS.txt`
plus their named backups. Firmware version, FAT32 format and on-device boot are manual checks.

Diagnose reads the newest attempt in `log.txt` and the newest start in `rrmods_log.txt`.
`diagnostics-parse.js` compares their version, process number and times since power-on. Only a core
log from the same start can confirm an attempt; one from another start is left out and said to be. A
load counts as confirmed when its own `CORE=READY` or a matching `CORE_READY` says so and no failed
`RESULT` follows. A log that stops early, was shortened (`# studio: N lines omitted`) or reached the
core's 512 KB limit never reads as a clean success. `diagnostics-rules.js` sorts single lines into
failed, check, note and not recognised.

It presents startup, loaded and refused modules, lines to check, recovery and raw evidence in that
order. It keeps `RESULT=` codes and distinguishes `INJECT_OK` from `CORE_READY`. Raw logs are only
displayed locally. The user can review and explicitly save the redacted report. A log from the
emulator is labelled "From Studio's emulator (simulated player)." It has no loader `log.txt`,
injection, firmware identity, CPU or RAM lines; those read as "not part of a simulated log",
never as failures or missing evidence.

## Checks

`npm run check` parses every Studio JavaScript file and runs the Node tests; `npm run check:browser`
drives the site in Chrome; `npm run verify` runs both. Setup, recipes and the PR checklist are in
[`CONTRIBUTING.md`](../CONTRIBUTING.md). Browser tests use synthetic fixtures. USB writes run
against Chrome's private file system, and their failures against an in-memory one; a real FAT32 stick is
not covered. `tests/site.test.js` and the `deploy` step check a clean checkout below a subpath, offline. Studio work leaves the production build, hardware scripts and
firmware untouched.
