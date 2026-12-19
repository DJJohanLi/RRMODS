# RRMODS Studio

A static, local-first companion for **RRMODS** on the **Pioneer XDJ-RR, firmware 1.08 only**.

Learn the controls, practise the real RRMODS C menu in a browser, create `RRMODS.txt`, prepare a USB carefully, and inspect local diagnostic logs. Studio does not change the RRMODS firmware or its release/install format.

## Open Studio

From `studio/`, run:

```sh
npm start
# Open http://127.0.0.1:8080/studio/
```

The local server exposes only public Studio inputs, accepts loopback host names and rebuilds the emulator as source changes. If you have a packaged Studio site from CI, you can also serve that extracted directory with a static HTTP server. A static deployment needs no runtime npm dependencies, framework or backend and works under a GitHub Pages subpath.

ES modules require HTTP(S); double-clicking `index.html` is not supported. Serve WASM with `application/wasm` where your host requires an explicit MIME mapping.

## Sections

- **Discover** compares stock and MODS capabilities and links to practice.
- **Learn** lists every feature from the RRMODS manual (`README.md`) with how to use it, and shows the full manual in the page.
- **Emulator** runs the RRMODS C code (menu, MODS browser, 3-band waveform) on a simulated XDJ-RR, with lessons that respond to your input and tools for developers.
- **Configure** starts from the release `source/config/RRMODS.txt` and imports, reviews, previews and exports settings while retaining unknown entries and comments. A module or setting Studio has never heard of gets a row by itself, from the comments in that file and the C source.
- **Install** guides manual USB preparation and offers verified writes where the browser supports them.
- **Diagnose** shows startup, module status and recovery steps with local raw evidence and a redacted report export. It uses only the last start in the files, and says when `log.txt` and `rrmods_log.txt` are from different ones. The emulator's log opens here too, marked as simulated.

## Emulator

`wasm/menu.wasm` is RRMODS' production C code compiled to WebAssembly: its core and every module that
can run without sound, reading your `RRMODS.txt` after the loader's filter. It runs on a simulated
player (`wasm/player.c`) that answers at the addresses the modules use. A new module, setting or menu
row appears after a rebuild, with no Studio edit. A module Studio cannot run, such as FLAC playback,
is listed as not simulated. The emulator sends firmware-shaped key events on a virtual clock and
composites the overlay plane over the play screen with its one global alpha, as the unit's i.MX
overlay does.

Studio supplies everything the player would: the stock play screen layout (redrawn, no vendor
graphics), synthetic tracks, transport, tempo, loops, pads and cue behaviour. It is **not**
firmware emulation and there is no audio. Controls with a known firmware key ID send it.
PLAY, CUE, SYNC, TEMPO and loops have no known ID, so they drive the Studio player model.
Faders and EQ knobs are drawn but not simulated.

### Using it

- **MODS / STOCK** switches the same decks between RRMODS (booted with your `RRMODS.txt`) and
  the player as shipped. Use it to see exactly what a mod changes.
- **RRMODS version** selects the live local source, saved WASM, or a published source preview when available.
  Releases without source are listed for installation only. Each hosted preview has its matching C build, defaults and manual. Switching to another
  build starts a new emulator session.
- **Live effects** shows the selected Beat FX and depth, Color FX and shared Parameter knob, and each
  deck's active Slip, reverse, loop and stems state. Values describe simulated control settings.
  The panel can be collapsed from More. Studio has no audio engine or audio-level measurements.
- **Open MODS menu** presses SHIFT + MENU for you. **Hints** shows what you can do right now,
  explains the highlighted menu row, and has **Show me** demos that press the real controls.
  Guided lessons appear at the top of the Hints panel.
- **HOLD** (or the H key) makes buttons stay down until clicked again, so one pointer can
  press SHIFT + MENU, both BEAT arrows, or hold a Color FX button for a bank change.
  Alt + click latches a single button.
- A press that changes nothing on screen says why in the message line. Example: MENU alone
  opens the player's own settings screen, which Studio does not draw.
- Dimmed controls (trim, EQ, faders, crossfader, master) are drawn but not simulated: there is
  no audio. The panel follows the manual's layout and scales to fit the window.
- The rotary selector turns with the scroll wheel, a drag or the arrow keys. On the play screen
  it zooms the waveforms, as on the unit. **Big screen** (F, Esc to leave) makes the screen large
  and the controls compact. **More** has Screenshot, Reboot, Pause clock, the developer panels
  and the keyboard keys.

### For developers

- `npm start` serves Studio and rebuilds `menu.wasm` from your checkout whenever the C in
  `source/src`, `RRMODS.txt`, XZ's painter or `studio/wasm` changes. The page reboots onto the new build
  and its badge says which build is running. If the build fails, the terminal shows the
  compiler output and the page keeps the last good build (or the bundled one). Set
  `STUDIO_STATIC=1` to serve only the bundled file.
- The Studio GitHub Actions workflow builds the checkout and runs the browser and Node tests for each PR.
  Download its `rrmods-studio` artifact, unzip it and serve that directory locally for a preview. A reviewed
  Pages publication can also include one additional preview ref in the shared RRMODS version selector. Each packaged build offers its corresponding source archive and GitHub revision in Licences and notices. See the contributor guide.
- **Developer** shows the event log, with every key event and the C code's own log lines;
  outlines each control with its firmware key ID; boots any `RRMODS.txt` with module
  overrides; and records and replays input. A recording is the input stream on the virtual
  clock, so it replays identically.
- **Performance** times each frame in this browser: the C waveform painter, the C menu
  passes, the overlay composite and the whole frame, with a 10 s stress test. Compare a
  change before and after on the same machine. These are not XDJ-RR timings.

## USB safety

Only root `autoexec.bin` and `RRMODS.txt` are targeted. Studio never formats, partitions or recursively deletes a drive. It requires a full USB backup acknowledgement, inspection, an explicit plan and confirmation, SHA-256 verification against the chosen release, known-file backups and read-back verification. The release configuration header must explicitly name firmware 1.08. Settings the player would reject, cut or never receive stop the install with the reason.

A ZIP is accepted only as `RRMODS-<tag>.zip` from the RRMODS release page. The SHA-256 comes from GitHub over HTTPS and must match Studio's saved list where both have it. RRMODS releases are not signed, so this shows the file is the one published there, not who built it.

Install lists RRMODS releases from the GitHub Releases API, the only request Studio makes to another site. It sends nothing about you. Offline or rate-limited, it uses `js/releases.json`. When a release ships, run `npm run releases` from `studio/` to rebuild that file; it checks every ZIP against GitHub's SHA-256 and records its file list and stated firmware.

Studio has no account and no tracking. The browser keeps two emulator choices (Hints, and the log strip open or closed) in local storage; the footer has a button that clears them. Settings and logs are never stored.

Direct filesystem writing requires File System Access support in a secure context (normally Chromium). Other browsers get local release/config verification and manual instructions. A file read-back is not proof of hardware injection, playback timing or safe use during a set.

Keep a full USB backup and a known-good stick. Test at home before using RRMODS live. Power off/on returns the player to stock firmware.

## Development checks

Studio has its own test suite and does not invoke RRMODS debug, research, injection, hardware or full-build scripts.

```sh
npm run check            # every JS file parses, and the Node tests pass
npm run check:browser    # Studio in Chrome, on its own temporary server
npm run verify           # both
```

[`CONTRIBUTING.md`](CONTRIBUTING.md) covers setup (Playwright and Chrome for the browser check), recipes for common changes, the PR checklist and known gaps.

## Rebuild the C code

The bundled `menu.wasm` lets Studio run without a compiler. After changing the C code, either
let `npm start` rebuild it, or run:

```sh
sh wasm/build-menu.sh
```

This compiles RRMODS' core and modules with Studio's simulated player and a small freestanding
libc. It does not build the injected RRMODS library. It needs Node, Clang with `wasm32` support and
`wasm-ld`, or Rust's `rust-lld` instead. Override the tools with
`STUDIO_CLANG` and `STUDIO_WASM_LD`. `npm test` fails if the bundled file is older
than the C, so rebuild it with any change there.

See [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) for the design, ecosystem lessons, evidence standards and future extension contracts, and [`CONTRIBUTING.md`](CONTRIBUTING.md) for the workbench and known gaps.

## Attribution

RRMODS is made by **Johan Li and contributors**, co-authored by **Claude**. Studio is an independent companion, not affiliated with or endorsed by Pioneer DJ or AlphaTheta. RRMODS is GPL-3.0-or-later; [`NOTICES.txt`](NOTICES.txt) holds the notices for the third-party code in `menu.wasm`.
