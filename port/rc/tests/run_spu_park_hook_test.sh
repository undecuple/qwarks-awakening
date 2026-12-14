#!/usr/bin/env bash
# Host test of R&C patch 7151 (g_rc_spu_park_hook around each parked channel read in spu_ch_wait) together with
# RC_IGJOB_PROF's park accumulator (port/rc/a4o/a4o_jobdiag.h): test_spu_park_hook.cpp drives the real patched
# spu_channels.c (spu_park_hook_rt.c, the build line of the runtime's test_spu_channel_semantics.py). A job that parks
# ~30 ms in a blocking rdch reports park ~30 and cpu ~wall - 30; reads that do not block call nothing.
# Mutants of spu_channels.c (no phase 1 call; phase 0 before the input test) must fail; negative control: a tree
# without 7151 must not build.
#   nix develop .#ci --command port/rc/tests/run_spu_park_hook_test.sh [patched tree]
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
PT=$(cd "${1:-"$here/../../../work/ps3recomp-patched"}" && pwd)
a4o=$(cd "$here/../a4o" && pwd)
ch="$PT/runtime/spu/spu_channels.c"
grep -q "g_rc_spu_park_hook" "$ch" || { echo "FAIL patch 7151 not in $ch (tools/ps3recomp-patched.sh)"; exit 1; }
tmp=$(mktemp -d "${TMPDIR:-/tmp}/parkhook.XXXXXX"); trap 'rm -rf -- "$tmp"' EXIT
cc=${CC:-cc}; cxx=${RC_HOST_CXX:-g++}
rest=(runtime/spu/spu_drain.c runtime/spu/spu_lockstep.c runtime/spu/spu_coherency.c runtime/spu/spu_workload.c
      runtime/spu/spurs_policy.c runtime/spu/spurs_job.c runtime/spu/spu_tsp_weak.c runtime/spu/spu_vm_pagemap.c
      runtime/spu/spurs_policy_blob_weak.c runtime/spu/spu_interp.c runtime/platform/win32_compat.c
      runtime/diag/kz3_wait_acct.c)
"$cxx" -std=gnu++17 -O1 -Wall -Wextra -Werror -pthread -I"$a4o" -c "$here/test_spu_park_hook.cpp" -o "$tmp/drv.o"
for s in "${rest[@]}"; do "$cc" -std=gnu17 -O1 -w -I"$PT/include" -I"$PT/runtime/spu" -I"$PT/runtime/platform" \
  -c "$PT/$s" -o "$tmp/$(basename "$s" .c).o"; done
build() {   # out, directory holding spu_channels.c
  "$cc" -std=gnu17 -O1 -w -I"$2" -I"$PT/include" -I"$PT/runtime/spu" -I"$PT/runtime/platform" \
    -c "$here/spu_park_hook_rt.c" -o "$1-rt.o" &&
  "$cxx" -pthread "$tmp/drv.o" "$1-rt.o" "${rest[@]/#/$tmp/}" -lm -o "$1"
}
# the object list: basenames of rest as .o in $tmp
rest=("${rest[@]##*/}"); rest=("${rest[@]/%.c/.o}")
clean_env=(env -u SPU_CH_BLOCK -u SPU_DBG_MBOX -u SPU_MBOXTRACE -u SPU_POLLTRACE -u SPU_CHHIST -u PS3_FTRACE)
mkdir -p "$tmp/real"; cp "$ch" "$tmp/real/"
build "$tmp/t" "$tmp/real"
"${clean_env[@]}" "$tmp/t" 2>"$tmp/err.txt" || { cat "$tmp/err.txt"; echo "FAIL test_spu_park_hook"; exit 1; }
mutant() {   # name, python replacement on a copy of spu_channels.c
  mkdir -p "$tmp/$1"
  python3 -I - "$ch" "$tmp/$1/spu_channels.c" "$2" "$3" <<'EOF'
import sys
s = open(sys.argv[1]).read(); a, b = sys.argv[3], sys.argv[4]
assert s.count(a) == 1, a
open(sys.argv[2], 'w').write(s.replace(a, b))
EOF
  build "$tmp/m_$1" "$tmp/$1" >"$tmp/m_$1.log" 2>&1 || { cat "$tmp/m_$1.log"; echo "FAIL mutant $1 does not build"; exit 1; }
  if timeout 60 "${clean_env[@]}" "$tmp/m_$1" >/dev/null 2>&1; then echo "FAIL mutant $1 survived"; exit 1; fi
  echo "mutant $1: caught"
}
mutant no_phase1 "park_hook(ctx, channel, 1);   /* R&C patch 7151 */" "/* removed */"
mutant early_phase0 "    if (!yz_ch_block() || spu_ch_ready(ctx, channel)) return;
    void (*const park_hook)" "    if (g_rc_spu_park_hook) g_rc_spu_park_hook(ctx, channel, 0);
    if (!yz_ch_block() || spu_ch_ready(ctx, channel)) return;
    void (*const park_hook)"
mkdir -p "$tmp/no7151"
python3 -I - "$ch" "$tmp/no7151/spu_channels.c" <<'EOF'
import re, sys
s = open(sys.argv[1]).read()
s = re.sub(r'void \(\*g_rc_spu_park_hook\)\(spu_context\* ctx, uint32_t channel, int phase\) = 0;', '', s)
s = s.replace('g_rc_spu_park_hook;   /* R&C patch 7151 */', '0;')
open(sys.argv[2], 'w').write(s)
EOF
if build "$tmp/n" "$tmp/no7151" >/dev/null 2>&1 && "${clean_env[@]}" "$tmp/n" >/dev/null 2>&1; then
  echo "FAIL negative control: passes without patch 7151"; exit 1; fi
echo "negative control (no 7151 hook): red"
echo "PASS run_spu_park_hook_test"
