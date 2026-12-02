#!/usr/bin/env bash
# Host test for R&C patch 7130 (sceNpTrophy: one library lock around unlock, platinum check, save, load and getters):
# builds the patched tree's libs/network/tests/test_trophy_store_race.c (a synthetic TROPHY.TRP with a platinum over 8
# trophies, no game data; 8 threads behind a barrier unlock all 8 at once, 200 rounds; every unlock CELL_OK, exactly
# one platinum report, a second context reloads 9 unlocked from the store) and fails on any "could not replace" /
# "could not save" line. Then the negative control: the same test against the tree's sceNpTrophy.c with 7130 reversed
# must FAIL. Exits 0 only when the test passes and the control fails.
# Usage: port/rc/tests/run_trophy_store_race_test.sh [patched tree]   (or RC_P3R_TREE; default work/ps3recomp-patched)
#   nix develop .#ci --command port/rc/tests/run_trophy_store_race_test.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../../.." && pwd)
PT=$(cd "${1:-${RC_P3R_TREE:-"$repo/work/ps3recomp-patched"}}" && pwd)
patch="$repo/port/patches/7130-sceNpTrophy-serialize-store.patch"
grep -q "R&C patch 7130" "$PT/libs/network/sceNpTrophy.c" || { echo "FAIL: $PT has no patch 7130" >&2; exit 1; }
CC=${CC:-cc}

tmp="${TMPDIR:-/tmp}/rc_trophy_race_$$"; mkdir -p "$tmp"; trap 'rm -rf "$tmp"' EXIT

# build_and_run TREE OUT: compiles the test of TREE (it #includes ../sceNpTrophy.c) and runs it; 0 = consistent.
build_and_run() {
  local tree=$1 out=$2
  "$CC" -std=gnu17 -O1 -UNDEBUG -ffunction-sections -fdata-sections -I "$PT/include" \
    "$tree/libs/network/tests/test_trophy_store_race.c" "$PT/libs/system/cellSysutil.c" \
    -Wl,--gc-sections -pthread -lm -o "$tmp/test"
  local rc=0
  "$tmp/test" 200 > "$out" 2>&1 || rc=$?
  if grep -q "could not replace\|could not save" "$out"; then
    echo "  $(grep -c "could not replace\|could not save" "$out") store warning line(s), first: $(grep -m1 "could not replace\|could not save" "$out")"
    rc=1
  fi
  return $rc
}

echo "== test_trophy_store_race ($PT)"
if ! build_and_run "$PT" "$tmp/pos.out"; then
  grep -v '^\[sceNpTrophy\]\|^\[cellSysutil\]' "$tmp/pos.out" | head -20
  echo "FAIL: test_trophy_store_race" >&2
  exit 1
fi
tail -1 "$tmp/pos.out"

mkdir -p "$tmp/neg/libs/network/tests"
cp "$PT"/libs/network/{sceNpTrophy.c,sceNpTrophy.h,sceNp.h} "$tmp/neg/libs/network/"
cp "$PT/libs/network/tests/test_trophy_store_race.c" "$tmp/neg/libs/network/tests/"
ln -s "$PT/libs/system" "$tmp/neg/libs/system"
ln -s "$PT/libs/guest_struct.h" "$tmp/neg/libs/guest_struct.h"
ln -s "$PT/include" "$tmp/neg/include"
ln -s "$PT/runtime" "$tmp/neg/runtime"
(cd "$tmp/neg" && git -c core.autocrlf=false apply -R --include=libs/network/sceNpTrophy.c "$patch")
if build_and_run "$tmp/neg" "$tmp/neg.out" > "$tmp/neg.summary"; then
  cat "$tmp/neg.summary"; tail -3 "$tmp/neg.out"
  echo "FAIL: negative control (7130 reversed) passed: the test does not detect the race" >&2
  exit 1
fi
echo "negative control (sceNpTrophy.c without 7130) fails as expected:"
{ cat "$tmp/neg.summary"; grep -v '^\[sceNpTrophy\]\|^\[cellSysutil\]' "$tmp/neg.out" | head -8; } | sed 's/^/  | /'
echo "PASS run_trophy_store_race_test"
