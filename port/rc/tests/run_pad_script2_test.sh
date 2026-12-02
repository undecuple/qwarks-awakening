#!/usr/bin/env bash
# Host test for R&C patch 7132 (PAD_SCRIPT2 / PAD_SCRIPT2_FILE drive port 1; from jsp 7011). Cuts cellPad.c's port-1
# connection rule (pad_script2_set, pad_port_on) and its script parser, player, anchor slots and env loader out of the
# patched tree and runs them in four processes (the env is read once per process): unset, both scripts, PAD_SCRIPT2 text
# only, and a parse of the two co-op fixture pads (port/rc/tests/fixtures/pad/a4o-coop-p1/p2.txt). Also checks that every connection test in cellPad.c goes through pad_port_on
# and that cellPadGetData polls each port's own script.
# Usage: port/rc/tests/run_pad_script2_test.sh [patched tree]
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo="$here/../../.."
PT=${1:-"$repo/work/ps3recomp-patched"}
C="$PT/libs/input/cellPad.c"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/pad_script2_XXXXXX")
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*"; exit 1; }

awk '/^\/\* R&C patch 7132 \(from jsp 7011\)/{on=1} on{print} on && /^static int pad_port_on/{exit}' "$C" > "$tmp/pad_port_cut.inc"
grep -q 'pad_port_on' "$tmp/pad_port_cut.inc" || fail "could not cut pad_port_on out of cellPad.c (patch 7132 missing?)"
awk '/^#include "pad_script_anchor.h"/{on=1} /^\/\* HLE args are GUEST/{on=0} on' "$C" > "$tmp/pad_script_cut.inc"
grep -q 'pad_script_load_env' "$tmp/pad_script_cut.inc" || fail "could not cut pad_script_load_env out of cellPad.c (patch 7132 missing?)"

# Static checks on the rest of cellPad.c: no connection rule left outside pad_port_on, each port polls its own script.
left=$(grep -n 'connected || i == 0' "$C" | grep -v 'static int pad_port_on' || true)
[ -z "$left" ] || fail "a connection test bypasses pad_port_on: $left"
grep -q '!pad_port_on((int)port_no)' "$C" || fail "cellPadGetData's port gate does not use pad_port_on"
grep -q 's_sc && port_no < 2 && s_on\[port_no\]' "$C" || fail "cellPadGetData does not poll each port's own script"
grep -q 'pad_script_load_env(&s_script\[1\], 1)' "$C" || fail "cellPadGetData does not load PAD_SCRIPT2"
echo "static checks pass"

cc -std=c11 -O1 -Wall -Wextra -Wno-unused-function -I"$tmp" -I"$PT/libs/input" "$here/test_pad_script2.c" -o "$tmp/t"

S0='10:0x0008 @fs:levels/luminopolis/level_uncached.psarc 2:0,-1,0,0/1 5:0x4000'
printf '# port 1 test script\n12:0x0040\n@fs:ui/screens/hud_global.gfx\n3:0x4000/0.5 5:1,0,0,0/2  # walk right\n8:0x8000\n' > "$tmp/p2.txt"
clean() { env -u PAD_SCRIPT -u PAD_SCRIPT_FILE -u PAD_SCRIPT2 -u PAD_SCRIPT2_FILE -u PAD_ANCHOR_CLOCK "$@"; }
clean PAD_SCRIPT="$S0" "$tmp/t" unset
clean PAD_SCRIPT="$S0" PAD_SCRIPT2_FILE="$tmp/p2.txt" "$tmp/t" both
clean PAD_SCRIPT2='3:0x0008 6:1,0,0,0/2' "$tmp/t" text2
# the co-op fixture pads (port grammar); the RPCS3 drafts are tools/test_rpcs3_pads.py's
pads=("$here/fixtures/pad/a4o-coop-p1.txt" "$here/fixtures/pad/a4o-coop-p2.txt")
for p in "${pads[@]}"; do [ -f "$p" ] || fail "co-op fixture pad missing: $p"; done
clean "$tmp/t" parse "${pads[@]}"
echo "run_pad_script2_test: all parts pass"
