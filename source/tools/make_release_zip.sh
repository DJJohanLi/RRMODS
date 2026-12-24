#!/bin/sh
# make_release_zip.sh -- the public release zip, made the same way every time (v1.1.0 on).
# Usage: tools/make_release_zip.sh README OUTDIR
#   README   the user manual from the public repo DJJohanLi/RRMODS (its README.md for this release)
#   OUTDIR   new folder: RRMODS-vX.Y.Z.zip + SHA256SUMS.txt go there
# The zip holds autoexec.bin (from build/, made by a full build.sh of a release build),
# RRMODS.txt (config/RRMODS.txt), README.md, LICENSE and THIRD_PARTY_NOTICES.md, like v1.0.0's.
# Checks: RRM_BUILD is "vX.Y.Z" = "v" RRM_VERSION; nothing uncommitted in the sources, config,
# tools, LICENSE or THIRD_PARTY_NOTICES.md; autoexec.bin newer than every source; README and config/RRMODS.txt name this
# version; with RR_KEY set, no file in the zip contains the key.
# Part of XDJ-RR Mods, GPL-3.0-or-later.
set -e
[ $# -eq 2 ] || { echo "usage: tools/make_release_zip.sh README OUTDIR"; exit 2; }
README=$(realpath "$1"); OUT=$(realpath -m "$2")          # before the cd: relative paths stay the caller's
cd "$(dirname "$0")/.."
VER=$(sed -n 's/^#define RRM_VERSION  *"\([^"]*\)"/\1/p' src/core/rrm.h)
BUILD=$(sed -n 's/^#define RRM_BUILD  *"\([^"]*\)".*/\1/p' src/core/rrm.h)
[ "$BUILD" = "v$VER" ] || { echo "make_release_zip: RRM_BUILD $BUILD is not v$VER: not a release build"; exit 1; }
[ -z "$(git status --porcelain -- src tests build.sh third_party config tools LICENSE THIRD_PARTY_NOTICES.md)" ] || { echo "make_release_zip: uncommitted changes: commit first"; exit 1; }
[ -f build/autoexec.bin ] && [ -f "build/rrmods_$BUILD.so" ] || { echo "make_release_zip: no build/autoexec.bin for $BUILD: run build.sh"; exit 1; }
NEWER=$(find src tests third_party build.sh -newer build/autoexec.bin -type f | head -1)
[ -z "$NEWER" ] || { echo "make_release_zip: $NEWER is newer than build/autoexec.bin: run build.sh"; exit 1; }
grep -qF "v$VER" "$README" || { echo "make_release_zip: $README does not name v$VER"; exit 1; }
grep -qF "v$VER" config/RRMODS.txt || { echo "make_release_zip: config/RRMODS.txt does not name v$VER"; exit 1; }
[ ! -e "$OUT" ] || { echo "make_release_zip: $OUT exists"; exit 1; }
mkdir -p "$OUT/stage"
cp build/autoexec.bin config/RRMODS.txt LICENSE THIRD_PARTY_NOTICES.md "$OUT/stage/"
cp "$README" "$OUT/stage/README.md"
if [ -n "$RR_KEY" ] && [ -f "$RR_KEY" ]; then                 # the same key search as check_no_secrets.sh
    needle=$(head -n 1 "$RR_KEY" | head -c 31)
    for f in "$OUT"/stage/*; do
        grep -qaF -- "$needle" "$f" && { echo "make_release_zip: $f CONTAINS THE KEY"; rm -rf "$OUT"; exit 1; }
    done
    echo "make_release_zip: key scan of the zip's files: clean"
else
    echo "make_release_zip: RR_KEY not set: the key scan did NOT run"
fi
ZIP="RRMODS-v$VER.zip"
python3 - "$OUT/stage" "$OUT/$ZIP" <<'EOF'
import os, sys, zipfile
src, dst = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(dst, "w", zipfile.ZIP_DEFLATED) as z:
    for name in ("autoexec.bin", "RRMODS.txt", "README.md", "LICENSE", "THIRD_PARTY_NOTICES.md"):
        info = zipfile.ZipInfo(name, date_time=(2026, 1, 1, 0, 0, 0))   # fixed time: same bytes each run
        info.compress_type = zipfile.ZIP_DEFLATED
        info.external_attr = 0o644 << 16
        z.writestr(info, open(os.path.join(src, name), "rb").read())
EOF
(cd "$OUT/stage" && sha256sum autoexec.bin RRMODS.txt; cd .. && sha256sum "$ZIP") > "$OUT/SHA256SUMS.txt"
rm -rf "$OUT/stage"
echo "make_release_zip: $OUT/$ZIP for $BUILD at $(git rev-parse --short HEAD)"
cat "$OUT/SHA256SUMS.txt"
