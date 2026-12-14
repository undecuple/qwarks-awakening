#!/usr/bin/env bash
# Host test for R&C patch 7150 (the VSYNC flip gate, GCM_VSYNC_GATE=1, opt-in) and its glue, the frame clock.
# Usage: port/rc/tests/run_gcm_vsync_flip_test.sh [patched tree]   (default work/ps3recomp-patched)
# 1. Off path unchanged: test_gcm_vsync_flip.c "trace" is built against this tree AND against the same cellGcmSys.c
#    with 7150 reverse-applied; the traces of the old tree, of GCM_VSYNC_GATE unset and of GCM_VSYNC_GATE=0 must be
#    identical line for line; GCM_VSYNC_GATE=1 must differ.
# 2. test_gcm_vsync_flip.c "off" (unset and =0) and "on" (=1): see the cases in its header.
# 3. test_rc_vblank_clock.c: port/rc/rc_vblank_clock.h, the 59.94 Hz clock, the off-path 16 ms loop against the old
#    one, the switch parse.
# 4. Mutants of cellGcmSys.c and of rc_vblank_clock.h, each must fail one of the above.
# Then 1-3 under ASan/UBSan where the compiler has them. Needs cc and patch (nix develop .#ci). No game data.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
PT=${1:-"$here/../../../work/ps3recomp-patched"}
PATCH="$here/../../patches/7150-gcm-vsync-flip-waits-for-vblank.patch"
[[ -f "$PT/libs/video/cellGcmSys.c" ]] || { echo "FAIL: no patched tree at $PT (tools/ps3recomp-patched.sh)"; exit 1; }
grep -q 'R&C patch 7150' "$PT/libs/video/cellGcmSys.c" || { echo "FAIL: $PT has no patch 7150"; exit 1; }
tmp=$(mktemp -d "${TMPDIR:-/tmp}/rc-vsyncflip-XXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
cc=${CC:-cc}
tiling=()
[[ -f "$PT/libs/video/rsx_tiling.c" ]] && tiling+=("$PT/libs/video/rsx_tiling.c")

# The tree's cellGcmSys.c without 7150.
mkdir -p "$tmp/old" "$tmp/cur"
cp "$PT/libs/video/cellGcmSys.c" "$tmp/old/cellGcmSys.c"
cp "$PT/libs/video/cellGcmSys.c" "$tmp/cur/cellGcmSys.c"
patch -s -R "$tmp/old/cellGcmSys.c" < "$PATCH" || { echo "FAIL: 7150 does not reverse-apply"; exit 1; }
! grep -q 'R&C patch 7150' "$tmp/old/cellGcmSys.c" || { echo "FAIL: 7150 still in the reverted copy"; exit 1; }
cp "$here/../rc_vblank_clock.h" "$tmp/cur/rc_vblank_clock.h"

# The test file includes "cellGcmSys.c" in quotes, which looks beside the including file first: compile a copy that
# has nothing beside it, so the -I of SRCDIR (this tree's file, the reverted copy or a mutant) decides.
cp "$here/test_gcm_vsync_flip.c" "$tmp/test_gcm_vsync_flip.c"
build() {   # build OUT SRCDIR [extra flags...]: SRCDIR holds cellGcmSys.c (and rc_vblank_clock.h for the clock test)
  local out=$1 src=$2; shift 2
  "$cc" -std=gnu17 -w -I"$src" -I"$PT/include" -I"$PT/libs/video" "$@" "$tmp/test_gcm_vsync_flip.c" \
    "$PT/runtime/platform/win32_compat.c" "${tiling[@]}" -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -pthread -o "$out"
  if [[ -f "$src/rc_vblank_clock.h" ]]; then
    "$cc" -std=c11 -Wall -Wextra -Werror -I"$src" "$@" "$here/test_rc_vblank_clock.c" -o "$out.clock"
  fi
}

runall() {   # runall BIN OLDBIN [quiet]: every check; exit status 1 on the first failure
  local b=$1 ob=$2 q=${3:-}
  env -u GCM_VSYNC_GATE "$ob" trace > "$tmp/tr.old" 2>/dev/null || { echo "FAIL: trace (tree without 7150)"; return 1; }
  env -u GCM_VSYNC_GATE "$b" trace > "$tmp/tr.unset" 2>/dev/null || { echo "FAIL: trace (unset)"; return 1; }
  GCM_VSYNC_GATE=0 "$b" trace > "$tmp/tr.zero" 2>/dev/null || { echo "FAIL: trace (=0)"; return 1; }
  GCM_VSYNC_GATE=1 "$b" trace > "$tmp/tr.on" 2>/dev/null || { echo "FAIL: trace (=1)"; return 1; }
  grep -q '^T ' "$tmp/tr.old" || { echo "FAIL: empty trace"; return 1; }
  cmp -s "$tmp/tr.old" "$tmp/tr.unset" || { [[ -n $q ]] || diff "$tmp/tr.old" "$tmp/tr.unset" | head; echo "FAIL: off path (unset) differs from the tree without 7150"; return 1; }
  cmp -s "$tmp/tr.old" "$tmp/tr.zero" || { [[ -n $q ]] || diff "$tmp/tr.old" "$tmp/tr.zero" | head; echo "FAIL: off path (=0) differs from the tree without 7150"; return 1; }
  ! cmp -s "$tmp/tr.old" "$tmp/tr.on" || { echo "FAIL: GCM_VSYNC_GATE=1 changes nothing in the trace"; return 1; }
  env -u GCM_VSYNC_GATE "$b" off > "$tmp/off.txt" 2>&1 || { [[ -n $q ]] || cat "$tmp/off.txt"; echo "FAIL: mode off (unset)"; return 1; }
  GCM_VSYNC_GATE=0 "$b" off > "$tmp/off0.txt" 2>&1 || { [[ -n $q ]] || cat "$tmp/off0.txt"; echo "FAIL: mode off (=0)"; return 1; }
  GCM_VSYNC_GATE=1 "$b" on > "$tmp/on.txt" 2>&1 || { [[ -n $q ]] || cat "$tmp/on.txt"; echo "FAIL: mode on"; return 1; }
  grep -q '^\[gcm-vsync\] GCM_VSYNC_GATE: a VSYNC-mode flip waits' "$tmp/on.txt" || { echo "FAIL: no first-hold line"; return 1; }
  ! grep -q '^\[gcm-vsync\]' "$tmp/off.txt" "$tmp/off0.txt" || { echo "FAIL: a gate line with the gate off"; return 1; }
  ! grep -q 'FIFO resync' "$tmp/on.txt" || { [[ -n $q ]] || grep 'FIFO resync' "$tmp/on.txt"; echo "FAIL: the walker resynced"; return 1; }
  "$b.clock" > "$tmp/clock.txt" 2>&1 || { [[ -n $q ]] || cat "$tmp/clock.txt"; echo "FAIL: vblank clock"; return 1; }
}

build "$tmp/t" "$tmp/cur" -O1
build "$tmp/t_old" "$tmp/old" -O1
runall "$tmp/t" "$tmp/t_old"
echo "[run_gcm_vsync_flip_test] off path: $(grep -c '^T ' "$tmp/tr.old") trace steps identical (tree without 7150, GCM_VSYNC_GATE unset, =0); =1 differs"
grep -h '^\[gcm_vsync_flip\] \|^\[gcm-vsync\] \|^\[rc_vblank_clock\] \|^\[PASS\] off path\|^\[PASS\] GCM_VSYNC' \
  "$tmp/on.txt" "$tmp/off.txt" "$tmp/off0.txt" "$tmp/clock.txt"

mutant() {   # name, file (c|h), sed expression
  local d="$tmp/m/$1"; mkdir -p "$d"; cp "$tmp/cur/cellGcmSys.c" "$tmp/cur/rc_vblank_clock.h" "$d/"
  local f="$d/cellGcmSys.c"; [[ $2 == h ]] && f="$d/rc_vblank_clock.h"
  local orig="$tmp/cur/$(basename "$f")"
  sed -i -e "$3" "$f"
  if cmp -s "$f" "$orig"; then echo "FAIL mutant $1 did not change the source"; exit 1; fi
  if build "$d/t" "$d" -O1 2>/dev/null && runall "$d/t" "$tmp/t_old" quiet >/dev/null 2>&1; then
    echo "FAIL mutant $1 passed"; exit 1
  fi
  echo "mutant $1: caught"
}
mutant gate-on-by-default c 's/on = (e \&\& \*e \&\& \*e != .0.) ? 1 : 0; }/on = (e \&\& *e == '"'"'0'"'"') ? 0 : 1; }/'
mutant flip-consumed-early c 's/if (!gcm_vsync_flip_take(s_fifo_getoff, \&vsync_released)) { why = "vsync-hold"; s_vsync_hold_pass = 1; break; }/if (!gcm_vsync_flip_take(s_fifo_getoff, \&vsync_released)) { s_fifo_getoff += 4; why = "vsync-hold"; s_vsync_hold_pass = 1; break; }/'
mutant hold-ignored c 's/    if (beat == s_vsync_flip_beat) {/    if (0 \&\& beat == s_vsync_flip_beat) {/'
mutant completion-at-request-time c 's/!gcm_flipcb_on_tick_only() \&\& !gcm_vsync_gated())/!gcm_flipcb_on_tick_only())/'
mutant completion-next-beat c 's/if (vsync_released) cellGcmTickFlip();/(void)vsync_released;/'
mutant stamp-latest-request c 's/return gcm_vsync_gated() ? s_vsync_take_seq : s_flip_req_seq;/return s_flip_req_seq;/'
mutant hsync-gated c 's/static int gcm_vsync_gated(void) { return gcm_vsync_gate_on() \&\& s_flip_mode == CELL_GCM_DISPLAY_VSYNC; }/static int gcm_vsync_gated(void) { return gcm_vsync_gate_on(); }/'
mutant backlog-releases c 's/if (!gcm_vsync_flip_take(s_fifo_getoff, \&vsync_released))/if (gcm_fifo_backlog(put, s_fifo_getoff) < GCM_FIFO_CATCHUP_BYTES \&\& !gcm_vsync_flip_take(s_fifo_getoff, \&vsync_released))/'
mutant vblank-query-is-beat c 's/^u32 cellGcmGetVBlankCount(void)$/static u32 cellGcmGetVBlankCount_x(void);\nu32 cellGcmGetVBlankCount(void) { s_vsync_beats++; return cellGcmGetVBlankCount_x(); }\nstatic u32 cellGcmGetVBlankCount_x(void)/'
mutant clock16-step h 's/\*next += 16;             \/\* ~60 Hz \*\//*next += 17;/'
mutant clock16-no-resync h 's/if (fired >= 240) \*next = now;   \/\* fell too far behind -- resync \*\//(void)0;/'
mutant clock-gate-default-on h 's/return (e \&\& \*e \&\& \*e != .0.) ? 1 : 0;/return (e \&\& *e == '"'"'0'"'"') ? 0 : 1;/'

if echo 'int main(void){return 0;}' | "$cc" -fsanitize=address,undefined -x c - -o "$tmp/probe" 2>/dev/null && "$tmp/probe"; then
  build "$tmp/ta" "$tmp/cur" -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all
  build "$tmp/ta_old" "$tmp/old" -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all
  ASAN_OPTIONS=detect_leaks=0 runall "$tmp/ta" "$tmp/ta_old"
  echo "[run_gcm_vsync_flip_test] ASan/UBSan pass: PASS"
fi
echo "[run_gcm_vsync_flip_test] PASS"
