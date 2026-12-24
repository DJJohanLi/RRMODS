#!/bin/sh
# loader_sync_test.sh -- XDJ-RR Mods: host test of the loader's syncs on the first insert.
# Runs the real src/loader/autoexec.in.sh with its fixed paths moved into a temp folder and small
# stand-ins for the player, the injector, sync, pidof and readlink. Each sync copies the stick's log
# folder: that copy is what a power cut would leave. Checks: few syncs, and after a power cut inside
# the injector the stick has every line up to there; a normal run leaves the complete log; a re-insert
# (library loaded) still makes one copy with one sync in the background.
# Copyright (C) 2026 Johan Li and contributors. License: GPL-3.0-or-later (see LICENSE).
set -eu
cd "$(dirname "$0")/.."
T=$(mktemp -d); [ -d "$T" ] || exit 1
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/bin" "$T/media/usb1/sda1" "$T/shm" "$T/iso" "$T/proc/100" "$T/durable"
U="$T/media/usb1/sda1"
printf 'player' > "$T/rbp"; printf 'libdl' > "$T/libdl"; printf 'library' > "$T/iso/rrmods_test.so"
echo "12.34 5.6" > "$T/proc/uptime"; echo "100 (rbp) S 1" > "$T/proc/100/stat"; : > "$T/proc/100/maps"
i=0; while [ $i -lt 24 ]; do echo "set$i = on"; i=$((i + 1)); done > "$U/RRMODS.txt"
sum() { sha1sum "$1" | cut -d' ' -f1; }
{ echo '#!/bin/sh'; echo "T='$T' U='$U'"; echo 'echo x >> "$T/syncs"; rm -rf "$T/durable/log"; cp -R "$U/RRMODS_LOG" "$T/durable/log" 2>/dev/null; exit 0'; } > "$T/bin/sync"
{ echo '#!/bin/sh'; echo 'echo 100'; } > "$T/bin/pidof"
{ echo '#!/bin/sh'; echo "echo '$T/rbp'"; } > "$T/bin/readlink"
{ echo '#!/bin/sh'; echo 'exit 0'; } > "$T/bin/sleep"
{ echo '#!/bin/sh'; echo "T='$T'"
  echo 'rm -rf "$T/at_inject"; cp -R "$T/durable/log" "$T/at_inject" 2>/dev/null'
  echo 'echo INJECT_OK; echo CORE_READY > "$T/shm/rrmods/rrmods.log"'
  echo 'i=0; while [ $i -lt 20 ]; do echo "MODULE m$i ON" >> "$T/shm/rrmods/rrmods.log"; i=$((i + 1)); done'; } > "$T/iso/rbp_inject"
for f in sync pidof readlink sleep; do chmod +x "$T/bin/$f"; done; chmod +x "$T/iso/rbp_inject"
# the script as build.sh fills it in, then with the fixed paths moved
sed -e "s/@INJECTOR_SHA1@/$(sum "$T/iso/rbp_inject")/" -e "s/@UILIB_SHA1@/$(sum "$T/iso/rrmods_test.so")/" -e "s/@VER@/0.0/g" -e "s/@BUILD@/test/" \
    -e "s|^RBP_SHA1=.*|RBP_SHA1=$(sum "$T/rbp")|" -e "s|^LIBDL_SHA1=.*|LIBDL_SHA1=$(sum "$T/libdl")|" \
    -e "s|/root/pdj/rbp|$T/rbp|" -e "s|/lib/libdl.so.2|$T/libdl|" -e "s|/mnt/iso|$T/iso|g" -e "s|/dev/shm|$T/shm|g" \
    -e "s|/proc/|$T/proc/|g" -e "s|/media/usb\[0-9\]|$T/media/usb[0-9]|" src/loader/autoexec.in.sh > "$T/autoexec.sh"
run() { : > "$T/syncs"; usb="$U" PATH="$T/bin:$PATH" sh "$T/autoexec.sh" "$U" < /dev/null; n=$(wc -l < "$T/syncs" | tr -d ' '); }
fails=0
ok() { if eval "$1"; then echo "PASS $2"; else echo "FAIL $2"; fails=$((fails + 1)); fi; }
L="$U/RRMODS_LOG/attempt-1/log.txt"
run
[ -f "$L" ] || { echo "FAIL Y0 the loader wrote no log"; exit 1; }
echo "     first insert: $n syncs for $(wc -l < "$L" | tr -d ' ') log lines"
ok 'grep -q "^RESULT=LOADED" "$L" && grep -q "^CORE=READY" "$L" && [ $(grep -c "^MODULE " "$L") -eq 20 ]' "Y1 first insert: the library is injected and the log is complete"
ok '[ "$n" -ge 3 ] && [ "$n" -le 8 ]' "Y2 first insert: at most 8 syncs"
A="$T/at_inject/attempt-1/log.txt"
ok '[ "$(grep -c "^SETTING " "$A")" = 24 ] && grep -q "^STAGED=OK" "$A"' "Y3 a power cut inside the injector: the stick has every line up to there"
ok 'cmp -s "$L" "$T/durable/log/attempt-1/log.txt" && cmp -s "$U/RRMODS_LOG/attempt-1/rrmods_log.txt" "$T/shm/rrmods/rrmods.log"' "Y4 at the end everything is on the stick, with the mods' own log"
echo "40000000-40010000 r-xp rrmods_test.so" > "$T/proc/100/maps"
run
A="$U/RRMODS_LOG/attempt-2/log.txt"
i=0; while [ $i -lt 100 ] && [ ! -s "$T/syncs" ]; do i=$((i + 1)); sleep 0.1; done
ok '[ $(wc -l < "$T/syncs") -eq 1 ] && grep -q "UILIB=ALREADY_LOADED" "$A"' "Y5 a re-insert: one copy with one sync in the background, as before"
# another build in the player's memory, by the names that builds have had: this one keeps out
k=3; for name in rrmods_v1.1.0.so rrmods_V1.2.0-test.so rrmods_d44.so rrfx_ui12.so; do
    echo "40000000-40010000 r-xp $name" > "$T/proc/100/maps"; rm -f "$T"/shm/rrmods-*-applied; run
    A="$U/RRMODS_LOG/attempt-$k/log.txt"; k=$((k + 1))
    ok 'grep -q "OTHER_BUILD_LOADED_THIS_BOOT_REBOOT_FIRST" "$A" && ! grep -q "^INJECTING=" "$A"' "Y6 $name is loaded already: nothing is loaded on top of it"
done
[ $fails -eq 0 ] && echo "RESULT ALL_PASS" || { echo "RESULT FAIL ($fails)"; exit 1; }
