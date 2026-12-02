#!/usr/bin/env bash
# Host test of patch 7131 (the SPURS stuck watcher reports a run by lack of progress, not by "PM run not returned for
# SPURS_STUCK_MS", and does not sleep to sample lanes): a unity build of the patched libs/spurs/cellSpurs.c with
# test_spurs_stuck_progress.c, which runs the real watcher thread on synthetic SPURS state (no game data) for 1.5 s.
# Both directions are checked (idle and busy lanes NOT reported; a missed wake, a changed reserved line, the MachStat
# stop-0 trap and the ig lock-bit wait inside a job reported), so the pre-7131 watcher fails (it reports the idle
# lanes and blocks its loop for 100 ms per lane) and a watcher that reports nothing fails too.
# RC_P3R_TREE = a tree made by tools/ps3recomp-patched.sh (default work/ps3recomp-patched of this checkout). gcc (CC).
#   nix develop .#ci --command port/rc/tests/run_spurs_stuck_progress_test.sh
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/../../.." && pwd)"
tree="${RC_P3R_TREE:-$repo/work/ps3recomp-patched}"
[[ -f "$tree/libs/spurs/cellSpurs.c" ]] || { echo "FAIL: no runtime tree at $tree"; exit 1; }
tmp="${TMPDIR:-/tmp}/rcstuck_$$"; mkdir -p "$tmp"; trap 'rm -rf "$tmp"' EXIT
cc="${CC:-gcc}"
echo "== test_spurs_stuck_progress.c"
"$cc" -std=gnu11 -O1 -w -pthread -I"$tree/include" -I"$tree" -I"$tree/runtime/spu" -I"$here" ${RC_TEST_CFLAGS:-} \
   -ffunction-sections -fdata-sections -Wl,--gc-sections \
   -o "$tmp/t" "$here/test_spurs_stuck_progress.c" "$here/rc_spurs_host_support.c"
"$tmp/t"
echo "PASS run_spurs_stuck_progress_test"
