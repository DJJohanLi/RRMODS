# dr_flac (FLAC decoder)

`dr_flac.h` is the single-header FLAC decoder from
[mackron/dr_libs](https://github.com/mackron/dr_libs), commit
`dfe8377631000664666519fdb83da193fd8037f4` (v0.13.4), the same copy XZ Mods
vendors in `source/xdj-xz-toolkit/mods/audio/vendor/dr_libs`. License: public
domain (Unlicense) or MIT-0, see `LICENSE`; `UPSTREAM.txt` names the source.

One line is ours, marked `RRMODS:` in `drflac__seek_to_pcm_frame__binary_search_internal`: a search that
lands on the first frame divided by that frame's start, which is 0. A file with bytes too many before its
first frame could end the player that way. Without that line and its comment the file is upstream's
(SHA-256 `1b76a2ef33ff7d14974894ad36085fa6fe8776a94c2d4493268f11fcb947ce99`).

Used by `src/mods/flac/flac.c` (FLAC playback, d14).
