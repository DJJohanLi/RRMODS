# Working on RRMODS Studio

The workbench for Studio PRs: setup, recipes for common changes, a PR checklist and known gaps.
Read [`AGENTS.md`](AGENTS.md) for the hard rules and [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md)
for how the parts fit. This file does not repeat them.

Studio aims for little upkeep. It is derived from the repository: Learn, Discover's full list and the
manual from `README.md`; Configure from `source/config/RRMODS.txt`, the C source and a hand-written
schema on top; Diagnose's RESULT meanings from the README; Install from GitHub Releases; and the
emulator from the production C code. A drift test fails only where a person must act, and says what
to do. `tests/self-update.test.js` and the `self-update` browser step add a made-up module, setting
and README section to a temporary copy and prove that nothing under `studio/` has to change.

## Setup

You need Node 20 or newer. The site itself needs nothing: no npm install, no build.

| Command (from `studio/`) | What it does |
| --- | --- |
| `npm start` | Serves the repository root at `http://127.0.0.1:8080/studio/` (`PORT=` to change). While the Emulator is open it rebuilds `wasm/menu.wasm` whenever the C in `source/src`, `RRMODS.txt`, XZ's painter or `studio/wasm` changes, and the page reboots onto the new build. `STUDIO_STATIC=1` serves the bundled build only. |
| `npm run check` | Parses every `.js`/`.mjs` file under `studio/` (`tools/check-syntax.mjs`, so new folders are covered) and runs the Node tests in `tests/*.test.js`. |
| `npm run check:browser` | Starts its own static server on a free port, drives Studio in Chrome with Playwright through `tests/browser/*.mjs`, then shuts the server down. |
| `npm run verify` | `check`, then `check:browser`. Run it before every PR. |
| `npm run releases` | Rebuilds `js/releases.json` from the GitHub Releases API and the release ZIPs (`-- --offline` uses the saved list and local ZIPs). |
| `sh wasm/build-menu.sh` | Rebuilds `wasm/menu.wasm` by hand. Needs Clang with `wasm32` and `wasm-ld` (or Rust's `rust-lld`); override with `STUDIO_CLANG` and `STUDIO_WASM_LD`. |
| `node tools/pack-site.mjs --out /path/to/site` | Packages the current static Studio, its compiled WASM and the matching public docs/config. Add `--source /path/to/other/checkout --preview my-feature` on a second invocation to include another built checkout. |

**Browser check.** Playwright and Chrome are development tools only, never site dependencies.
The check finds Playwright through `STUDIO_PLAYWRIGHT` (a path to its `index.mjs`), then a normal
`import("playwright")`, then the global npm folder. It finds Chrome through `STUDIO_CHROME`, then
common install paths, then Playwright's own Chromium. It says what is missing and how to fix it.
Other switches: `STUDIO_URL` checks a server you already run, `STUDIO_STEPS=configure,install`
runs only those steps and the ones they build on, `STUDIO_SCREENSHOT=sim.png` saves the simulator.
No step may skip. An error on any page, or a request to another host, fails the check.
`node tests/static-server.mjs` serves the check's view by hand. The `deploy` and `self-update` steps
and their Node tests read the file list with `git ls-files`, so they need Git and a checkout.

**C editing.** `wasm/compile_flags.txt` gives clangd and other editors the same flags as
`wasm/build-menu.sh` (wasm32 target, `-Iinclude`, the XZ include), so the hosts show no false
errors. Keep the two in step: change one, change the other.

### PR previews and GitHub Pages

The `Studio` workflow compiles from the PR checkout, runs `npm run verify`, and produces a downloadable
`rrmods-studio` artifact. Extract it and serve its root over HTTP. The shared RRMODS version selector switches complete
snapshots so a preview's README and configuration travel with its WASM. Releases without source
remain available for installation. A PR introducing a new source
module follows this workflow automatically when its branch includes Studio.

For an approved hosted preview, a repository maintainer can enable GitHub Actions as the Pages publishing
source and manually run the Studio workflow from the default branch with `publish` enabled. The optional
`preview_ref` includes a second reviewed ref from that repository. Its tests must pass as well. The same
workflow works on a fork. When an older reviewed ref contains RRMODS source and predates Studio,
the workflow copies the current companion into its temporary checkout and builds against that source.
Only the manual publishing job needs Pages deployment permission.

## Recipes

### A new RRMODS module or setting

Rebuild `menu.wasm` (`sh wasm/build-menu.sh`) so the Emulator runs it. Nothing else is required in the Emulator,
Configure, Install, Learn or Diagnose. `js/config-derived.js` gives an unknown
key a row with its type, choices, range, default and help, read from the comment above it in
`RRMODS.txt` and from the C source (`js/config-source.js`). A key that is only in the C source appears
under Advanced, marked as possibly experimental. Derived facts only warn; they never stop an install.

Good comments make good rows: start with a short name and a colon, and list choices as
`short / medium / long` or a range as `0-100`.

Optional, to improve or hide a row:

- `js/config.js`: an entry in `SETTINGS_SCHEMA` and `FIRMWARE_DEFAULTS` (and `MODULE_KEYS` for a
  module) makes the checks strict. Then give it a place in `CONFIG_GROUPS` and a `HELP` sentence in
  `js/config-groups.js`; a test asks for both.
- `SOURCE_ONLY_KEYS` or `SOURCE_ONLY_MODULES` in `js/config-groups.js` hides a bench switch.

Manual, and a test says so:

1. **A setting already in the schema changes**: a new choice, range or C default, or it is removed.
   Edit `js/config.js`. (*drift: …no value it offers is refused*, *drift: each setting in Studio's
   schema still exists*, *bug 2a*)
2. **The emulator**, only when a new module shows as "not simulated" and you want it to run. The log's
   `STUDIO ...` line and the build's output say what is missing:
   - a player function or stock word: add it to `wasm/player.c` (`CODE[]`, `stock words`) or
     `wasm/player_fx.c`, from the address in `rr108.h`;
   - a libc or Linux call: `wasm/libc.c`, `wasm/host.c` or `wasm/include/`;
   - a whole file that cannot run in a browser: `REPLACED`, `SKIP` or `HOSTED` in `wasm/generate.mjs`.

   Optional, for help and demos: `GESTURES` and `ROW_HELP` in `sim/hints.js`, `KNOWN_MODULES` in
   `sim/module-notes.js`, `sim/explain.js`, a lesson in `js/lessons.js`, and the setting list in
   `wasm/glue/menu.c` if a lesson has to read it. Never port a module's logic to JavaScript.

### A new README feature

Nothing. Each `###` under a `##` becomes a Learn card and, when the showcase does not cover it, an entry
in Discover's "Also in RRMODS" list. Edit `FEATURES` in `js/features.js` only to give it showcase copy, a
lesson or a tool. A reworded heading keeps its lesson; only a heading that is gone for good fails
*hand-written lessons and tools point at README headings that exist*.

### A Hints gesture or a lesson

- **Hints gesture:** add a `GESTURES` entry in `sim/hints.js`: `{ title, how, module, run(ui) | lesson }`.
  Drive it with `ui.press`, `tap`, `key`, `player` and `light`, timed with `HOLD_MS` and `PAST_HOLD_MS`.
- **Lesson:** add steps to `PROGRAMS` and a line to `TAKEAWAYS` in `js/lessons.js`. Each step is
  `step(text, [data-control], done(snapshot), hint)`. The lesson id must be a feature id in
  `js/features.js`, so Learn's "Try it" links to it (`#simulate/<id>`).
- **A new control:** `c.button`, `knob`, `fader`, `switch`, `selector` or `jog` in `sim/controller.js`,
  with `{ key, channel }` (firmware key) or `{ down, up, action, deck }` (player model), plus `control`.

### A new release

1. Publish it on GitHub with its ZIP, named `RRMODS-<tag>.zip`. Install offers it at once, from GitHub's
   data alone. The version Studio shows follows the first line of `source/config/RRMODS.txt`.
2. `npm run releases` from `studio/`, to refresh the list used when GitHub cannot be reached. This is
   required only when the ZIP holds other files than the last ones, because Install refuses files it
   does not expect. A digest that disagrees stops the tool; nothing is written.

Another firmware version is a manual, reviewed change: `SUPPORTED_FIRMWARE` and `FIRMWARE_DOWNLOAD` in
`js/releases.js`, and the 1.08 wording.

### A new Diagnose log pattern

Nothing is required. `MODULE` lines of a new module show up, a line that sounds like a failure is listed
as "not recognised", and `RESULT` meanings come from the README's table. To explain a line better:

1. Add a rule to `RULES` in `js/diagnostics-issues.js`: a pattern, a level (`error`, `warning`, `note` or
   none for a healthy line) and one plain sentence. Name the C or shell line that writes it
   (`// stemsync.c:241`). The first match wins.
2. A new kind of measurement goes in `js/diagnostics-telemetry.js`, and in `exportBugReport`
   (`js/diagnostics-report.js`) if it belongs in the report. An absent line is "unknown", never success.
   If a simulated log cannot hold it, show it with `shown(report, value)`.
3. A new `RESULT` code that means failure or success: `js/diagnostics-results.js`, `resultKind`.
   Until then it reads as "not recognised", never as loaded.
4. Add a fixture line in the source's exact format to `tests/diagnostics-lines.test.js`.

### A new browser check step

Add `tests/browser/<name>.mjs` exporting `title` and a default `async function ({ browser, page, base })`,
then add its name to `NEEDS` in `tests/browser-check.mjs` with the steps whose page state it builds on
(none if it opens its own page). Every page is watched for errors; name one you cause on purpose with
`allowErrors`. Helpers are in `tests/browser/helpers.mjs`.

## PR checklist

- [ ] `npm run verify` passes. Quote its last lines in the PR.
- [ ] New behaviour has a Node test, and a browser step if it is about the page.
- [ ] Screenshots of each changed section at 1440×900 and 390×844, before and after.
- [ ] User-facing text is plain and short, with no em dashes (Configure has a test for it).
- [ ] No vendor material: no Pioneer/AlphaTheta graphics, fonts, captures, firmware or code.
- [ ] Any change to `studio/wasm/` or `source/src` comes with a rebuilt `wasm/menu.wasm`.
- [ ] USB safety rules in `AGENTS.md` unchanged; no integrity check weakened.
- [ ] `docs/ARCHITECTURE.md` updated if a contract or file's job changed.
- [ ] No runtime dependency, framework or CDN.

## Splitting Studio work into small PRs

- **One section per PR.** Discover, Learn, Emulator, Configure, Install and Diagnose have their own
  JS entry, pure modules and CSS file, so a section change rarely touches another.
- **Pure first, UI second.** Land a parser or schema change with its Node tests in one PR (for
  example `diagnostics-issues.js`), then the UI that shows it (`diagnostics.js`) in the next.
- **C host and emulator UI apart.** A `wasm/` change plus its rebuilt `menu.wasm` is one PR; the
  JavaScript that uses the new export is the next.
- **Moves alone.** A rename or file split changes no behaviour and goes in its own PR, with every
  importer updated in the same commit.
- **Data alone.** `npm run releases` output, a new fixture or a README-derived change goes on its own.
- Aim for files of 200 to 500 lines and PRs a reviewer can read in one sitting.

## Known gaps

The fresh Studio audit is in [`docs/AUDIT-2026-12-15.md`](docs/AUDIT-2026-12-15.md), and its
prioritized remediation tracker is in [`docs/ROADMAP.md`](docs/ROADMAP.md). Items below are the
remaining product/deployment backlog after that tracker.

- **Deployment.** The Studio workflow packages an allowlisted static site with matching source data, and
  tests it under a subpath. Enabling Pages and selecting the first reviewed release remain maintainer actions.
- **Emulator fidelity.** The native MODS logic runs in WASM. The stock player model still supplies the
  transport and panel behavior. A pixel or key-sequence oracle against the host-test fixtures and
  two-finger touch testing are still needed. Browser = STOCK draws no stock browsing view.
- **Lessons.** The browser check covers only the MODS browser lesson.
- **Install.** Writes are tested with real browser file handles on Chrome's private file system, and
  failures against an in-memory filesystem. Nothing tests a real FAT32 stick: its name rules, time
  stamps, slow writes and unplugging need a person with a stick.
- **Releases are not signed.** Studio trusts GitHub over HTTPS and its SHA-256.
- **Diagnose.** Fixtures follow the source's formats but are made up. Real logs (refusals, older
  formats, stems) without private paths would be better. The time limits that tie `log.txt` to
  `rrmods_log.txt` (`js/diagnostics-attempt.js`) are worked out from the code, not measured.
- **Performance: a Diagnose view over time.** Diagnose parses `CPU`, `CPU_T`, `SCREEN_STAT`/`PROF_SCREEN`,
  `PROF_AUDIO`, `PROF_XRUN` and `CFX_CPU`, but keeps only the latest sample of each and shows most of
  them only in the Markdown report. Wanted: a small timeline over the log's duration
  (player CPU %, the busiest threads, frame average and max ms, audio underruns), so a report shows
  when a spike happened, not just the last value.
- **Performance: emulator sample lines.** When `cpu_log` or `prof` is on in the simulated config, the
  emulator could write `CPU` and `PROF_*` lines in the real format, clearly marked as samples, so the
  view above can be built and tested in Studio. They must never read as measurements.
- **Performance: export Studio's own panel.** Save the Performance panel's timings (frame, C menu
  pass, painter) as a file, to compare before and after a code change on the same machine.
- **Performance: real fixtures.** Add representative `cpu_log` and `prof` excerpts from a unit to
  `tests/fixtures/`, without private paths, once someone captures them.
- **Tooling.** Keep the development server loopback-only and the shared public-file allowlist narrow.
