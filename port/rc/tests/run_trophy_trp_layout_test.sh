#!/usr/bin/env bash
# Host test for R&C patch 8095 (the disc TROPHY.TRP found through the runtime's PS3_GAME layout rule): builds
# port/rc/tests/test_trophy_trp_layout.c against the patched tree's libs/network/sceNpTrophy.c with the real
# runtime/syscalls/sys_fs.c linked, on synthetic folder trees (no game data): the disc layout (<root>/PS3_GAME/TROPDIR)
# and PS3_GAME's contents under another name (<root>/TROPDIR, the layout of a 0.4.3 play run) both read the TRP; a
# lower-case tropdir folds; PS3_GAME/TROPDIR wins when both exist; no TRP still gives 128 anonymous slots. Then the
# negative control: the same test against sceNpTrophy.c with 8095's hunks reversed must FAIL (the contents layout misses).
# Exits 0 only when the test passes and the control fails.
# Usage: port/rc/tests/run_trophy_trp_layout_test.sh [patched tree]   (or RC_P3R_TREE; default work/ps3recomp-patched)
#   nix develop .#ci --command port/rc/tests/run_trophy_trp_layout_test.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../../.." && pwd)
PT=$(cd "${1:-${RC_P3R_TREE:-"$repo/work/ps3recomp-patched"}}" && pwd)
patch="$repo/port/patches/8095-vfs-ps3game-contents-layout-trophy.patch"
grep -q "R&C patch 8095" "$PT/libs/network/sceNpTrophy.c" || { echo "FAIL: $PT has no patch 8095" >&2; exit 1; }
CC=${CC:-cc}

tmp=$(mktemp -d "${TMPDIR:-/tmp}/rc_trophy_layout.XXXXXX"); trap 'rm -rf -- "$tmp"' EXIT
DEVFLASH=(); [[ -f "$PT/runtime/platform/ps3_dev_flash.c" ]] && DEVFLASH=("$PT/runtime/platform/ps3_dev_flash.c")

# build_and_run TREE NAME: compiles the test against TREE's sceNpTrophy.c and runs it in a fresh scratch dir.
# A compile or link error is a FAIL of the whole runner (exit 1), never a passing negative control.
build_and_run() {
  local tree=$1 name=$2
  if ! "$CC" -std=gnu17 -O1 -UNDEBUG -ffunction-sections -fdata-sections -I "$PT/include" -I "$PT/runtime/syscalls" \
      -DTROPHY_SRC="\"$tree/libs/network/sceNpTrophy.c\"" "$here/test_trophy_trp_layout.c" \
      "$PT/runtime/syscalls/sys_fs.c" "$PT/libs/system/cellSysutil.c" "${DEVFLASH[@]}" \
      -Wl,--gc-sections -pthread -lm -o "$tmp/$name.bin" > "$tmp/$name.cc.log" 2>&1; then
    grep -m5 'error' "$tmp/$name.cc.log" >&2
    echo "FAIL: build of test_trophy_trp_layout ($name)" >&2
    exit 1
  fi
  mkdir "$tmp/$name.d"
  "$tmp/$name.bin" "$tmp/$name.d" > "$tmp/$name.out" 2>&1
}

echo "== test_trophy_trp_layout ($PT)"
if ! build_and_run "$PT" pos; then
  grep -v '^\[sceNpTrophy\]\|^\[cellSysutil\]' "$tmp/pos.out" | head -20
  echo "FAIL: test_trophy_trp_layout" >&2
  exit 1
fi
grep '^ok \|^FAIL\|checks' "$tmp/pos.out"

mkdir -p "$tmp/neg/libs/network"
cp "$PT"/libs/network/{sceNpTrophy.c,sceNpTrophy.h,sceNp.h} "$tmp/neg/libs/network/"
ln -s "$PT/libs/system" "$tmp/neg/libs/system"
ln -s "$PT/libs/guest_struct.h" "$tmp/neg/libs/guest_struct.h"
ln -s "$PT/include" "$tmp/neg/include"
ln -s "$PT/runtime" "$tmp/neg/runtime"
(cd "$tmp/neg" && git -c core.autocrlf=false apply -R --include=libs/network/sceNpTrophy.c "$patch")
if build_and_run "$tmp/neg" neg; then
  grep '^ok \|^FAIL\|checks' "$tmp/neg.out"
  echo "FAIL: negative control (8095 reversed in sceNpTrophy.c) passed: the test does not detect the layout miss" >&2
  exit 1
fi
echo "negative control (sceNpTrophy.c without 8095) fails as expected:"
grep '^FAIL\|checks' "$tmp/neg.out" | sed 's/^/  | /'
echo "PASS run_trophy_trp_layout_test"
