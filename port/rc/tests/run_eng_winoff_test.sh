#!/usr/bin/env bash
# Host test for R&C patch 8080 (the draw engine's side of 7141: window offset, content serial, composing present).
# Usage: port/rc/tests/run_eng_winoff_test.sh [patched tree]
# Builds test_engp_winoff.c (the engine with the toolkit's stub backend and a recording color_copy_rect) and runs it
# twice: default (shift + compose) and LD_WINOFF=0 (raw addresses, no compose: the engine as before 8080). Then
# mutants of rsx_draw_engine.c, each of which must fail the default run: the engine reads raw addresses, the clear
# context dropped, the winoff flag never reaches the decision, the compose call removed, a guest transfer not counted as
# a content write, the display surface's own serial ignored (re-flips recompose), the old base content not copied when
# the base is grown, an unplaceable written base grown anyway. Negative control: red on a tree without 8080.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
PT=${1:-"$here/../../../work/ps3recomp-patched"}
V="$PT/libs/video"
eng="$V/rsx_draw_engine.c"
grep -q 'R&C patch 8080' "$eng" || { echo "FAIL rsx_draw_engine.c has no patch 8080"; exit 1; }
tmp=$(mktemp -d "${TMPDIR:-/tmp}/engwinoff.XXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
srcs=(rsx_dispatch.c rsx_vertex_compact.c rsx_texture_layout.c rsx_vp_decompiler.c rsx_fp_decompiler.c)
for f in "${srcs[@]}"; do
    "${CC:-cc}" -std=gnu17 -O1 -w -I"$V" -I"$PT/include" -c "$V/$f" -o "$tmp/${f%.c}.o"
done
build() {   # out, directory holding the rsx_draw_engine.c to test
    "${CC:-cc}" -std=gnu17 -O1 -Wall -Wextra -Werror -I"$2" -I"$V" -I"$PT/include" -c "$here/test_engp_winoff.c" \
        -o "$1.o" && "${CC:-cc}" "$1.o" "${srcs[@]/#/$tmp/}" -lm -lpthread -o "$1"
}
srcs=("${srcs[@]/%.c/.o}")
build "$tmp/t" "$V"
"$tmp/t" >/dev/null 2>"$tmp/err" || { grep FAIL "$tmp/err"; echo "FAIL test_engp_winoff (default)"; exit 1; }
LD_WINOFF=0 "$tmp/t" >/dev/null 2>"$tmp/err" || { grep FAIL "$tmp/err"; echo "FAIL test_engp_winoff (LD_WINOFF=0)"; exit 1; }
echo "test_engp_winoff: default and LD_WINOFF=0 pass"
mutant() {   # name, sed expression on rsx_draw_engine.c
    mkdir -p "$tmp/m/$1"
    sed -e "$2" "$eng" > "$tmp/m/$1/rsx_draw_engine.c"
    if cmp -s "$eng" "$tmp/m/$1/rsx_draw_engine.c"; then echo "FAIL mutant $1 did not change the engine"; exit 1; fi
    if build "$tmp/m/$1/t" "$tmp/m/$1" 2>/dev/null && "$tmp/m/$1/t" >/dev/null 2>&1; then
        echo "FAIL mutant $1 passed"; exit 1
    fi
    echo "mutant $1: caught"
}
mutant raw-addresses 's/    if (eng_winoff_on()) rsx_dsp_get_surface_shifted_ctx(rsx, sf, s_eng_in_clear);/    if (0) rsx_dsp_get_surface_shifted_ctx(rsx, sf, s_eng_in_clear);/'
mutant no-clear-context 's/^    s_eng_in_clear = 1;$/    s_eng_in_clear = 0;/'
mutant winoff-flag-dropped 's/        ps\[n\].shifted = s->winoff != 0;/        ps[n].shifted = 0;/'
mutant no-compose-call 's/        const u32 composed = eng_present_compose(buffer_id);/        const u32 composed = ENG_INVALID;/'
mutant transfer-not-content 's/    g.surfaces\[slot\].content_serial = ++g.write_serial;   \/\* R&C patch 8080: a transfer wrote it \*\//    (void)0;/'
mutant dst-serial-ignored 's/    const u32 dst_gen = eng_rank(ser, n + 1u, ser\[n\]);/    const u32 dst_gen = 0u;/'
mutant grow-drops-base 's/        const eng_surface\* s = &g.surfaces\[id\[plan\[k\].src\]\];/        const eng_surface* s = \&g.surfaces[id[plan[k].src]]; if (grown \&\& id[plan[k].src] == base) continue;/'
mutant unplaceable-grown 's/        if (!planned \&\& (b->content_serial || b->fmt != RSX_BE_FMT_R8G8B8A8)) {/        if (0) {/'
mutant fp32-transfer-not-content 's/        g.surfaces\[slot\].content_serial = ++g.write_serial;   \/\* R&C patch 8080: a transfer wrote it \*\//        (void)0;/'
echo "run_eng_winoff_test: PASS"
