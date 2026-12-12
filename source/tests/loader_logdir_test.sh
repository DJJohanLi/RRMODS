#!/bin/sh
# loader_logdir_test.sh -- XDJ-RR Mods: host test of the loader's log folder choice (d35).
# Takes newdir() from src/loader/autoexec.in.sh (between the logdir markers) and checks: a fresh
# stick gets attempt-1; the next free number is used; with attempt-1..100 all there, they move to
# old-1 and attempt-1 is made (d29 finding: nothing loaded at 100); a second full set goes to old-2.
# Copyright (C) 2026 Johan Li and contributors. License: GPL-3.0-or-later (see LICENSE).
set -e
cd "$(dirname "$0")/.."
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
sed -n '/--- logdir begin/,/--- logdir end ---/p' src/loader/autoexec.in.sh > "$T/f.sh"
grep -q '^newdir()' "$T/f.sh" || { echo "FAIL logdir: newdir() not found between the markers"; exit 1; }
. "$T/f.sh"
fails=0
ok() { if eval "$1"; then echo "PASS $2"; else echo "FAIL $2"; fails=$((fails + 1)); fi; }
out="$T/RRMODS_LOG"
newdir; ok '[ "$dir" = "$out/attempt-1" ] && [ -d "$dir" ]' "L1 fresh stick: attempt-1"
rm -r "$out/attempt-1"; mkdir -p "$out/attempt-1" "$out/attempt-2" "$out/attempt-4"
newdir; ok '[ "$dir" = "$out/attempt-3" ]' "L2 the first free number (attempt-3)"
rm -rf "$out"; mkdir -p "$out"; i=1; while [ $i -le 100 ]; do mkdir "$out/attempt-$i"; echo $i > "$out/attempt-$i/log.txt"; i=$((i + 1)); done
newdir; ok '[ "$dir" = "$out/attempt-1" ] && [ -d "$dir" ] && [ ! -e "$dir/log.txt" ] && [ -f "$out/old-1/attempt-100/log.txt" ] && [ $(ls "$out/old-1" | wc -l) -eq 100 ]' \
   "L3 attempt-1..100 all there: they move to old-1 (nothing deleted), attempt-1 made empty"
i=2; while [ $i -le 100 ]; do mkdir "$out/attempt-$i"; i=$((i + 1)); done
newdir; ok '[ "$dir" = "$out/attempt-1" ] && [ $(ls "$out/old-2" | wc -l) -eq 100 ] && [ $(ls "$out/old-1" | wc -l) -eq 100 ]' "L4 the next full set goes to old-2"
[ $fails -eq 0 ] && echo "RESULT ALL_PASS" || { echo "RESULT FAIL ($fails)"; exit 1; }
