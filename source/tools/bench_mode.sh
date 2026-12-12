#!/bin/sh
# bench_mode.sh -- run one harness mode for build.sh's parallel bench (step 11 of d30).
# Usage: tools/bench_mode.sh TESTDIR SYSROOT MODE
# Each mode gets its own copy of TESTDIR's files (some modes write files there) and, through a
# private mount namespace, its own /dev/shm (every mode uses /dev/shm/rrmods). The library and
# the harness are the same files build.sh made; nothing about them changes.
# Output: TESTDIR/harness_MODE.txt and TESTDIR/harness_MODE.rc (the exit code).
# Part of XDJ-RR Mods, GPL-3.0-or-later.
T=$(cd "$1" && pwd) || exit 1; SR=$2; M=$3
W="$T/par/$M"
rm -rf "$W"; mkdir -p "$W"
find "$T" -maxdepth 1 -type f ! -name 'harness_*.txt' ! -name 'harness_*.rc' -exec cp -p {} "$W/" \;
cd "$W" || exit 1
unshare -m sh -c 'mount -t tmpfs -o size=1g tmpfs /dev/shm && exec qemu-arm-static -L "$0" ./harness "$1"' "$SR" "$M" > "$T/harness_$M.txt" 2>&1
echo $? > "$T/harness_$M.rc"
cd "$T" && rm -rf "$W"
