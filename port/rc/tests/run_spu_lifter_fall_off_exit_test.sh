#!/usr/bin/env bash
# Host test of R&C patch 7154 (spu_lifter.py: a function that falls off its lifted range into no function start exits to
# the dispatcher at that address): test_spu_lifter_fall_off_exit.py lifts a synthetic ig job kernel + job whose data
# range cuts a block from its `br` (the A4O 0x00EC4580 overlay shape, the RE notes s.47) with lift_igjobs.py, links them
# with the patched SPU runtime and runs them. Negative control inside: the same lift with the 7154 call removed from a
# copy of the lifter must loop (bounded by SIGALRM); the test fails if it does not. No game data.
# RC_P3R_TREE = a tree made by tools/ps3recomp-patched.sh (default work/ps3recomp-patched). cc (CC). Exit 0 = PASS.
#   nix develop .#ci --command port/rc/tests/run_spu_lifter_fall_off_exit_test.sh [tree]
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/../../.." && pwd)"
tree="${1:-${RC_P3R_TREE:-$repo/work/ps3recomp-patched}}"
[[ -f "$tree/runtime/spu/spu_interp.c" ]] || { echo "FAIL: no runtime tree at $tree" >&2; exit 1; }
grep -q "R&C patch 7154" "$tree/tools/spu_lifter.py" || { echo "FAIL: $tree has no patch 7154" >&2; exit 1; }
python3 -I "$here/test_spu_lifter_fall_off_exit.py" "$tree"
echo "PASS run_spu_lifter_fall_off_exit_test"
