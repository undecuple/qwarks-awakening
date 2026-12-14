#!/usr/bin/env bash
# Host test for R&C patch 7142 (live-draw surfaces keep the guest colour format's bytes per pixel; windows, gathers,
# surface_containing and surface_window use them). Usage: port/rc/tests/run_surf_bpp_test.sh [patched tree]
# test_surf_bpp.c drives rsx_ld_window_fit (A4O loc-4's B8 target and the A8R8G8B8 texture inside its footprint, a B8
# and an R5G6B5 window, ToD's row-8 read, 7129's refusals). Then static checks on rsx_live_draw.c: every colour
# surface_get with a colour format sets gbpp, ld_colour_window uses the fit with the surface's bytes, the gather takes
# 4-byte sources only, surface_window / the blits divide by the surface's bytes, surface_containing and the resolve
# pick the closest base and refuse it unless it has the blit's bytes. Mutants of the header (bytes equality dropped, x divided by 4, strict
# row-width check dropped, the blit bytes check dropped, the bytes check moved before the pick, the fit tested before the pick, the
# candidate chosen by its row range alone) must fail.
# Negative control: red on a tree without 7142 (rsx_surface_bpp.h missing).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
PT=${1:-"$here/../../../work/ps3recomp-patched"}
hdr="$PT/libs/video/rsx_surface_bpp.h"
src="$PT/libs/video/rsx_live_draw.c"
[ -f "$hdr" ] || { echo "FAIL rsx_surface_bpp.h missing (patch 7142 not applied): $hdr"; exit 1; }
tmp=$(mktemp -d "${TMPDIR:-/tmp}/surf_bpp.XXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
"${CC:-cc}" -std=c11 -O1 -Wall -Wextra -Werror -I"$PT/libs/video" "$here/test_surf_bpp.c" -o "$tmp/t"
"$tmp/t"
fail() { echo "FAIL $*"; exit 1; }
grep -qE '^    u32 gbpp; ' "$src" || fail "surface_t has no gbpp"
n=$(grep -c 'gbpp = rsx_surface_color_bytes(' "$src" || true)
[ "$n" -eq 3 ] || fail "gbpp set at $n colour surface_get sites, want 3 (current_surface, MRT draw, MRT clear)"
cs=$(sed -n '/^static u32 current_surface(void)/,/^}/p' "$src")
grep -qF 'gbpp = rsx_surface_color_bytes(sf.color_format)' <<<"$cs" || fail "current_surface does not set gbpp"
cw=$(sed -n '/^static int ld_colour_window(/,/^}/p' "$src")
grep -qF 'rsx_ld_window_fit(tb, t->offset, t->pitch, t->width, t->height, s->offset, s->pitch, s->w,' <<<"$cw" ||
    fail "ld_colour_window does not use rsx_ld_window_fit"
grep -qF 's->h, ld_surf_bytes(s), strict, &x, &y);' <<<"$cw" || fail "ld_colour_window does not pass the surface's bytes"
if grep -qF '/ 4u' <<<"$cw"; then fail "ld_colour_window still divides by 4"; fi
tg=$(sed -n '/^static int ld_tex_gather(/,/^}/p' "$src")
grep -qF 'if (ld_surf_bytes(s) != 4u) continue;' <<<"$tg" || fail "ld_tex_gather takes sources of other bytes per pixel"
sc=$(sed -n '/^static int surface_containing(/,/^}/p' "$src")
grep -qF 'return rsx_ld_blit_pick(s_ld_bsurf, ld_bsurf_fill(location), abs, pitch, w, h, bpp, ox, oy);' <<<"$sc" ||
    fail "surface_containing does not pick by rsx_ld_blit_pick"
bf=$(sed -n '/^static int ld_bsurf_fill(/,/^}/p' "$src")
grep -qF 's_ld_bsurf[i].bytes = ld_surf_bytes(s);' <<<"$bf" || fail "ld_bsurf_fill does not pass the surface's bytes"
[ "$(grep -c 'surface_containing(.*, LD_BLIT_BYTES, &' "$src")" -eq 3 ] || fail "a blit asks surface_containing without its bytes"
rb=$(sed -n '/^int rsx_live_draw_resolve_blit(/,/^}/p' "$src")
grep -qF 'const int si = rsx_ld_resolve_pick(s_ld_bsurf, ld_bsurf_fill(src_loc), src_abs, src_pitch, LD_BLIT_BYTES, &gx, &gy);' <<<"$rb" ||
    fail "the resolve does not pick its source by rsx_ld_resolve_pick with the blit's bytes"
sw=$(sed -n '/^static int surface_window(/,/^}/p' "$src")
grep -qF 'const u32 sb = ld_surf_bytes(s);' <<<"$sw" || fail "surface_window does not use the surface's bytes"
lb=$(sed -n '/^static u32 ld_surf_bytes(/,/^}/p' "$src")
grep -qF 'if (s->gbpp) return s->gbpp;' <<<"$lb" || fail "ld_surf_bytes ignores gbpp"
echo "static: gbpp kept (3 sites), colour window, gather, containing + resolve by blit bytes, surface_window ok"
mutant() {   # name, sed expression on the header
    mkdir -p "$tmp/m/$1"
    sed -e "$2" "$hdr" > "$tmp/m/$1/rsx_surface_bpp.h"
    if cmp -s "$hdr" "$tmp/m/$1/rsx_surface_bpp.h"; then echo "FAIL mutant $1 did not change the header"; exit 1; fi
    if "${CC:-cc}" -std=c11 -O1 -I"$tmp/m/$1" -I"$PT/libs/video" "$here/test_surf_bpp.c" -o "$tmp/m/$1/t" 2>/dev/null &&
       "$tmp/m/$1/t" >/dev/null 2>&1; then
        echo "FAIL mutant $1 passed"; exit 1
    fi
    echo "mutant $1: caught"
}
mutant bytes-any 's/ || tex_bytes != s_bytes//'
mutant x-by-4 's|x = (d % gp) / s_bytes;|x = (d % gp) / 4u;|'
mutant no-row-width 's/(uint64_t)s_w \* s_bytes > gp || //'
mutant d6-blit-any-bytes 's/    if (best < 0 || s\[best\].bytes != bpp) return -1;/    if (best < 0) return -1;/'
mutant d8-skip-before-pick 's/        if (!s\[i\].valid || abs < s\[i\].offset) continue;/        if (!s[i].valid || abs < s[i].offset || s[i].bytes != bpp) continue;/'
mutant d14-fit-before-pick 's|        if (d / pitch >= s\[i\].h \|\| (uint64_t)(d % pitch) >= (uint64_t)s\[i\].w \* s\[i\].bytes) continue;|        if ((uint64_t)(d % pitch) / bpp + w > s[i].w \|\| d / pitch + h > s[i].h) continue;|'
mutant d16-row-range-only 's|        if (d / pitch >= s\[i\].h \|\| (uint64_t)(d % pitch) >= (uint64_t)s\[i\].w \* s\[i\].bytes) continue;|        if (d / pitch >= s[i].h) continue;|'
echo "run_surf_bpp_test: PASS"
