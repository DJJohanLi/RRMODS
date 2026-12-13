#!/bin/bash
# Run XZ Mods' own unit tests (pdb, and shell when vendored) on the vendored files, twice: pristine and with
# our patches. Host compilers only; nothing touches a device. This runs code from XZ Mods
# (their tests, fixture generator and Python reference reader).
#
# Usage: tools/xz_tests/run.sh <XZ-Mods checkout at the UPSTREAM.lock commit> [sandbox dir]
# The sandbox (default /tmp/rrmods-xztest) is wiped and rebuilt; keep it outside the repo.
# Part of XDJ-RR Mods, GPL-3.0-or-later.
set -e
cd "$(dirname "$0")/../.."
XZ=$(realpath "${1:?usage: run.sh <XZ-Mods checkout> [sandbox]}")
SB=${2:-/tmp/rrmods-xztest}
want=$(sed -n 's/^commit //p' third_party/xz/UPSTREAM.lock)
have=$(git -C "$XZ" rev-parse HEAD)
[ "$want" = "$have" ] || echo "NOTE: checkout is at ${have:0:7}, the lock pins ${want:0:7} (only builder/rekordbox_pdb.py is used from it)"
rm -rf "$SB"; mkdir -p "$SB/pristine" "$SB/patched"
tools/xz_sync.sh verify
cp -R third_party/xz/upstream/. "$SB/pristine/"
tools/xz_sync.sh prepare "$SB/patched" > /dev/null
for t in pristine patched; do
    bash tools/xz_tests/pdb.sh "$SB/$t" "$XZ" "$t" > "$SB/pdb-$t.log" 2>&1 && r=ok || r=FAILED
    echo "pdb   $t: $r ($(grep -c '^PASS' "$SB/pdb-$t.log") PASS lines) -> $SB/pdb-$t.log"
    if [ -d "$SB/$t/shell" ]; then
        bash tools/xz_tests/shell.sh "$SB/$t" "$t" > "$SB/shell-$t.log" 2>&1 || true
        echo "shell $t: $(tail -1 "$SB/shell-$t.log" | sed 's/^== \[[a-z]*\] shell: //') -> $SB/shell-$t.log"
    else
        echo "shell $t: skipped (XZ's shell is not vendored in this tree)"
    fi
done
