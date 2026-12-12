#!/bin/sh
# XZ Mods vendoring for XDJ-RR Mods. Part of XDJ-RR Mods, GPL-3.0-or-later.
#
#   tools/xz_sync.sh verify
#       Every file in third_party/xz/upstream/ matches UPSTREAM.lock (SHA-256), and the
#       folder holds nothing else. Run by build.sh and before every commit.
#   tools/xz_sync.sh sync <XZ-Mods checkout>
#       Re-vendor: copy every VENDOR.list match from <checkout>/source/xdj-xz-toolkit/mods
#       at the checkout's HEAD, byte for byte, and rewrite UPSTREAM.lock. Then run
#       "prepare" and the bench: a patch that no longer applies is the only manual work.
#   tools/xz_sync.sh prepare <outdir>
#       Copy the pristine files to <outdir> and apply third_party/xz/patches/*.patch in
#       order. The build compiles from <outdir>; the repository keeps only upstream bytes.
#   tools/xz_sync.sh spdx <outdir> <file>...
#       Licence gate: refuse if a listed file, or a header it includes from <outdir>,
#       carries an MPL licence identifier. No MPL code goes into the build.
set -e
cd "$(dirname "$0")/.."
X=third_party/xz
U=$X/upstream
LOCK=$X/UPSTREAM.lock
BASE=source/xdj-xz-toolkit/mods

die() { echo "xz_sync: $*" >&2; exit 1; }

verify() {
    [ -f "$LOCK" ] || die "no $LOCK"
    n=0
    grep -E '^[0-9a-f]{64}  ' "$LOCK" > /tmp/xz_lock.$$ || die "empty lock"
    while read -r sum path; do
        [ -f "$U/$path" ] || die "missing $U/$path"
        [ "$(sha256sum "$U/$path" | cut -c1-64)" = "$sum" ] || die "CHANGED: $U/$path (pristine copies must stay upstream bytes; put changes in patches/)"
        n=$((n + 1))
    done < /tmp/xz_lock.$$
    extra=$( (cd "$U" && find . -type f | sed 's|^\./||' | sort) | while read -r p; do
        grep -qE "^[0-9a-f]{64}  $p\$" /tmp/xz_lock.$$ || echo "$p"; done)
    rm -f /tmp/xz_lock.$$
    [ -z "$extra" ] || die "not in the lock: $extra"
    echo "xz_sync verify: OK ($n files, commit $(sed -n 's/^commit //p' "$LOCK" | cut -c1-7))"
}

sync() {
    src=$1
    [ -d "$src/$BASE" ] || die "$src is not an XZ-Mods checkout"
    commit=$(git -C "$src" rev-parse HEAD)
    rm -rf "$U"; mkdir -p "$U"
    grep -vE '^\s*(#|$)' $X/VENDOR.list | while read -r pat; do
        case "$pat" in
            */) (cd "$src/$BASE" && find "${pat%/}" -type f) ;;
            *)  (cd "$src/$BASE" && for f in $pat; do [ -f "$f" ] && echo "$f"; done) ;;
        esac
    done | sort -u > /tmp/xz_files.$$
    [ -s /tmp/xz_files.$$ ] || die "VENDOR.list matched nothing"
    while read -r f; do
        mkdir -p "$U/$(dirname "$f")"
        cp "$src/$BASE/$f" "$U/$f"
    done < /tmp/xz_files.$$
    {
        echo "# XZ Mods upstream pin for XDJ-RR Mods. Written by tools/xz_sync.sh sync; do not edit."
        echo "repo https://github.com/OpticMystic/XZ-Mods"
        echo "commit $commit"
        echo "base $BASE"
        echo "# sha256  path (relative to base; copy in third_party/xz/upstream/)"
        while read -r f; do echo "$(sha256sum "$U/$f" | cut -c1-64)  $f"; done < /tmp/xz_files.$$
    } > "$LOCK"
    rm -f /tmp/xz_files.$$
    verify
}

prepare() {
    out=$1
    [ -n "$out" ] || die "prepare needs an output folder"
    verify > /dev/null
    rm -rf "$out"; mkdir -p "$out"
    cp -R "$U/." "$out/"
    for p in $X/patches/*.patch; do
        [ -f "$p" ] || continue
        patch -s -p1 --binary --no-backup-if-mismatch -d "$out" < "$p" || die "patch failed: $p"
        echo "xz patch applied: $(basename "$p")"
    done
}

spdx() {
    out=$1; shift
    bad=0
    for f in "$@"; do
        # the file and every header it pulls in from the prepared tree
        deps=$(gcc -MM -I"$out" "$f") || die "cannot list the includes of $f"
        for d in $(echo "$deps" | tr ' \\' '\n\n' | grep -v ':$' | grep .); do
            if grep -qE 'SPDX-License-Identifier:[[:space:]]*MPL' "$d"; then
                echo "SPDX GATE: $d is MPL-licensed (needed by $f)"; bad=1
            fi
        done
    done
    [ $bad = 0 ] || die "MPL code may not go into the build"
}

case "$1" in
    verify)  verify ;;
    sync)    [ -n "$2" ] || die "usage: sync <XZ-Mods checkout>"; sync "$2" ;;
    prepare) prepare "$2" ;;
    spdx)    shift; spdx "$@" ;;
    *) echo "usage: $0 verify | sync <checkout> | prepare <outdir> | spdx <outdir> <file>..." >&2; exit 2 ;;
esac
