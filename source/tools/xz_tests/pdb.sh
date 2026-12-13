#!/bin/bash
# XZ Mods' own pdb tests (mods/pdb/verify.py steps) with host gcc instead of zig. Part of XDJ-RR Mods, GPL-3.0-or-later.
# Usage: pdb.sh <sandbox dir holding pdb/> <XZ-Mods checkout (for builder/rekordbox_pdb.py)> <label>
set -e
D=$(realpath "$1"); XZ=$(realpath "$2"); L=$3
P=$D/pdb; O=$D/out; rm -rf "$O"; mkdir -p "$O"
REF=$XZ/source/xdj-xz-toolkit/builder/rekordbox_pdb.py
CC=(gcc -O2 -std=c11 -Wall -Wextra -Werror)
echo "== [$L] pdb tests in $D"
# fixtures from their generator (clean, corrupt, 16 KiB pages)
(cd "$O" && python3 -I -B -c "
import sys; sys.path.insert(0, '$P')
from make_fixture import make
open('fixture.pdb','wb').write(make())
open('corrupt.pdb','wb').write(make(True))
open('large-page.pdb','wb').write(make(False, 16384))
print('fixtures:', len(make()), len(make(True)), len(make(False, 16384)), 'bytes')")
"${CC[@]}" -UNDEBUG "$P/pdb.c" "$P/test_pdb.c" -o "$O/test-pdb"
"$O/test-pdb" "$O/fixture.pdb" fuzz
"$O/test-pdb" "$O/corrupt.pdb" corrupt
"$O/test-pdb" "$O/large-page.pdb"
if "${CC[@]}" -DNDEBUG -c "$P/test_pdb.c" -o "$O/ndebug.o" 2> "$O/ndebug.err"; then echo "FAIL NDEBUG build accepted"; exit 1; fi
grep -q "PDB acceptance requires active assertions" "$O/ndebug.err" && echo "PASS NDEBUG build rejected"
"${CC[@]}" "$P/pdb.c" "$P/pdb_dump.c" -o "$O/pdb-dump"
(cd "$O" && python3 -I -B -c "
import sys; sys.path.insert(0, '$P')
from cross_check import check
from pathlib import Path
for f in ('fixture.pdb', 'large-page.pdb'): check(Path('$O/pdb-dump'), Path('$REF'), Path(f))")
"${CC[@]}" -fsanitize=address,undefined -fno-omit-frame-pointer -UNDEBUG "$P/pdb.c" "$P/test_pdb.c" -o "$O/test-pdb-asan"
"$O/test-pdb-asan" "$O/corrupt.pdb" corrupt fuzz
echo "PASS ASan/UBSan host instrumentation + corrupt-fixture mutations"
"${CC[@]}" -UNDEBUG -DPDB_BOUNDS_CHECK "$P/pdb.c" "$P/test_pdb.c" -o "$O/test-pdb-checked"
"$O/test-pdb-checked" "$O/fixture.pdb" fuzz
"$O/test-pdb-checked" "$O/corrupt.pdb" corrupt fuzz
echo "PASS bounds-checked build + mutations"
arm-linux-gnueabi-gcc -O2 -std=c11 -Wall -Wextra -Werror -mcpu=cortex-a9 -mfloat-abi=softfp -fPIC -shared -Wl,--no-undefined "$P/pdb.c" -o "$O/libpdb-arm.so"
imp=$(arm-linux-gnueabi-objdump -T "$O/libpdb-arm.so" | awk '/UND/ {print $NF}' | sort -u | tr '\n' ' ')
case " $imp " in *" malloc "*|*" free "*|*" calloc "*|*" realloc "*|*" qsort "*) echo "FAIL ARM imports allocator: $imp"; exit 1;; esac
echo "PASS ARM soft-float shared library, no allocator imports (imports: $imp)"
echo "== [$L] pdb: ALL PASS"
