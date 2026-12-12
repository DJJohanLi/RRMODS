# AGENTS.md: working on RRMODS

Instructions for anyone changing this code, human or AI coding assistant. Read this before the
first edit. The overview and build commands are in [README.md](README.md).

RRMODS is a shared library injected into the Pioneer XDJ-RR's player process (`rbp`,
firmware 1.08, ARM, glibc 2.13). It patches the player in RAM only. A mistake here can crash
a DJ's player in the middle of a set, so the rules below are strict.

## Hard rules

1. **RAM only.** Never write to the unit's flash. Never kill or restart `rbp`. A power cycle
   must always return the unit to stock.
2. **Check before patching, all or nothing.** Before a module changes any code word, vtable
   slot or table, it checks that every one of them holds the expected stock value. If any
   check fails, the module patches nothing, logs why and refuses; other modules carry on.
   Use `rrm_patch_all()` for vtable patches.
3. **Every firmware address and stock value goes in `src/abi/rr108.h`**, nowhere else. Mark
   each meaning you give a field or call as CODE (seen in the disassembly where it is used)
   or *unconfirmed*. Don't state guesses as facts.
4. **Device glibc is 2.13.** Every import must exist there; `build.sh` checks this. Host
   headers bind some calls to newer symbols (`prctl`, `stat`, `atol`, `strtol`, `sscanf`,
   `time`): use the raw system call, parse by hand, or `src/core/compat_time.h`.
5. **Export nothing** into rbp's symbol namespace. The build uses `-fvisibility=hidden` and
   checks it.
6. **No secrets or vendor material in the repository:** no keys, firmware, `XDJRR.UPD`,
   the unit's libraries, `rbp` or Pioneer / AlphaTheta code and graphics. Run
   `tools/check_no_secrets.sh` (with `RR_KEY=...`) before every commit.
7. **Third-party code:** files in `third_party/xz/upstream/` are pinned, byte-identical copies
   of XZ Mods (checked against `UPSTREAM.lock`). Never edit them; put changes in
   `third_party/xz/patches/`, which `tools/xz_sync.sh` applies at build time. MPL-licensed
   files are refused by the build. New code must be GPL-3.0-or-later or compatible, with its
   licence notice kept.
8. **Light logging.** The log is kept in RAM (tmpfs) and stops at 512 KB; the loader copies it to
   the stick (`RRMODS_LOG/`). Log summaries
   and rate-limited lines, never one line per frame or audio block. A rate limit must still
   keep everything a test needs.
9. **Audio thread: no locks, no allocation, no log.** Do slow work on the poll thread or a
   module's own thread; count on the audio side and log the totals elsewhere.

## Build and test cycle

1. Make the change. Keep it small and in one module where possible.
2. Add bench checks for every new behaviour (see "The test bench").
3. Run the full bench: `BENCH_ONLY=1 RR_RUNTIME=<stand-in libs> sh build.sh` (see README).
   All checks must pass. It takes about 20 minutes on two cores; while working, run only the
   harness mode you touch:
   `cd build/test && qemu-arm-static -L "${ARM_SYSROOT:-/usr/arm-linux-gnueabi}" ./harness <mode>`.
4. For a test on a unit: give the build its own ID in `src/core/rrm.h` (`RRM_BUILD`), make a
   device build with the real `RR_RUNTIME` and `RR_KEY`, and run it on an XDJ-RR. The bench
   can't do real ptrace injection, so every library change needs a hardware run. State what a
   build should do as "expected" until the hardware run shows it.
5. Before committing: `tools/check_no_secrets.sh`.

## The test bench

`tests/harness.c` recreates, at the player's fixed addresses, every function, vtable slot and
record the library touches. It loads the real library under qemu and drives each module, one
run per mode (the list is `MODES` in `build.sh`). Each module has a normal mode and usually a
`_refused` mode that changes a stock value and checks that the module refuses cleanly. Most module
tests are in `harness.c`; the bigger ones are in `tests/harness_<name>.c`, included by it. Separate unit tests
(`cfx_test`, `stemcache_test`, `stemmix_test`, `stemsync_test`) cover the DSP and stems code.

## Adding a module

1. Create `src/mods/<name>/<name>.c` and define
   `const rrm_module rrm_mod_<name> = { "<name>", def_on, init, poll, dynamic };`
   (`rrm_module` is in `src/core/rrm.h`). `init` returns 0 when installed, anything else when
   it refused; `poll` runs every 250 ms on the poll thread (optional).
2. Register it in `src/core/modules.c` (order matters: earlier modules see keys first) and add
   the source file to `SRCS` in `build.sh`. There are `RRM_MAX_MODULES` slots.
3. Read settings with `rrm_cfg()` / `rrm_cfg_on()`; the key is the module's name. Document a
   new setting in `config/RRMODS.txt`, off by default unless it is finished and tested.
4. Put every address and stock value in `src/abi/rr108.h`; add a `<name>` and a
   `<name>_refused` mode to the bench.

## Style

- C (gcc's default GNU C17) for the ARM cross compiler `arm-linux-gnueabi-gcc`; no C++ runtime.
- New source files start with a short header: what the file is, then
  `Copyright (C) 2026 Johan Li and contributors.` and `GPL-3.0-or-later`.
- Comments say what the code does and why, with exact numbers: addresses, sizes, timings.
- Commits: one topic each; the body says what changed and the bench result
  (e.g. "Bench: all checks green").
