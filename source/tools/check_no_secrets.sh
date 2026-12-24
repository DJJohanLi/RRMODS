#!/bin/sh
# Pre-commit safety check for XDJ-RR Mods: fails if anything that must never be published
# is about to be committed. Run from the repository root before every commit/push.
# Optional: RR_KEY=/path/to/your/key also checks that no file contains the key itself.
# Part of XDJ-RR Mods, GPL-3.0-or-later.
cd "$(dirname "$0")/.." || exit 2
fail=0
bad() { echo "BLOCKED: $1"; fail=1; }

if git rev-parse --git-dir >/dev/null 2>&1; then
    files=$(git ls-files --cached --others --exclude-standard)
else
    files=$(find . -type f ! -path './.git/*' ! -path './build/*' | sed 's|^\./||')
fi

for f in $files; do
    [ -f "$f" ] || continue
    case "$f" in
        *.key|*.UPD|*.upd|*.cramfs|*.iso|*.mot|*.bin|*.so|*.so.*|*.tar.gz|*.zip) bad "$f (forbidden file type)";;
        rbp|*/rbp|*private-inputs*|*rootfs*|*imagedata*) bad "$f (Pioneer/AlphaTheta material)";;
    esac
    size=$(wc -c < "$f")
    big_ok=0
    # pinned third-party source (public domain / MIT-0 dr_flac 0.13.4 with one marked line of ours, see third_party/dr_libs/README.md)
    [ "$f" = third_party/dr_libs/dr_flac.h ] && [ "$(sha256sum "$f" | cut -c1-64)" = 0d7275f01e16fed1ad071bae8684f601d741922cae80526cb7488aacc323aadb ] && big_ok=1
    # pinned XZ Mods sources (MIT; generated l10n_data.h and cable_anim_data.h): allowed only
    # while byte-identical to the SHA-256 recorded in third_party/xz/UPSTREAM.lock
    case "$f" in third_party/xz/upstream/*)
        [ "$size" -gt 262144 ] && grep -qxF "$(sha256sum "$f" | cut -c1-64)  ${f#third_party/xz/upstream/}" third_party/xz/UPSTREAM.lock && big_ok=1;;
    esac
    # hardware logs (logs/): text only, up to 4 MB (still key-checked below)
    case "$f" in logs/d[0-9]*/*.txt|logs/d[0-9]*/*.md)
        [ "$size" -le 4194304 ] && [ "$(tr -d '\000' < "$f" | wc -c)" = "$size" ] && big_ok=1;;
    esac
    [ "$size" -gt 262144 ] && [ $big_ok = 0 ] && [ "$f" != LICENSE ] && bad "$f is ${size} bytes (only small source files belong here)"
    magic=$(head -c 4 "$f" | od -An -tx1 | tr -d ' \n')
    case "$magic" in
        7f454c46) bad "$f is an ELF binary";;
        1f8b*)    bad "$f is gzip data";;
        504b0304) bad "$f is a zip archive";;
        28cd3d45|453dcd28) bad "$f is a cramfs image";;
    esac
done

if [ -n "$RR_KEY" ] && [ -f "$RR_KEY" ]; then
    needle=$(head -n 1 "$RR_KEY" | head -c 31)
    for f in $files; do
        [ -f "$f" ] && grep -qF -- "$needle" "$f" 2>/dev/null && bad "$f CONTAINS THE KEY"
    done
fi

if [ $fail = 0 ]; then echo "check_no_secrets: OK ($(echo "$files" | wc -w) files checked)"; fi
exit $fail
