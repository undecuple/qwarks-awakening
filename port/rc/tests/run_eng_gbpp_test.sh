#!/usr/bin/env bash
# Host test for R&C patch 8081 (the draw engine's side of 7142: surfaces keep the guest colour bytes per pixel; the colour
# window, the 2D transfer lookup and the present compose use them). Usage: port/rc/tests/run_eng_gbpp_test.sh [patched tree]
# Builds test_engp_gbpp.c (the engine with the toolkit's stub backend) and runs it, default and LD_WINOFF=0. Then
# mutants, each of which must fail: the bytes never recorded, the colour window called with 4 (the old rule), the window
# rule fed 4 inside rsx_colour_window.h, the transfer lookup's bytes refusal dropped, its holder test by the host texel,
# the compose fed unknown bytes, both write-back helpers blind to the bytes (refuter B1; eng_surface_to_guest stores
# through eng_surface_writeback since 8082's refuter-2 fix), only eng_surface_writeback's check dropped, the at-base bytes check dropped
# (refuter B2). Negative control: red on a tree without 8081.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
PT=${1:-"$here/../../../work/ps3recomp-patched"}
V="$PT/libs/video"
eng="$V/rsx_draw_engine.c"
grep -q 'R&C patch 8081' "$eng" || { echo "FAIL rsx_draw_engine.c has no patch 8081"; exit 1; }
tmp=$(mktemp -d "${TMPDIR:-/tmp}/enggbpp.XXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
srcs=(rsx_dispatch.c rsx_vertex_compact.c rsx_texture_layout.c rsx_vp_decompiler.c rsx_fp_decompiler.c)
for f in "${srcs[@]}"; do
    "${CC:-cc}" -std=gnu17 -O1 -w -I"$V" -I"$PT/include" -c "$V/$f" -o "$tmp/${f%.c}.o"
done
build() {   # out, directory holding the rsx_draw_engine.c to test
    "${CC:-cc}" -std=gnu17 -O1 -Wall -Wextra -Werror -I"$2" -I"$V" -I"$PT/include" -c "$here/test_engp_gbpp.c" \
        -o "$1.o" && "${CC:-cc}" "$1.o" "${srcs[@]/#/$tmp/}" -lm -lpthread -o "$1"
}
srcs=("${srcs[@]/%.c/.o}")
build "$tmp/t" "$V"
"$tmp/t" >/dev/null 2>"$tmp/err" || { grep FAIL "$tmp/err"; echo "FAIL test_engp_gbpp (default)"; exit 1; }
LD_WINOFF=0 "$tmp/t" >/dev/null 2>"$tmp/err" || { grep FAIL "$tmp/err"; echo "FAIL test_engp_gbpp (LD_WINOFF=0)"; exit 1; }
echo "test_engp_gbpp: default and LD_WINOFF=0 pass"
mutant() {   # name, file in libs/video, sed expression on it (the engine is copied next to it)
    mkdir -p "$tmp/m/$1"
    cp "$eng" "$tmp/m/$1/rsx_draw_engine.c"
    sed -e "$3" "$V/$2" > "$tmp/m/$1/$2"
    if cmp -s "$V/$2" "$tmp/m/$1/$2"; then echo "FAIL mutant $1 did not change $2"; exit 1; fi
    if build "$tmp/m/$1/t" "$tmp/m/$1" 2>/dev/null && "$tmp/m/$1/t" >/dev/null 2>&1; then
        echo "FAIL mutant $1 passed"; exit 1
    fi
    echo "mutant $1: caught"
}
mutant bytes-never-set rsx_draw_engine.c 's/    g.surfaces\[first\].gbpp = rsx_surface_color_bytes(sf.color_format);   \/\* R&C patch 8081 \*\//    (void)0;/'
mutant window-called-with-4 rsx_draw_engine.c 's/s->offset, s->pitch, s->w, s->h, eng_surf_bytes(s), &x, &y))/s->offset, s->pitch, s->w, s->h, 4u, \&x, \&y))/'
mutant window-rule-4 rsx_colour_window.h 's/s_pitch, s_w, s_h, s_bytes, 1, &x, &y)/s_pitch, s_w, s_h, 4u, 1, \&x, \&y)/'
mutant transfer-no-refusal rsx_draw_engine.c 's/    if (best != ENG_INVALID \&\& eng_surf_bytes(&g.surfaces\[best\]) != eng_transfer_bpp(g.surfaces\[best\].fmt)) {/    if (0) {/'
mutant transfer-holder-host-texel rsx_draw_engine.c 's/(u64)(d % pitch) >= (u64)s->w \* eng_surf_bytes(s)) continue;/(u64)(d % pitch) >= (u64)s->w * bpp) continue;/'
mutant compose-bytes-unknown rsx_draw_engine.c 's/        ps\[n\].bytes = eng_surf_bytes(s);/        ps[n].bytes = 0u;/'
mutant store-ignores-bytes rsx_draw_engine.c 's/    if (s->fmt != RSX_BE_FMT_R8G8B8A8 || eng_surf_bytes(s) != 4u || s->pitch < s->w \* 4u || !g.be->readback)/    if (s->fmt != RSX_BE_FMT_R8G8B8A8 || s->pitch < s->w * 4u || !g.be->readback)/;s/    if (!bpp || eng_surf_bytes(s) != bpp || !s->pitch/    if (!bpp || !s->pitch/'
mutant writeback-ignores-bytes rsx_draw_engine.c 's/    if (!bpp || eng_surf_bytes(s) != bpp || !s->pitch/    if (!bpp || !s->pitch/'
mutant base-bytes-unchecked rsx_draw_engine.c 's/            if (base_fmt == RSX_TEX_FMT_A8R8G8B8 \&\& eng_surf_bytes(\&g.surfaces\[i\]) != 4u) {/            if (0) {/'
echo "run_eng_gbpp_test: PASS"
