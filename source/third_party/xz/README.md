# Code from XZ Mods

XZ Mods / xdj-xz-toolkit by VJ.Tools (https://github.com/OpticMystic/XZ-Mods,
`source/xdj-xz-toolkit/mods`), MIT License, see `LICENSE` in this folder. XDJ-RR Mods as a whole
is GPL-3.0-or-later; the MIT notice stays with these files. This public tree holds only the XZ
files the build uses (`pdb/` and five `ui/` files), all MIT. The build's licence gate
(`tools/xz_sync.sh spdx`) still refuses any MPL-licensed file.

## Layout

| Path | What |
|---|---|
| `upstream/` | **Pristine copies**, byte for byte (CRLF kept; `.gitattributes` marks them `-text`). Same paths as XZ's `mods/` folder. Never edit these. |
| `UPSTREAM.lock` | The XZ commit and a SHA-256 for every file in `upstream/`. |
| `VENDOR.list` | Which XZ files are vendored (`pdb/` and the five `ui/` files listed under "What the build uses today"). |
| `patches/` | Our changes, one `git am`-style patch each, applied in order at build time. |

`build.sh` runs `tools/xz_sync.sh prepare build/xz` (verify the lock, copy, apply the patches) and
compiles only the XZ files it lists from `build/xz/`. `tools/xz_sync.sh spdx` refuses any listed file
or included header with an MPL licence identifier.

Pinned commit: **983a9cd** (branch `beta`, 0.5.1-Beta.2, 2026-11-06).

Re-vendoring a newer XZ: `tools/xz_sync.sh sync <XZ-Mods checkout at the new commit>`, then
`sh build.sh`. A patch that no longer applies is the only manual work. A patch upstream has merged is
deleted.

## What the build uses today

- `pdb/pdb.c`, `pdb/pdb.h`, `pdb/unicode_fold.h`: rekordbox export.pdb (DeviceSQL) reader.
- `ui/layered_wave.c/.h`, `ui/layered_wave_source.c/.h`: 3-band scrolling waveform renderer and
  USBANLZ (PWV7) loader.
- `ui/pixel_font.h`: 5x7 bitmap font.

`pdb/` also keeps XZ's own pdb tests and tools (`test_pdb.c`, `pdb_dump.c`, `*.py`), used by
`tools/xz_tests/`. XZ's browser shell is not included here.

## Our patches

1. `0001-pdb-row-index-size.patch`: rekordbox writes the last, partial row-index group of a page
   only as large as it needs (4 + 2 bytes per row), not 36 bytes. Assuming 36 made the last row of a
   full page overlap the index, and the whole page was rejected as corrupt. On a real 752-track
   export that dropped 6 artwork pages and 1 album page (636 artwork paths, 88 album names).
   **For upstream.**
2. `0002-pdb-name-id-index.patch`: one sorted id index per name table, built once in `pdb_open`,
   so a track's names are found by binary search (5.6–13 s → ~30 ms for 752 tracks on the
   XDJ-RR). Without arena room the old walk is used. **For upstream.**
3. `0003-rr-layered-wave-no-stems.patch`: leaves the OverCue stems loader out of
   `layered_wave_source.c` (it needs `audio/overcue_file.c` and its libraries). RR only; dropped when
   stems arrive.
4. `0004-rr-layered-wave-index-per-usb.patch`: one USBANLZ index per USB root, built ahead (d22).
5. `0005-rr-layered-wave-outside-contents.patch`: tracks outside `/Contents/` find their analysis
   (d30 step 7).
6. `0006-pdb-analyze-path.patch`: the track row's string 14, the analysis path
   (`/PIONEER/USBANLZ/.../ANLZ0000.DAT`), as `analyze_path`; optional (empty when it doesn't decode).
   Lets the 3-band open a track's analysis directly instead of walking every folder (d34).
7. `0007-anlz-ppth-32bit-sizes.patch`: size checks in the PPTH reader that wrapped on the unit's
   32-bit `size_t`; a damaged ANLZ0000.DAT could make it read outside the file's buffer.
   **For upstream.**
