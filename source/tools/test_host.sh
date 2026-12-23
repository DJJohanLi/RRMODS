#!/bin/sh
# Host tests: the DSP, the USB log directories, the loader's syncs, and the modules' own source files
# against small stand-ins (tests/host_*_test.c, see tests/host.h) with the sanitizers on.
# Needs a C compiler and sha1sum; no ARM tools, no device, no keys.
#   HOST_CC=clang sh tools/test_host.sh     another compiler
#   HOST_TESTS="flac wave" ...              only these module tests
#   HOST_KEEP=/some/folder ...              keeps ThreadSanitizer's full output there
# A sanitizer is used only if its runtime works here (AddressSanitizer and ThreadSanitizer do not start on
# some macOS versions); the script says what it used. Without AddressSanitizer on macOS the module tests run
# under Guard Malloc, which stops at once on access to freed or out-of-range heap memory.
# Copyright (C) 2026 Johan Li and contributors.
# License: GPL-3.0-or-later (see LICENSE).
set -eu
cd "$(dirname "$0")/.."
cc=${HOST_CC:-cc}

test_dir=$(mktemp -d "${TMPDIR:-/tmp}/rrmods-host.XXXXXX")
[ -d "$test_dir" ] || exit 1
trap 'rm -rf "$test_dir"' EXIT

# The DSP reference hashes expect separate floating-point operations.
printf '%s\n' 'Color FX DSP'
"$cc" -O2 -ffp-contract=off -o "$test_dir/cfx_test" tests/cfx_test.c -lm
if (cd "$test_dir" && ./cfx_test > cfx_result.txt 2>&1); then
    grep '^RESULT ALL_PASS' "$test_dir/cfx_result.txt"
else
    cat "$test_dir/cfx_result.txt"
    exit 1
fi

printf '%s\n' 'USB log directories'
sh tests/loader_logdir_test.sh

printf '%s\n' 'Loader syncs'
sh tests/loader_sync_test.sh

# run SECONDS OUTPUT COMMAND...: the command's exit code, 124 when it took longer (then it is stopped)
run() {
    limit=$1 out=$2; shift 2
    "$@" > "$out" 2>&1 & pid=$!
    n=0
    while kill -0 "$pid" 2>/dev/null; do
        [ "$n" -lt $((limit * 5)) ] || { kill -9 "$pid" 2>/dev/null; wait "$pid" 2>/dev/null || true; return 124; }
        n=$((n + 1)); sleep 0.2
    done
    wait "$pid"
}
printf '#include <stdlib.h>\n#include <pthread.h>\nstatic void *f(void *a) { free(a); return 0; }\nint main(void) { pthread_t t; pthread_create(&t, 0, f, malloc(9)); pthread_join(t, 0); return 0; }\n' > "$test_dir/probe.c"
works() { "$cc" "-fsanitize=$1" -o "$test_dir/probe" "$test_dir/probe.c" -lpthread 2>/dev/null && run 10 "$test_dir/probe.txt" "$test_dir/probe" 2>/dev/null; }

san="-fno-sanitize=alignment -fno-sanitize-recover=undefined"
guard=
if works address,undefined; then san="-fsanitize=address,undefined $san"; what="AddressSanitizer and UBSan"
elif works undefined; then
    san="-fsanitize=undefined $san"; what="UBSan only"
    if [ -f /usr/lib/libgmalloc.dylib ] || [ "$(uname -s)" = Darwin ]; then guard=/usr/lib/libgmalloc.dylib; what="UBSan under Guard Malloc"; fi
    echo "NOTE: AddressSanitizer does not run on this machine: $what instead"
else san=; what="no sanitizer"; echo "NOTE: no sanitizer runs on this machine: the tests only check behaviour"; fi
tsan=0
if works thread; then tsan=1; else echo "NOTE: ThreadSanitizer does not run on this machine: data races are NOT checked"; fi

mkdir "$test_dir/xz"
sh tools/xz_sync.sh prepare "$test_dir/xz" > "$test_dir/xz.txt" || { cat "$test_dir/xz.txt"; exit 1; }
extra() {                                        # the further arguments a test needs
    case $1 in
    flac) echo third_party/dr_libs/dr_flac_impl.c ;;
    wave) echo "-I$test_dir/xz $test_dir/xz/ui/layered_wave.c $test_dir/xz/ui/layered_wave_source.c" ;;
    anlz) echo "-I$test_dir/xz $test_dir/xz/ui/layered_wave.c" ;;
    # only part of browse.c runs here: GNU ld must be told to leave out the rest, which needs the player
    brwstems) echo "-I$test_dir/xz $([ "$(uname -s)" = Darwin ] || echo -Wl,--unresolved-symbols=ignore-all)" ;;
    esac
}
fails=0
report() {                                       # NAME EXITCODE: the result line, or everything when it failed
    if [ "$2" = 0 ] && grep -q '^RESULT ALL_PASS' "$test_dir/$1.txt"; then printf '%-10s %s\n' "$1" "$(grep '^RESULT' "$test_dir/$1.txt")"
    else cat "$test_dir/$1.txt"; echo "$1 FAILED (exit $2)"; fails=$((fails + 1)); fi
}
printf '%s\n' "Module tests ($what)"
for t in ${HOST_TESTS:-flac wave anlz refuse stems keys jump keyfuzz colorfx brwstems pickup}; do
    # shellcheck disable=SC2046,SC2086
    "$cc" -g -O1 -w $san -o "$test_dir/t_$t" "tests/host_${t}_test.c" $(extra "$t") -lm -lpthread
    rc=0
    if [ -n "$guard" ]; then run 300 "$test_dir/$t.txt" env MALLOC_FILL_SPACE=1 DYLD_INSERT_LIBRARIES="$guard" "$test_dir/t_$t" || rc=$?
    else run 300 "$test_dir/$t.txt" env ASAN_OPTIONS=detect_leaks=0 "$test_dir/t_$t" || rc=$?; fi
    report "$t" "$rc"
done

# The sanitizers stop the run on a use of freed memory or a data race. TSan also runs where the
# runtime works; a race that only the firmware's own threads can explain belongs in the test stand-in.
if [ "$tsan" = 1 ]; then
    printf '%s\n' 'Race tests (ThreadSanitizer)'
    for t in ${HOST_TESTS:-flac wave stems keyfuzz}; do
        case $t in flac|wave|stems|keyfuzz) ;; *) continue ;; esac
        # shellcheck disable=SC2046
        "$cc" -g -O1 -w -fsanitize=thread -o "$test_dir/r_$t" "tests/host_${t}_test.c" $(extra "$t") -lm -lpthread
        rc=0; run 600 "$test_dir/race_$t.txt" env TSAN_OPTIONS=exitcode=0 "$test_dir/r_$t" || rc=$?
        if grep -q -E 'ThreadSanitizer: (heap-use-after-free|data race)' "$test_dir/race_$t.txt"; then rc=66; fi
        report "race_$t" "$rc"
        echo "           $(grep -c 'WARNING: ThreadSanitizer: data race' "$test_dir/race_$t.txt" || true) data race reports"
        if [ -n "${HOST_KEEP:-}" ]; then cp "$test_dir/race_$t.txt" "$HOST_KEEP/"; fi
    done
fi
[ "$fails" = 0 ] && echo 'HOST TESTS: ALL PASS' || { echo "HOST TESTS: $fails FAILED"; exit 1; }
