#!/usr/bin/env bash
# Host test for R&C patches 2175/2176 (vertex-constant ring: its own size, no drain on a wrap, block reuse).
# Usage: port/rc/tests/run_cb_ring_test.sh [patched tree]
# Negative control: red on a tree without the patches (rsx_cb_ring.h missing, or the live-draw guard lines below
# missing: removing any one of them is a mutant this script must catch). Mutation check: test_cb_ring.c must fail with
# each CBR_MUTANT_* (rsx_cb_ring.h) defined.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
PT=${1:-"$here/../../../work/ps3recomp-patched"}
src="$PT/libs/video/rsx_live_draw.c"
dsp="$PT/libs/video/rsx_dispatch.c"
[ -f "$src" ] || { echo "FAIL no $src"; exit 1; }
[ -f "$PT/libs/video/rsx_cb_ring.h" ] || { echo "FAIL rsx_cb_ring.h missing (patch 2176 not applied)"; exit 1; }
need() {   # FILE TEXT WHAT
    grep -qF -- "$2" "$1" || { echo "FAIL $3 missing in $(basename "$1"): $2"; exit 1; }
}
need "$src" '#define CB_RING_BYTES    (CB_BLOCK_ALIGNED * ld_cb_ring_blocks())' "2175 ring size knob"
need "$src" '#define PS_CB_RING_BYTES (CB_BLOCK_ALIGNED * SRV_RING_TABLES)' "2175 pixel ring keeps its size"
need "$src" 'if (g_cbr.blk_fence[0] && !ld_cb_block_ready(vertex_cb_offset))' "2176 block wait before the write"
need "$src" 'g_cbr.n_wrap++;   /* R&C patch 2176: no drain' "2176 wrap without a drain"
need "$src" 'g.cb_used = cbr_reuse_take(&g_cbr, g.fence_value + 1u);' "2176 reuse binds the last block and moves its fence"
need "$src" 'cbr_note_use(&g_cbr, g.fr_cur, g.cb_used, g.fence_value + 1u);' "2176 copy notes the block's reader"
need "$src" 'cbr_reuse_check(&g_cbr, g.fr_cur, g.rsx.const_gen, xfw)' "2176 reuse check on const_gen + transform"
need "$src" 'if (ld_cb_reuse() && g_cbr.blk_fence[0] && cbr_reuse_check(' "2176 reuse only with the block fences (NODRAIN)"
need "$src" 'if (ld_cb_reuse() && g_cbr.blk_fence[0]) {   /* reuse needs the block fences' "2176 reuse memo only with the block fences"
need "$src" '[cb-ring] LD_CB_REUSE needs LD_CB_RING_NODRAIN: reuse off' "2176 REUSE alone is refused at init"
need "$src" 'else g.cb_used = cb_next;   /* R&C patch 2176: a reused block takes no new one */' "2176 a reused block takes no new one"
need "$src" 'if (g.fence_value + 1u == open) {' "2176 refused submit falls back to the drain"
need "$src" 'g.rsx.const_gen++;   /* R&C patch 2176: a constant writer */' "2176 a010 repair bumps const_gen"
need "$dsp" 'rsx->const_gen++;   /* R&C patch 2176 */' "2176 seed bumps const_gen"
need "$dsp" 'rsx->const_gen++;   /* R&C patch 2176: the generation moves */' "2176 upload window bumps const_gen"
# Every write to the constants must be one of the counted writers above (a new writer needs its own bump).
writers=$(grep -nE 'constants\[[^]]*\]\[[^]]*\] *=( *$|[^=])|memcpy\((rsx->|g\.rsx\.)constants' "$src" "$dsp" | grep -v '^\s*//' || true)
nw=$(printf '%s\n' "$writers" | grep -c . || true)
[ "$nw" = 3 ] || { echo "FAIL expected 3 constant writers (seed, upload window, a010 repair), found $nw:"; printf '%s\n' "$writers"; exit 1; }
bin="${TMPDIR:-/tmp}/test_cb_ring_$$"
trap 'rm -f "$bin" "$bin.m" "$bin.out"' EXIT
cc -std=c11 -O1 -Wall -Wextra -I"$PT/libs/video" "$here/test_cb_ring.c" -o "$bin"
"$bin"
for m in CBR_MUTANT_NO_WAIT CBR_MUTANT_OPEN_AS_SUBMITTED CBR_MUTANT_REUSE_NO_FENCE CBR_MUTANT_REUSE_NO_GEN CBR_MUTANT_REUSE_ANY_SLOT CBR_MUTANT_REUSE_UNGATED; do
    cc -std=c11 -O1 -Wall -Wextra -D$m -I"$PT/libs/video" "$here/test_cb_ring.c" -o "$bin.m"
    if "$bin.m" > "$bin.out" 2>&1; then echo "FAIL mutant $m passed (the test does not see it)"; exit 1; fi
    echo "mutant $m: caught ($(grep -c '^FAIL ' "$bin.out" || true) failing checks)"
done
echo "PASS run_cb_ring_test"
