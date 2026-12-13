#!/bin/sh
# Executed ARM instructions per stereo frame for each Color FX core, counted
# under qemu (one instruction per translation block, no chaining, exec log).
# A proxy for CPU cost; the real number comes from the on-device timing.
# Usage: tools/cfx_cpu.sh <cfx_cpu binary built for ARM>
# Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
set -e
BIN=${1:?path to the ARM cfx_cpu binary}
T=$(mktemp -d)
count() {   # kind amount blocks [parameter]
    qemu-arm-static -L "${ARM_SYSROOT:-/usr/arm-linux-gnueabi}" -one-insn-per-tb -d nochain,exec -D "$T/log" "$BIN" "$1" "$2" "$3" $4 || true
    n=$(grep -c '^Trace' "$T/log"); rm -f "$T/log"; echo "$n"
}
B=4
printf '%-10s %8s %12s %22s\n' effect amount insn/frame "% of 1 GHz core*"
for spec in "copy 0" "crush 0" "crush 0.5" "crush 1" "sweep 0" "sweep -1" "sweep 0.5" "sweep 1" "space 0" "space 1" \
            "noiseplus 0" "noiseplus -0.5" "noiseplus 1" "pitchplus 0" "pitchplus 0.5" "pitchplus -1" "pitchplus 1 1" \
            "jet 0" "jet -1" "jet 1 1" "gatecomp 0" "gatecomp -1" "gatecomp 1" "filterecho 0" "filterecho -0.5" "filterecho 1 1" \
            "tremolo -1" "tremolo 1" "zip -1" "zip 1 1" "classicsweep -1" "classicsweep 1" "vowel -1" "vowel 1 1"; do
    set -- $spec
    a=$(count "$1" "$2" $B $3); b=$(count "$1" "$2" $((B * 2)) $3)
    awk -v k="$1" -v am="$2${3:+ p$3}" -v a="$a" -v b="$b" -v f=$((B * 256)) 'BEGIN {
        ipf = (b - a) / f
        # *assumes ~2 cycles per instruction (scalar VFP code on Cortex-A9) at 44.1 kHz
        printf "%-10s %8s %12.0f %21.2f%%\n", k, am, ipf, ipf * 2 * 44100 / 1e9 * 100 }'
done
rm -rf "$T"
