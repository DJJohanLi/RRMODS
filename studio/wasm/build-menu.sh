#!/bin/sh
# Build studio/wasm/menu.wasm: RRMODS' core and modules compiled for the browser
# on Studio's simulated player. generate.mjs lists the modules and adapts their C
# files (see there); the .c files in this directory are the player. A module that
# does not compile is named below and shown in Studio as "not simulated". One that
# compiles only without Studio's own glue/<file>.c still runs, with less to show.
# Needs Node, patch, Clang with the wasm32 target and wasm-ld (or Rust's
# rust-lld). STUDIO_WASM_OUTPUT writes elsewhere (tests and the dev server do).
# GPL-3.0-or-later.
set -eu
cd "$(dirname "$0")"
work=$(mktemp -d "${TMPDIR:-/tmp}/rrmods-menu.XXXXXX")
trap 'rm -rf "${work:?}"' EXIT

compiler=${STUDIO_CLANG:-}
if [ -z "$compiler" ]; then
    for candidate in clang /opt/homebrew/opt/llvm/bin/clang /usr/local/opt/llvm/bin/clang; do
        if command -v "$candidate" >/dev/null 2>&1 && "$candidate" --print-targets | grep -q wasm32; then
            compiler=$candidate
            break
        fi
    done
fi
[ -n "$compiler" ] || { echo 'Studio needs Clang with a wasm32 target. Set STUDIO_CLANG to its path.' >&2; exit 1; }

linker=${STUDIO_WASM_LD:-wasm-ld}
if ! command -v "$linker" >/dev/null 2>&1 && [ -z "${STUDIO_WASM_LD:-}" ] && command -v rustup >/dev/null 2>&1; then
    sysroot=$(rustup run stable rustc --print sysroot)
    host=$(rustup run stable rustc -vV | sed -n 's/^host: //p')
    linker="$sysroot/lib/rustlib/$host/bin/rust-lld"
fi
command -v "$linker" >/dev/null 2>&1 || { echo 'Studio needs wasm-ld or rust-lld. Set STUDIO_WASM_LD to its path.' >&2; exit 1; }

# XZ Mods' pinned files (MIT) with the RR's patches, as source/tools/xz_sync.sh prepares them.
xz="$work/xz"
cp -R ../../source/third_party/xz/upstream "$xz"
for change in ../../source/third_party/xz/patches/*.patch; do
    patch -s -p1 -d "$xz" < "$change"
done

mkdir "$work/gen"
node generate.mjs "$work/gen"

# compile <object> <flags> <source>
compile() {
    # shellcheck disable=SC2086
    "$compiler" --target=wasm32-unknown-unknown -O2 -ffreestanding -fno-builtin -nostdlib \
        -ffunction-sections -fdata-sections -Wall -Wno-unused-function -Wno-unused-variable \
        -Wno-unknown-attributes -Wno-ignored-attributes -Wno-unused-but-set-variable \
        -Iinclude -I. -I"$xz" $2 -c "$3" -o "$1"
}
built=
while read -r unit need folder; do
    if compile "$work/$unit.o" "-iquote $folder" "$work/gen/$unit.c" 2> "$work/messages"; then
        cat "$work/messages" >&2
        built="$built -DRUN_$unit"
    elif [ "$need" != required ] && grep -q STUDIO_NO_GLUE "$work/gen/$unit.c" \
        && compile "$work/$unit.o" "-iquote $folder -DSTUDIO_NO_GLUE" "$work/gen/$unit.c" 2> "$work/without"; then
        echo "Built without Studio's glue for it: $unit ($(grep -m 1 'error:' "$work/messages"))" >&2
        built="$built -DRUN_$unit"
    elif [ "$need" = required ]; then
        cat "$work/messages" >&2
        exit 1
    else
        echo "Not built for Studio, so not simulated: $unit ($(grep -m 1 'error:' "$work/messages"))" >&2
    fi
done < "$work/gen/units.txt"
compile "$work/registry.o" "$built" "$work/gen/registry.c"
for source in *.c "$xz/ui/layered_wave.c"; do
    compile "$work/host_$(basename "${source%.c}").o" "" "$source"
done

# The player's fixed addresses end below 32 MB; Studio's own data starts there.
# A function nobody defines becomes a trap, which Studio reports for its module.
case "$linker" in *rust-lld) set -- -flavor wasm ;; *) set -- ;; esac
"$linker" "$@" --no-entry --gc-sections --strip-all --export-memory --global-base=33554432 -z stack-size=262144 \
    --unresolved-symbols=ignore-all --wrap=rrm_onkey_subscribe \
    --wrap=rrp_fb1_show --wrap=rrp_fb1_hide --wrap=rrp_fb1_base_show --wrap=rrp_fb1_base_hide -o "$work/menu.wasm" "$work"/*.o
output=${STUDIO_WASM_OUTPUT:-menu.wasm}
cp "$work/menu.wasm" "$output"
echo "Built $output ($(wc -c < "$output" | tr -d ' ') bytes) with $compiler and $linker."
