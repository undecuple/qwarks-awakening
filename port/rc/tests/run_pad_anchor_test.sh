#!/usr/bin/env bash
# Host test for R&C patches 7062 (PAD_SCRIPT "@fs:" anchors), 7064 (their flip clock) and 7133 (chained anchors). Cuts
# cellPad.c's script parser and player (from the pad_script_anchor.h include to the end of pad_script_read_file) out of
# the patched tree and runs them on unit cases, the ToD anchored script and the chained A4O save pads; then checks the
# log lines: a one-anchor script prints 7062's lines byte for byte, a chain's anchor lines carry "k/N", event lines
# keep "t=@+" (tools/level_sweep.py move_check reads them). The scripts are the fixtures in port/rc/tests/fixtures/pad/
# (the event lines of the ToD anchored pad, of the chained A4O pads and, since 2026-12-09, of the QfB / RC2 newgame pads,
# so the test needs no development pad script).
# Usage: port/rc/tests/run_pad_anchor_test.sh [patched tree]
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
PT=${1:-"$here/../../../work/ps3recomp-patched"}
tmp=$(mktemp -d "${TMPDIR:-/tmp}/pad_anchor_XXXXXX")
trap 'rm -rf "$tmp"' EXIT
awk '/^#include "pad_script_anchor.h"/{on=1} /^\/\* HLE args are GUEST/{on=0} on' "$PT/libs/input/cellPad.c" > "$tmp/pad_script_cut.inc"
grep -q 'pad_script_poll' "$tmp/pad_script_cut.inc" || { echo "FAIL: could not cut the script player out of cellPad.c"; exit 1; }
cc -std=c11 -O1 -Wall -Wextra -Wno-unused-function -I"$tmp" -I"$PT/libs/input" "$here/test_pad_anchor.c" -o "$tmp/t"
fx="$here/fixtures/pad"
pads=("$fx"/a4o-save-loc-[0-9]*.txt "$fx"/a4o-coop-p1.txt "$fx"/a4o-coop-p2.txt)
for p in "${pads[@]}" "$fx/tods-newgame-anchored.txt"; do [ -f "$p" ] || { echo "FAIL: fixture missing: $p"; exit 1; }; done
[ "${#pads[@]}" -ge 11 ] || { echo "FAIL: want the 11 chained A4O fixture pads (a4o-save-loc-1..7, -6-pause, -1-partner, coop-p1/p2), found ${#pads[@]}"; exit 1; }
# 2026-12-09: the QfB chained newgame pad and the RC2 level0-anchored newgame pad (section 9)
for p in "$fx/qfb-newgame-play.txt" "$fx/rc2-newgame-play.txt"; do [ -f "$p" ] || { echo "FAIL: fixture missing: $p"; exit 1; }; done
rc=0; "$tmp/t" "$fx/tods-newgame-anchored.txt" "${pads[@]}" "$fx/qfb-newgame-play.txt" "$fx/rc2-newgame-play.txt" > "$tmp/out.txt" || rc=$?
grep -v '^\[cellPad\] script t=' "$tmp/out.txt" | grep -v '^\[cellPad\] script anchor ' | grep -v '^\[cellPad\] PAD_SCRIPT: anchor ' || true
[ "$rc" = 0 ] || { echo "FAIL: test_pad_anchor exited $rc"; exit 1; }
want() { grep -qxF -- "$1" "$tmp/out.txt" || { echo "FAIL: missing log line: $1"; exit 1; }; }
# 7062/7064 one-anchor lines, unchanged
want "[cellPad] PAD_SCRIPT: anchor '@fs:levels/metropolis/streaming_sound.dat', 3 event(s) timed from it"
want "[cellPad] script anchor '@fs:levels/metropolis/streaming_sound.dat' fired at 610.0 s (pad clock)"
want "[cellPad] script t=@+5.0s sticks l=(128,0) r=(128,128) l2=0 r2=0 for 2.00s (at 615.0s)"
want "[cellPad] script anchor at flip 1000: anchored events on the flip clock, 60 flips = 1 s"
# 7133 chain lines
want "[cellPad] PAD_SCRIPT: anchor 1/4 '@fs:movies/lob_start_fmv/', 2 event(s) timed from it"
want "[cellPad] PAD_SCRIPT: anchor 3/4 '@fs:bank/d7/d7bec9c0/', 1 event(s) timed from it"
want "[cellPad] script anchor 2/4 '@fs:bank/d7/d7bec9c0/' fired at 20.0 s (pad clock)"
want "[cellPad] script anchor 3/4 '@fs:bank/d7/d7bec9c0/' fired at 501.0 s (pad clock)"
want "[cellPad] script t=@+3.0s press 0x0010 for 40 polls (at 23.0s)"
want "[cellPad] script anchor 2/2 at flip 130: anchored events on the flip clock, 60 flips = 1 s"
# 9. QfB chain and RC2 single anchor
want "[cellPad] script anchor 1/2 '@fs:USRDIR/game.psarc' fired at 72.8 s (pad clock)"
want "[cellPad] script anchor 2/2 '@fs:prologue/level_textures.psarc' fired at 120.6 s (pad clock)"
want "[cellPad] script anchor '@fs:rc2/ps3data/level0/sound.bnk' fired at 223.1 s (pad clock)"
grep -q '^qfb-newgame-play.txt: .* 2 anchors fired' "$tmp/out.txt" || { echo "FAIL: qfb pad replay line missing"; exit 1; }
grep -q '^rc2-newgame-play.txt: .* 1 anchors fired' "$tmp/out.txt" || { echo "FAIL: rc2 pad replay line missing"; exit 1; }
if grep -q "anchor 1/1 " "$tmp/out.txt"; then echo "FAIL: a one-anchor script printed a chain label"; exit 1; fi
echo "run_pad_anchor_test: log lines pass"
