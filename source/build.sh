#!/bin/sh
# Build XDJ-RR Mods (RRMODS) for the Pioneer XDJ-RR (firmware 1.08).
# Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
#
# Needs:
#   RR_RUNTIME  directory with the unit's libc.so.6, libpthread.so.0, libm.so.6 and ld-linux.so.3
#   RR_KEY      your own key file for the unit's autoexec.bin encryption
#   RR_UPD      optional: official XDJRR.UPD 1.08, used only to verify RR_KEY
#   BENCH_ONLY=1  optional: stop after the bench and the injector (steps 1-3); RR_KEY is
#               not needed. With a stand-in RR_RUNTIME this is a logic check only.
# None of these are part of the repository, and none may ever be committed.
#
# Output: build/ (rrmods_<build>.so, rbp_inject, autoexec.sh, autoexec.bin, test logs)
set -e
cd "$(dirname "$0")"
: "${RR_RUNTIME:?set RR_RUNTIME to the directory holding the unit's libc.so.6, libpthread.so.0, libm.so.6 and ld-linux.so.3}"
[ "${BENCH_ONLY:-0}" = 1 ] || : "${RR_KEY:?set RR_KEY to your own XDJ-RR key file (never commit it)}"
RR_LIBS="libc.so.6 libpthread.so.0 libm.so.6 ld-linux.so.3"
for f in $RR_LIBS; do
    [ -f "$RR_RUNTIME/$f" ] || { echo "missing $RR_RUNTIME/$f"; exit 1; }
done

CC=arm-linux-gnueabi-gcc
ARM_SYSROOT=${ARM_SYSROOT:-/usr/arm-linux-gnueabi}
B=build
VER=$(sed -n 's/^#define RRM_VERSION  *"\([^"]*\)"/\1/p' src/core/rrm.h)
BUILD=$(sed -n 's/^#define RRM_BUILD  *"\([^"]*\)".*/\1/p' src/core/rrm.h)
LIB=rrmods_$BUILD.so
SRCS="src/core/rrm_core.c src/core/rrm_cpu.c src/core/rrm_leds.c src/core/rrm_hook.c src/core/rrm_bfx.c src/core/modules.c src/platform/peek.c src/platform/display.c src/platform/decks.c src/platform/media.c src/mods/rrfx/rrfx.c src/mods/colorfx/colorfx.c src/mods/ledtest/ledtest.c src/mods/observe/observe.c src/mods/menu/menu.c src/mods/fxtime/fxtime.c src/mods/jump/jump.c src/mods/wave/wave.c src/mods/screen/screen.c src/mods/prof/prof.c src/mods/pmwatch/pmwatch.c src/mods/fxeq/fxeq.c src/mods/param/param.c src/mods/mixer/mixer.c src/mods/mixer/eq600.c src/mods/keys/keys.c src/mods/beatx/beatx.c src/mods/flac/flac.c src/mods/browse/browse.c src/mods/browse/probe.c src/mods/browse/browser.c src/mods/slip/slip.c src/mods/stems/stemprobe.c src/mods/stems/stembank.c src/mods/stems/stemcache.c src/mods/stems/stemmix.c src/mods/stems/stemsrc.c src/mods/stems/stemsync.c src/mods/stems/stemctl.c src/mods/stems/stems.c third_party/dr_libs/dr_flac_impl.c"
# XZ Mods files: pristine copies + our patches, prepared into build/xz (tools/xz_sync.sh)
XZSRCS="$B/xz/pdb/pdb.c $B/xz/ui/layered_wave.c $B/xz/ui/layered_wave_source.c"
# The XZ browser shell is not part of this build.
echo "RRMODS $VER, build $BUILD -> $LIB"
rm -rf "$B"; mkdir -p "$B/linklibs" "$B/test"
tools/xz_sync.sh prepare "$B/xz"
tools/xz_sync.sh spdx "$B/xz" $XZSRCS
for f in $RR_LIBS; do ln -s "$(cd "$RR_RUNTIME" && pwd)/$f" "$B/linklibs/$f"; done
ln -s libc.so.6 "$B/linklibs/libc.so"; ln -s libpthread.so.0 "$B/linklibs/libpthread.so"; ln -s libm.so.6 "$B/linklibs/libm.so"

# 1. The library, linked against the DEVICE's glibc 2.13 (not the host's).
#    -mfpu=neon: rbp itself is VFPv3/NEON with the softfp ABI. Without it the
#    Color FX DSP would run on software floating point (~10x slower).
FPU="-marm -march=armv7-a -mfpu=neon -mfloat-abi=softfp"
CB=$($CC -print-file-name=crtbeginS.o)
CE=$($CC -print-file-name=crtendS.o)
OBJS=""
for s in $SRCS $XZSRCS; do
    o="$B/$(basename "$s" .c).o"
    # third_party: time() -> our 32-bit version (the host headers map time() to
    # __time64, which the unit's glibc 2.13 does not have)
    X=""; case "$s" in third_party/*|"$B"/xz/*) X="-include src/core/compat_time.h -Wno-misleading-indentation -Wno-format-truncation";; esac
    $CC $FPU -O2 -fPIC -fvisibility=hidden -I"$B/xz" $X \
        -fno-stack-protector -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 \
        -Wall -Wextra -Wno-unused-parameter -c "$s" -o "$o"
    OBJS="$OBJS $o"
done
$CC -shared -nostdlib -o "$B/$LIB" "$CB" $OBJS "$CE" \
    -L"$B/linklibs" -Wl,-rpath-link,"$B/linklibs" -lc -lpthread -lm -lgcc \
    -Wl,--hash-style=sysv -Wl,-soname,"$LIB"
# Nothing of ours may be exported into rbp's symbol namespace.
EXP=$(arm-linux-gnueabi-objdump -T "$B/$LIB" | awk '$2 ~ /g/ && !/UND/ {print $NF}' | grep -v -E '^(_init|_fini|__bss_start|_edata|_end)$' || true)
[ -z "$EXP" ] || { echo "EXPORTED SYMBOLS (must be none): $EXP"; exit 1; }
# The test-only timing hooks (-DRRM_JUMP_BENCH, tests' rrmods_jump_bench.so) must never reach the device library.
if grep -q -a 'rrm_jump_bench' "$B/$LIB"; then echo "TEST HOOKS IN THE DEVICE LIBRARY: rrm_jump_bench"; exit 1; fi

# Check required imports and versions against the device runtime. The dynamic
# linker provides __tls_get_addr for the XZ sources' thread-local state.
arm-linux-gnueabi-objdump -T "$B/$LIB" > "$B/imports.txt"
for f in $RR_LIBS; do
    arm-linux-gnueabi-objdump -T "$B/linklibs/$f" > "$B/$f.symbols"
done
awk '
    FILENAME != ARGV[ARGC - 1] && $2 ~ /^[gw]$/ && $0 !~ /\*UND\*/ {
        any[$NF] = 1
        version[$NF, $(NF - 1)] = 1
    }
    FILENAME == ARGV[ARGC - 1] && /\*UND\*/ && $2 != "w" {
        required = $(NF - 1)
        gsub(/[()]/, "", required)
        if (!(required == "Base" ? $NF in any : ($NF, required) in version)) {
            print "IMPORT NOT ON DEVICE: " $NF " (" required ")"
            failed = 1
        }
    }
    END { exit failed }
' "$B/"*.symbols "$B/imports.txt"
echo "imports: all present in device glibc and dynamic linker"

# 2a. Color FX DSP tests under qemu (same CPU flags as the library).
$CC $FPU -O2 -Wall -Wextra -o "$B/test/cfx_test" tests/cfx_test.c -lm
(cd "$B/test" && qemu-arm-static -L "$ARM_SYSROOT" ./cfx_test > cfx_result.txt 2>&1) \
    || { cat "$B/test/cfx_result.txt"; exit 1; }
grep -q 'RESULT ALL_PASS' "$B/test/cfx_result.txt"
echo "cfx_test: ALL_PASS ($(grep -c '^PASS' "$B/test/cfx_result.txt") checks)"
sh tests/loader_logdir_test.sh > "$B/test/loader_logdir.txt" 2>&1 || { cat "$B/test/loader_logdir.txt"; echo "loader_logdir_test FAILED"; exit 1; }
echo "loader_logdir_test: ALL_PASS ($(grep -c '^PASS' "$B/test/loader_logdir.txt") checks)"
sh tests/loader_sync_test.sh > "$B/test/loader_sync.txt" 2>&1 || { cat "$B/test/loader_sync.txt"; echo "loader_sync_test FAILED"; exit 1; }
echo "loader_sync_test: ALL_PASS ($(grep -c '^PASS' "$B/test/loader_sync.txt") checks)"

# 2a2. d30 stems page cache (bank lookup + cache, real FLAC pages from ffmpeg) under qemu.
$CC $FPU -O2 -Wall -Wextra -Wno-unused-parameter -Wno-unused-result -include src/core/compat_time.h -DSTC_BEHIND=4 -DSTC_AHEAD=7 -o "$B/test/stemcache_test" \
    tests/stemcache_test.c src/mods/stems/stembank.c src/mods/stems/stemcache.c src/platform/media.c third_party/dr_libs/dr_flac_impl.c -lm -lpthread 2>/dev/null
(cd "$B/test" && qemu-arm-static -L "$ARM_SYSROOT" ./stemcache_test > stemcache_result.txt 2>&1) \
    || { cat "$B/test/stemcache_result.txt"; exit 1; }
grep -q 'RESULT ALL_PASS' "$B/test/stemcache_result.txt"
echo "stemcache_test: ALL_PASS ($(grep -c '^PASS' "$B/test/stemcache_result.txt") checks)"

# 2a3. d30 stems mix (manifest headroom, the mix in getStreamAt, source kinds; host lame + ffmpeg) under qemu.
$CC $FPU -O2 -Wall -Wextra -Wno-unused-parameter -Wno-unused-result -include src/core/compat_time.h -o "$B/test/stemmix_test" \
    tests/stemmix_test.c src/mods/stems/stembank.c src/mods/stems/stemcache.c src/mods/stems/stemmix.c src/mods/stems/stemsrc.c src/platform/media.c third_party/dr_libs/dr_flac_impl.c -lm -lpthread 2>/dev/null
(cd "$B/test" && qemu-arm-static -L "$ARM_SYSROOT" ./stemmix_test > stemmix_result.txt 2>&1) \
    || { cat "$B/test/stemmix_result.txt"; exit 1; }
grep -q 'RESULT ALL_PASS' "$B/test/stemmix_result.txt"
echo "stemmix_test: ALL_PASS ($(grep -c '^PASS' "$B/test/stemmix_result.txt") checks)"

# 2a4. d30 stems timing check (capture on the audio side, correlation with the full mix) under qemu.
$CC $FPU -O2 -Wall -Wextra -Wno-unused-parameter -Wno-unused-result -include src/core/compat_time.h -DSTC_BEHIND=4 -DSTC_AHEAD=7 -o "$B/test/stemsync_test" \
    tests/stemsync_test.c src/mods/stems/stembank.c src/mods/stems/stemcache.c src/mods/stems/stemmix.c src/mods/stems/stemsync.c src/platform/media.c third_party/dr_libs/dr_flac_impl.c -lm -lpthread 2>/dev/null
(cd "$B/test" && qemu-arm-static -L "$ARM_SYSROOT" ./stemsync_test > stemsync_result.txt 2>&1) \
    || { cat "$B/test/stemsync_result.txt"; exit 1; }
grep -q 'RESULT ALL_PASS' "$B/test/stemsync_result.txt"
echo "stemsync_test: ALL_PASS ($(grep -c '^PASS' "$B/test/stemsync_result.txt") checks)"

# FLAC fixtures for the bench (ffmpeg on the build host)
ffmpeg -loglevel error -y -f lavfi -i "aevalsrc=0.5*sin(2*PI*440*t)|0.25*sin(2*PI*1000*t):s=44100:d=3" -sample_fmt s16 -metadata title="Test Title ä" -metadata artist="Some Artist" -metadata album="An Album" -metadata genre="Techno" -c:a flac "$B/test/t44.flac"
ffmpeg -loglevel error -y -f lavfi -i "aevalsrc=0.5*sin(2*PI*440*t)+0.3*sin(2*PI*30000*t)|0.5*sin(2*PI*440*t):s=96000:d=3" -sample_fmt s32 -c:a flac -bits_per_raw_sample 24 "$B/test/t96.flac"
ffmpeg -loglevel error -y -f lavfi -i "aevalsrc=0.6*sin(2*PI*700*t):s=48000:d=3" -sample_fmt s16 -c:a flac "$B/test/t48m.flac"
ffmpeg -loglevel error -y -f lavfi -i "aevalsrc=0.1*sin(2*PI*440*t):s=44100:d=1" "$B/test/t44.wav"
printf 'fLaC but not really' > "$B/test/notreally.flac"

# 2b. Test bench under qemu (fixed rbp addresses emulated; no device needed).
$CC $FPU -O1 -w -DRRM_LIB=\"$LIB\" -DRRM_VER=\"$VER\" -o "$B/test/harness" tests/harness.c -ldl -lm -Wl,-Ttext-segment=0x40000000 -Wl,--export-dynamic-symbol=ioctl
cp "$B/$LIB" "$B/test/"
(cd "$B/test" && qemu-arm-static -L "$ARM_SYSROOT" ./harness > harness_result.txt 2>&1) \
    || { cat "$B/test/harness_result.txt"; exit 1; }
grep -q 'RESULT ALL_PASS' "$B/test/harness_result.txt"
echo "harness: ALL_PASS ($(grep -c '^PASS' "$B/test/harness_result.txt") checks)"
# Timing checks use the same ARM module code with a harness-driven clock and sampler.
# This separate library is never packaged, and the device library above still has no exports.
for s in src/core/rrm_core.c src/mods/jump/jump.c; do
    $CC $FPU -O2 -fPIC -fvisibility=hidden -DRRM_JUMP_BENCH -I"$B/xz" \
        -fno-stack-protector -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 \
        -Wall -Wextra -Wno-unused-parameter -c "$s" -o "$B/$(basename "$s" .c)_bench.o"
done
BENCH_OBJS=""
for o in $OBJS; do
    case "$o" in "$B/rrm_core.o"|"$B/jump.o") o="${o%.o}_bench.o";; esac
    BENCH_OBJS="$BENCH_OBJS $o"
done
$CC -shared -nostdlib -o "$B/test/rrmods_jump_bench.so" "$CB" $BENCH_OBJS "$CE" \
    -L"$B/linklibs" -Wl,-rpath-link,"$B/linklibs" -lc -lpthread -lm -lgcc -Wl,--hash-style=sysv
# Run the long replays beside the other modes. They use a simulated clock by default.
MODES="pmwatch pmwatch_refused jump_replay2 jump_replay3 mixer mixer_refused mixer_badtab mixer_badword mixer_badiso param param_refused rrfx_off rrfx_refused ledtest ledtest_refused banks observe menu menu_refused wave wave_refused wave3 fxeq keys keys_camelot keys_openkey beatx beatx_refused flac browse fb1 cpu menu_pm_refused slipprobe slipprobe_refused slip slip_refused deck fxtime fxtime_refused splash stems stems_refused stemsbank stemsctl stemsbank_probe screen screen_refused wave3x wave3i prof jump jump_timing jump_refused jump_far_refused jump_far_direct jump_replay keys_deck keys_live_off stems_led_refused"   # modules stay independent
# d30 step 11: the modes run side by side (BENCH_JOBS at a time, default 4), each with its own
# /dev/shm and its own copy of the test folder (tools/bench_mode.sh); results print in list order.
# BENCH_JOBS=1, or a host without unshare / mount rights, runs them one after another as before.
J=${BENCH_JOBS:-4}
if [ "$J" -gt 1 ] && unshare -m sh -c 'mount -t tmpfs tmpfs /dev/shm' 2>/dev/null; then
    rm -f "$B"/test/harness_*.rc
    printf '%s\n' $MODES | xargs -P "$J" -n 1 sh tools/bench_mode.sh "$B/test" "$ARM_SYSROOT"
    for m in $MODES; do
        [ "$(cat "$B/test/harness_$m.rc" 2>/dev/null)" = 0 ] || { cat "$B/test/harness_$m.txt"; echo "harness $m: FAILED"; exit 1; }
        echo "harness $m: ALL_PASS ($(grep -c '^PASS' "$B/test/harness_$m.txt") checks)"
    done
else
    for m in $MODES; do
        (cd "$B/test" && qemu-arm-static -L "$ARM_SYSROOT" ./harness $m > harness_$m.txt 2>&1) \
            || { cat "$B/test/harness_$m.txt"; exit 1; }
        echo "harness $m: ALL_PASS ($(grep -c '^PASS' "$B/test/harness_$m.txt") checks)"
    done
fi

# 3. The injector (fully static).
$CC -static -O2 -Wall -o "$B/rbp_inject" src/loader/rbp_inject.c
INJ=$(sha1sum "$B/rbp_inject" | cut -d' ' -f1)
[ "$INJ" = 62b52de1fd0e9aabc7dbe5751ef8d5334b07841d ] \
    && echo "rbp_inject: bit-identical to the hardware-proven binary" \
    || echo "NOTE: rbp_inject differs from the proven binary (different compiler?) -- test with care"

if [ "${BENCH_ONLY:-0}" = 1 ]; then
    echo "BENCH_ONLY: stopped before autoexec.bin; the library is not a device build unless RR_RUNTIME is the unit's"
    exit 0
fi

# 4. Install script with the real SHA1s, then the encrypted autoexec.bin.
UIL=$(sha1sum "$B/$LIB" | cut -d' ' -f1)
sed -e "s/@INJECTOR_SHA1@/$INJ/" -e "s/@UILIB_SHA1@/$UIL/" -e "s/@VER@/$VER/g" -e "s/@BUILD@/$BUILD/" \
    src/loader/autoexec.in.sh > "$B/autoexec.sh"
sh -n "$B/autoexec.sh"
python3 tools/pack_autoexec.py --key "$RR_KEY" ${RR_UPD:+--check-updater "$RR_UPD"} \
    --script "$B/autoexec.sh" --injector "$B/rbp_inject" --library "$B/$LIB" \
    --out "$B/autoexec.bin"
cp config/RRMODS.txt "$B/"
(cd "$B" && sha1sum "$LIB" rbp_inject autoexec.sh autoexec.bin)
