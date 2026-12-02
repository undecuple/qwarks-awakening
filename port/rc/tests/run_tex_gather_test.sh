#!/usr/bin/env bash
# Host test for R&C patch 7134 (texture gather across several same-pitch colour surfaces, rsx_tex_gather.h).
# Usage: port/rc/tests/run_tex_gather_test.sh [patched tree]
# test_tex_gather.c drives the planner and the cache key: the A4O location 1 span (C = B rows 128-351 + D rows 0-127),
# newest writer per row, uncovered rows and rows a newer depth overwrote from guest memory, single-surface hits and
# pitch mismatches left to the old paths (-1), a generation change re-keys; plus a property test against a byte model
# of guest memory. Then static checks on rsx_live_draw.c (the bind calls ld_tex_gather right after ld_colour_window,
# LD_TEX_GATHER switch, SRV slots in the heap). Mutants of the header (oldest writer wins, depth rule dropped, single
# source not refused, generation left out of the key) must fail.
# Negative control: red on a tree without 7134 (rsx_tex_gather.h missing).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
PT=${1:-"$here/../../../work/ps3recomp-patched"}
hdr="$PT/libs/video/rsx_tex_gather.h"
src="$PT/libs/video/rsx_live_draw.c"
[ -f "$hdr" ] || { echo "FAIL rsx_tex_gather.h missing (patch 7134 not applied): $hdr"; exit 1; }
tmp=$(mktemp -d "${TMPDIR:-/tmp}/tex_gather.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
cc -std=c11 -O1 -Wall -Wextra -Werror -I"$PT/libs/video" "$here/test_tex_gather.c" -o "$tmp/t"
"$tmp/t"
# static checks on the glue
grep -qF 'getenv("LD_TEX_GATHER")' "$src" || { echo "FAIL no LD_TEX_GATHER switch"; exit 1; }
grep -qE '^#define SRV_CPU_HEAP_SLOTS \(SRV_TGATH_BASE \+ LD_TGATH_N\)' "$src" ||
    { echo "FAIL gathered textures have no SRV heap slots"; exit 1; }
cw=$(grep -n 'const int cw = ld_colour_window(&t, target);' "$src" | cut -d: -f1)
tg=$(grep -n 'const int tg = ld_tex_gather(&t, target);' "$src" | cut -d: -f1)
[ -n "$cw" ] && [ -n "$tg" ] && [ "$tg" -gt "$cw" ] && [ "$tg" -le $((cw + 4)) ] ||
    { echo "FAIL the bind does not call ld_tex_gather right after ld_colour_window (cw=$cw tg=$tg)"; exit 1; }
echo "static: bind order, switch, heap slots ok"
# mutants
mutant() {   # name, sed expression on the header
    mkdir -p "$tmp/m/$1"
    sed -e "$2" "$hdr" > "$tmp/m/$1/rsx_tex_gather.h"
    if cmp -s "$hdr" "$tmp/m/$1/rsx_tex_gather.h"; then echo "FAIL mutant $1 did not change the header"; exit 1; fi
    if cc -std=c11 -O1 -I"$tmp/m/$1" "$here/test_tex_gather.c" -o "$tmp/m/$1/t" 2>/dev/null && "$tmp/m/$1/t" >/dev/null 2>&1; then
        echo "FAIL mutant $1 passed"; exit 1
    fi
    echo "mutant $1: caught"
}
mutant oldest-wins 's/if (best < 0 || src\[i\].gen > best_gen)/if (best < 0 || src[i].gen < best_gen)/'
mutant no-depth-rule 's/if (other >= 0 \&\& (best < 0 || other_gen > best_gen)) pick = TG_GUEST;/if (0) pick = TG_GUEST;/'
mutant single-source-kept 's/if (one_src \&\& colour_rows == (int)t_h) return -1;/(void)one_src;/'
mutant gen-not-keyed 's/h = tg_mix(h, ((uint64_t)src\[b\[i\].src\].id << 32) | src\[b\[i\].src\].gen);/h = tg_mix(h, src[b[i].src].id);/'
echo "run_tex_gather_test: PASS"
