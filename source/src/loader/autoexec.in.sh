#!/bin/sh
# XDJ-RR Mods (RRMODS) @VER@ for Pioneer XDJ-RR firmware 1.08.
# Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
#
# The XDJ-RR runs this script from an inserted USB stick (autoexec.bin). It
# loads the RRMODS library into the RUNNING player process (rbp) with
# rbp_inject, once per boot. Which modules run is set in RRMODS.txt on the
# stick; without RRMODS.txt nothing happens at all.
#
# Safety: RAM-only. Nothing is written to flash. rbp is never killed or
# restarted. Every input is identity-checked (rbp, libdl, injector, library
# SHA1) before anything is touched; each module patches rbp's in-RAM tables
# only after checking its stock values (all-or-nothing per module).
# Anything unexpected => nothing is changed. A power-off returns to stock.
#
# Every insert (including the first) also:
#   - copies RRMODS.txt (cleaned up) to RAM, so changed settings take effect
#     (colorfx and debug at once; rrfx on/off only at the next power-on);
#   - passes rrfx_select (1-8 or a Beat FX name), if set, as a selection;
#   - copies the library's log back to the stick (RRMODS_LOG/attempt-N/); on a re-insert
#     8 s later, in one write (d30 step 13).

usb="$1"
VER=@VER@
BUILD=@BUILD@
RAM=/dev/shm/rrmods
RBP=/root/pdj/rbp
RBP_SHA1=5501b31257262756ce8c64bf3b08e0ea6d61ccce
LIBDL=/lib/libdl.so.2
LIBDL_SHA1=700c14efe86238f6cd1dcb1fa969e9f78b32e824
INJECTOR_SRC=/mnt/iso/rbp_inject
INJECTOR=$RAM/rbp_inject
INJECTOR_SHA1=@INJECTOR_SHA1@
LIBNAME=rrmods_$BUILD.so
UILIB_SRC=/mnt/iso/$LIBNAME
UILIB=$RAM/$LIBNAME
UILIB_SHA1=@UILIB_SHA1@
UILOG=$RAM/rrmods.log
CFG=$RAM/config
REQ=$RAM/rrfx_req
MARK=/dev/shm/rrmods-$BUILD-applied

case "$usb" in
    /media/usb[0-9]/*) ;;
    *) exit 0 ;;
esac
[ -d "$usb" ] || exit 0
[ -f "$usb/RRMODS.txt" ] || exit 0              # not armed: leave no trace

out="$usb/RRMODS_LOG"
# d30 step 13 (runs 8 and 9: E-8307 "no response" at re-inserts of the mod stick, never of the
# music stick): when the library is already loaded (a re-insert), nothing is written to the stick
# while the player mounts it. The lines go to RAM, and one copy with one sync runs DEFER_S seconds
# later in the background (the stick pulled by then: skipped; rrmods_log.txt is cumulative, the
# next insert carries it). The first insert (the injection) writes to the stick at once, and syncs at
# the points that matter after a crash (keep): at the start, right before the injector touches the
# player, right after it, when the player is seen alive, and at the end. Before, every line had its
# own sync (about 60 with the default settings, each waiting for the stick while rbp reads it too).
DEFER_S=8
DEFER=0
grep -qF "rrmods_$BUILD.so" "/proc/$(pidof rbp 2>/dev/null | cut -d' ' -f1)/maps" 2>/dev/null && DEFER=1
# d35: with attempt-1 ... attempt-100 all there, mkdir failed and
# nothing loaded. Now the full set moves into RRMODS_LOG/old-K/ (nothing deleted, all inside our own
# folder) and the count starts again at 1. If no folder can be made at all, the log goes to RAM and
# the mods still load. --- logdir begin (tests/loader_logdir_test.sh) ---
newdir() {
    mkdir -p "$out" 2>/dev/null || return 1
    n=1
    while [ -e "$out/attempt-$n" ] && [ "$n" -lt 100 ]; do n=$((n + 1)); done
    if [ -e "$out/attempt-$n" ]; then
        k=1
        while [ -e "$out/old-$k" ]; do k=$((k + 1)); done
        mkdir "$out/old-$k" 2>/dev/null && mv "$out"/attempt-* "$out/old-$k/" 2>/dev/null
        n=1
    fi
    dir="$out/attempt-$n"
    mkdir "$dir" 2>/dev/null
}
# --- logdir end ---
if [ "$DEFER" = 1 ]; then
    mkdir -p "$RAM" 2>/dev/null
    LOG="$RAM/attempt-$$.txt"; : > "$LOG"
elif newdir; then
    LOG="$dir/log.txt"
else
    mkdir -p "$RAM" 2>/dev/null                 # d35: no log folder on the stick: log in RAM, still load
    LOG="$RAM/attempt-$$.txt"; : > "$LOG"; dir="$RAM/nolog"
fi

log() { echo "$*" >> "$LOG"; }
keep() { [ "$DEFER" = 1 ] || sync; }         # everything logged so far survives a hang or a power cut
# d35: a screenshot or stem dump in RAM is copied once, then removed from RAM (only after the copy
# worked), so later attempt folders don't repeat it.
copy_out() { [ -e "$UILOG" ] && cp "$UILOG" "$dir/rrmods_log.txt" 2>/dev/null; for s in "$RAM"/shot-*.raw "$RAM"/stem-*.s16le; do [ -e "$s" ] && cp "$s" "$dir/" 2>/dev/null && rm -f "$s"; done; }
fetch_uilog() { [ "$DEFER" = 1 ] && return 0; copy_out; sync; }
finish() {
    log "RESULT=$1"
    if [ "$DEFER" = 1 ]; then
        # d30 step 14 (run 10): the background job must hold nothing of the stick or of /mnt/iso
        # (a forked copy of this script kept its file and working folder open: the mount stayed
        # busy, the stick came back as a new sdX at every insert and ejecting blinked long). So it
        # is a separate script in RAM, started from / with exec (busybox sh marks its script file
        # close-on-exec).
        D="$RAM/rrm_defer.sh"
        cat > "$D" <<'DEFER_EOF'
usb="$1"; LOG="$2"; RAM="$3"; UILOG="$4"; out="$usb/RRMODS_LOG"
sleep "$5"
if [ -f "$usb/RRMODS.txt" ] && mkdir -p "$out" 2>/dev/null; then
    n=1
    while [ -e "$out/attempt-$n" ] && [ "$n" -lt 100 ]; do n=$((n + 1)); done
    if [ -e "$out/attempt-$n" ]; then           # d35: all 100 used: move them to old-K, start at 1
        k=1
        while [ -e "$out/old-$k" ]; do k=$((k + 1)); done
        mkdir "$out/old-$k" 2>/dev/null && mv "$out"/attempt-* "$out/old-$k/" 2>/dev/null
        n=1
    fi
    dir="$out/attempt-$n"
    if mkdir "$dir" 2>/dev/null; then
        cp "$LOG" "$dir/log.txt" 2>/dev/null
        [ -e "$UILOG" ] && cp "$UILOG" "$dir/rrmods_log.txt" 2>/dev/null
        for s in "$RAM"/shot-*.raw "$RAM"/stem-*.s16le; do [ -e "$s" ] && cp "$s" "$dir/" 2>/dev/null && rm -f "$s"; done
        sync
    fi
fi
rm -f "$LOG"
DEFER_EOF
        ( cd / && exec sh "$D" "$usb" "$LOG" "$RAM" "$UILOG" "$DEFER_S" ) </dev/null >/dev/null 2>&1 &
        exit 0
    fi
    fetch_uilog; exit 0
}
sha1_of() { s=$(sha1sum "$1" 2>/dev/null) || return 1; echo "${s%% *}"; }

log "RRMODS=$VER BUILD=$BUILD"
log "USB=$usb"
log "UPTIME=$(cut -d' ' -f1 /proc/uptime 2>/dev/null)"
fetch_uilog

# Settings: drop comments and CR, keep only harmless characters, 40 lines max.
mkdir -p "$RAM" 2>/dev/null && chmod 700 "$RAM" || finish RAM_DIR_FAILED
tr -d '\r' < "$usb/RRMODS.txt" 2>/dev/null | sed 's/#.*//' | tr -cd 'A-Za-z0-9_=,;. \n' \
    | grep '=' | head -n 40 > "$CFG.tmp" && mv -f "$CFG.tmp" "$CFG" || finish SETTINGS_COPY_FAILED
while read -r line; do log "SETTING $line"; done < "$CFG"

# Optional Beat FX selection (rrfx_select = 1-8 or a name).
type=""
sel_raw=$(sed -n 's/^ *rrfx_select *= *//p' "$CFG" | tail -n 1 | tr -d ' ')
if [ -n "$sel_raw" ]; then
    sel_upper=$(echo "$sel_raw" | tr 'a-z' 'A-Z')
    case "$sel_upper" in
        1|REVERB)  type=1; name=Reverb ;;
        2|TRANS)   type=2; name=Trans ;;
        3|ROLL)    type=3; name=Roll ;;
        4|FLANGER) type=4; name=Flanger ;;
        5|ECHO)    type=5; name=Echo ;;
        6|DELAY)   type=6; name=Delay ;;
        7|SPIRAL)  type=7; name=Spiral ;;
        8|PITCH)   type=8; name=Pitch ;;
        *) finish RRFX_SELECT_INVALID_USE_1_TO_8_OR_A_NAME ;;
    esac
    log "REQUESTED_TYPE=$type($name)"
fi

[ "$(sha1_of "$RBP")" = "$RBP_SHA1" ] || finish RBP_IDENTITY_REFUSED
log "RBP_IDENTITY=OK"
old=$(pidof rbp 2>/dev/null)
count=0
for p in $old; do count=$((count + 1)); done
log "RBP_PID=$old"
[ "$count" -eq 1 ] || finish "RBP_PID_COUNT_REFUSED_$count"
[ "$(readlink "/proc/$old/exe" 2>/dev/null)" = "$RBP" ] || finish RBP_EXE_REFUSED

# Never mix with another build (RRFX or RRMODS) in the same boot.
for f in /dev/shm/rrfx-v*-applied /dev/shm/rrmods-*-applied; do
    [ -e "$f" ] && [ "$f" != "$MARK" ] && finish "OTHER_BUILD_ACTIVE_THIS_BOOT_REBOOT_FIRST"
done
if grep -E 'rrfx_ui[0-9]*\.so|rrmods_[A-Za-z0-9._-]+\.so' "/proc/$old/maps" 2>/dev/null | grep -qvF "$LIBNAME"; then
    finish "OTHER_BUILD_LOADED_THIS_BOOT_REBOOT_FIRST"
fi

if grep -qF "$LIBNAME" "/proc/$old/maps" 2>/dev/null; then
    log "UILIB=ALREADY_LOADED"
else
    [ -e "$MARK" ] && finish "MARKER_SET_BUT_LIBRARY_NOT_MAPPED_REFUSED"
    [ "$(sha1_of "$LIBDL")" = "$LIBDL_SHA1" ] || finish LIBDL_IDENTITY_REFUSED
    log "LIBDL_IDENTITY=OK"
    log "RBP_STATE_BEFORE=$(awk '{print $3}' "/proc/$old/stat" 2>/dev/null)"

    rm -f "$INJECTOR.next"
    cp "$INJECTOR_SRC" "$INJECTOR.next" 2>/dev/null || finish INJECTOR_COPY_FAILED
    [ "$(sha1_of "$INJECTOR.next")" = "$INJECTOR_SHA1" ] || finish INJECTOR_IDENTITY_REFUSED
    chmod 755 "$INJECTOR.next" && mv -f "$INJECTOR.next" "$INJECTOR" || finish INJECTOR_INSTALL_FAILED

    rm -f "$UILIB.next"
    cp "$UILIB_SRC" "$UILIB.next" 2>/dev/null || finish UILIB_COPY_FAILED
    [ "$(sha1_of "$UILIB.next")" = "$UILIB_SHA1" ] || finish UILIB_IDENTITY_REFUSED
    chmod 644 "$UILIB.next" && mv -f "$UILIB.next" "$UILIB" || finish UILIB_INSTALL_FAILED
    log "STAGED=OK"

    touch "$MARK"
    log "INJECTING=$LIBNAME"                  # the last line on the stick if the player dies in here
    keep
    inj_out=$("$INJECTOR" "$old" "$UILIB" 2>&1)
    inj_rc=$?
    echo "$inj_out" >> "$LOG"
    log "INJECTOR_RC=$inj_rc"
    keep
    still=$(pidof rbp 2>/dev/null)
    log "RBP_PID_AFTER=$still"
    [ "$still" = "$old" ] || finish RBP_PID_CHANGED_CHECK_LOG
    log "RBP_STATE_AFTER=$(awk '{print $3}' "/proc/$old/stat" 2>/dev/null)"
    [ "$inj_rc" -eq 0 ] || finish INJECT_FAILED_CHECK_LOG
    keep
    sleep 1
    grep -q 'CORE_READY' "$UILOG" 2>/dev/null && log "CORE=READY" || log "CORE=NOT_CONFIRMED_SEE_rrmods_log"
    grep -o 'MODULE .*' "$UILOG" 2>/dev/null | while read -r m; do log "$m"; done
fi

[ -n "$type" ] || finish LOADED

before=$(grep -c "SELECT_APPLIED type=$type" "$UILOG" 2>/dev/null)
[ -n "$before" ] || before=0
echo "$type" > "$REQ.tmp" && mv -f "$REQ.tmp" "$REQ" || finish REQUEST_WRITE_FAILED
i=0
while [ -e "$REQ" ] && [ "$i" -lt 20 ]; do sleep 1; i=$((i + 1)); done
[ -e "$REQ" ] && { rm -f "$REQ"; finish REQUEST_NOT_PICKED_UP; }
sleep 1
fetch_uilog
after=$(grep -c "SELECT_APPLIED type=$type" "$UILOG" 2>/dev/null)
[ -n "$after" ] || after=0
[ "$after" -gt "$before" ] && finish "SELECT_OK_$name"
finish SELECT_SENT_CHECK_rrmods_log
