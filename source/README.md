# RRMODS source code (v1.1.0)

RRMODS adds features to the Pioneer **XDJ-RR (firmware 1.08)**: Beat FX and Color FX, the
on-screen MODS menu, the 3-band waveform, FLAC playback, stems and more. It runs from a USB
stick and lives in RAM only. Nothing is flashed, and the unit is back to stock after a power
cycle.

This folder holds the source code of the released `RRMODS-v1.1.0.zip`. To use RRMODS you don't
need it: download the release zip and follow the main [README](../README.md).

> Not affiliated with or endorsed by Pioneer DJ or AlphaTheta.

## Layout

```
build.sh              builds and tests everything (see "Building")
config/RRMODS.txt     the default settings file that goes on the stick
src/
  core/               module loading, settings, log, hooks, shared services
  loader/             rbp_inject and autoexec.sh: load the library into the running player
  platform/           shared access to the player: decks, display, input, media
  abi/rr108.h         every firmware 1.08 address and stock value the code checks
  mods/<name>/        one folder per feature module
tests/                the test bench, run under qemu by build.sh
tools/                packing, release, secret-check and research helpers
third_party/          XZ Mods files (MIT) with our patches, and dr_flac
```

## How it works, in short

`autoexec.bin` on the stick starts a small loader. The loader injects the RRMODS library into
the running player process (`rbp`) with ptrace. Each module checks that every address and
instruction it touches holds the expected stock value (`src/abi/rr108.h`), and only then
patches it, in RAM. A module that finds anything unexpected refuses and leaves the unit
stock; the other modules carry on. `RRMODS.txt` on the stick switches modules on and off.

## Building

Needs Ubuntu 24.04 (or similar) with:

```sh
sudo apt-get install gcc-arm-linux-gnueabi libc6-dev-armel-cross qemu-user-static ffmpeg lame
pip install cryptography pycdlib
```

A **device build** needs two things this project does not and will not distribute:

- `RR_RUNTIME`: a folder with `libc.so.6`, `libpthread.so.0`, `libm.so.6` and `ld-linux.so.3`
  taken from your own unit's firmware (glibc 2.13);
- `RR_KEY`: your own XDJ-RR key file for the `autoexec.bin` encryption.

```sh
RR_RUNTIME=/path/to/unit-libs RR_KEY=/path/to/key sh build.sh
```

The output is `build/autoexec.bin` and `build/RRMODS.txt`. Copy both to the root of a stick.

Without them you can still compile everything and run the whole test bench. This checks the
logic only; the library it makes will not load on a unit:

```sh
mkdir stand-in && for f in libc.so.6 libpthread.so.0 libm.so.6 ld-linux.so.3; do
  cp -L /usr/arm-linux-gnueabi/lib/$f stand-in/; done
BENCH_ONLY=1 RR_RUNTIME=$PWD/stand-in sh build.sh
```

Never commit a key, firmware, the unit's libraries or `rbp`. Run `tools/check_no_secrets.sh`
(with `RR_KEY=...` set) before every commit.

## Contributing

Read [AGENTS.md](AGENTS.md) first. It has the rules, the build and test cycle and how to add a
module, for people and for AI coding assistants alike. Every change to the library needs a
run on a real XDJ-RR: the bench cannot do real injection.

Build IDs such as `d24` or `d38` in comments name the development builds a change was made
and tested in.

## License

RRMODS is free software: **GPL-3.0-or-later**, see [LICENSE](LICENSE).
Third-party code keeps its own licence: XZ Mods (MIT, © 2026 VJ.Tools, `third_party/xz/LICENSE`)
and dr_flac (public domain or MIT-0, `third_party/dr_libs/LICENSE`). See
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

This folder contains no Pioneer / AlphaTheta firmware, code, keys, libraries or graphics.

Made by **Johan Li**. Co-authored by **Claude** (Anthropic's AI assistant).
