#!/usr/bin/env bash
# Host test for R&C patch 7135 (build-stable draw selectors for the live-draw debug skip, rsx_draw_skip.h).
# Usage: port/rc/tests/run_draw_skip_test.sh [patched tree]
# test_draw_skip.c drives the parsing (LD_SKIP_TEX / LD_SKIP_FP lists, LD_SKIP_NTH ranges), the matching (enabled units
# only, ucode or P_ hash, unknown hash never matches), the per-frame NTH count, the report lines, and the A4O location 1
# blob window of drawdump-2 (LD_SKIP_TEX=7347E80 drops draws 22507 and 22523). Then static checks on rsx_live_draw.c
# (the three env switches, the selectors run after get_pso, the CSV header and row carry fp_hash and ps_hash before
# tex). Mutants of the header (disabled units match, NTH count not reset per frame, an unknown hash matches) must fail.
# Negative control: red on a tree without 7135 (rsx_draw_skip.h missing).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
PT=${1:-"$here/../../../work/ps3recomp-patched"}
hdr="$PT/libs/video/rsx_draw_skip.h"
src="$PT/libs/video/rsx_live_draw.c"
[ -f "$hdr" ] || { echo "FAIL rsx_draw_skip.h missing (patch 7135 not applied): $hdr"; exit 1; }
tmp=$(mktemp -d "${TMPDIR:-/tmp}/draw_skip.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
cc -std=c11 -O1 -Wall -Wextra -Werror -I"$PT/libs/video" "$here/test_draw_skip.c" -o "$tmp/t"
"$tmp/t"
# static checks on the glue
for e in LD_SKIP_TEX LD_SKIP_FP LD_SKIP_NTH; do
    grep -qF "getenv(\"$e\")" "$src" || { echo "FAIL no $e switch"; exit 1; }
done
gp=$(grep -n 'ID3D12PipelineState\* pso = get_pso(' "$src" | tail -1 | cut -d: -f1)
sk=$(grep -n 'rsx_skip_init(&sk_tex, "tex", "LD_SKIP_TEX"' "$src" | cut -d: -f1)
[ -n "$gp" ] && [ -n "$sk" ] && [ "$sk" -gt "$gp" ] ||
    { echo "FAIL the selectors do not run after get_pso keyed the draw (get_pso=$gp skip=$sk)"; exit 1; }
grep -qF '"active_attr_mask,used_attr_mask,fp_hash,ps_hash,tex\n"' "$src" || { echo "FAIL CSV header has no fp_hash,ps_hash"; exit 1; }
grep -qF 'fprintf(file, ",0x%04X,0x%04X,%016llx,%016llx,",' "$src" || { echo "FAIL CSV row has no fp_hash,ps_hash"; exit 1; }
grep -qF 'ld_skip_ps_note(key, g_ld_pl_last_ps_hash);' "$src" || { echo "FAIL ld_pl_record does not note the P_ hash"; exit 1; }
echo "static: switches, order after get_pso, CSV columns, P_ note ok"
# mutants
mutant() {   # name, sed expression on the header
    mkdir -p "$tmp/m/$1"
    sed -e "$2" "$hdr" > "$tmp/m/$1/rsx_draw_skip.h"
    if cmp -s "$hdr" "$tmp/m/$1/rsx_draw_skip.h"; then echo "FAIL mutant $1 did not change the header"; exit 1; fi
    if cc -std=c11 -O1 -I"$tmp/m/$1" "$here/test_draw_skip.c" -o "$tmp/m/$1/t" 2>/dev/null && "$tmp/m/$1/t" >/dev/null 2>&1; then
        echo "FAIL mutant $1 passed"; exit 1
    fi
    echo "mutant $1: caught"
}
mutant disabled-units-match 's/if (((enabled_mask >> u) \& 1u) \&\& /if (/'
mutant nth-not-per-frame 's/    s->matches = 0;/    (void)0;/'
mutant unknown-hash-matches 's/(ucode_hash \&\& ucode_hash == s->v\[i\]/(ucode_hash == s->v[i]/'
echo "run_draw_skip_test: PASS"
