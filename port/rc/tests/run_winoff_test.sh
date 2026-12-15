#!/usr/bin/env bash
# Host test for R&C patch 7141 (NV4097_SET_WINDOW_OFFSET shifts the colour and zeta addresses; the live-draw present
# composes the surfaces inside a display buffer at their rows). Usage: port/rc/tests/run_winoff_test.sh [patched tree]
# test_winoff.c (linked with libs/video/rsx_dispatch.c) runs twice: default (shift applied) and LD_WINOFF=0 (old
# addresses) and checks the raw getter's target rules and the present decision (D1). Then static
# checks on the glue: live draw and (since 8080) the draw engine read shifted addresses; compose is decided by the pure select
# and keeps 6006's choice otherwise; 6006's base match uses the content generation. Mutants of the header (x not
# doubled for AA, y scaled like x, newest first, the generation filter dropped, the pitch rule dropped, B8 as 4 bytes; D1: the shift gate or the
# placeable-newest rule dropped: all targets active, swizzled by the register pitch, depth always in use: stencil
# counted for Z16) and of rsx_dispatch.c (clears by the draw rule: seen never set: the two-sided stencil
# register read: masked draws left unmoved) must fail. the rule's register numbers match live draw's table.
# Negative control: red on a tree without 7141 (rsx_window_offset.h missing).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
PT=${1:-"$here/../../../work/ps3recomp-patched"}
hdr="$PT/libs/video/rsx_window_offset.h"
dsp="$PT/libs/video/rsx_dispatch.c"
ld="$PT/libs/video/rsx_live_draw.c"
[ -f "$hdr" ] || { echo "FAIL rsx_window_offset.h missing (patch 7141 not applied): $hdr"; exit 1; }
tmp=$(mktemp -d "${TMPDIR:-/tmp}/winoff.XXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
build() {   # out, include dir for the header
    "${CC:-cc}" -std=gnu17 -O1 -Wall -Wextra -Werror -I"$2" -I"$PT/libs/video" -I"$PT/include" \
        -c "$here/test_winoff.c" -o "$1.o" &&
    "${CC:-cc}" -std=gnu17 -O1 -w -I"$2" -I"$PT/libs/video" -I"$PT/include" -c "$dsp" -o "$1-dsp.o" &&
    "${CC:-cc}" "$1.o" "$1-dsp.o" -o "$1"
}
build "$tmp/t" "$PT/libs/video"
"$tmp/t" 2>"$tmp/err" || { cat "$tmp/err"; echo "FAIL test_winoff (default)"; exit 1; }
LD_WINOFF=0 "$tmp/t" 2>"$tmp/err" || { cat "$tmp/err"; echo "FAIL test_winoff (LD_WINOFF=0)"; exit 1; }
# static checks on the glue
fail() { echo "FAIL $*"; exit 1; }
grep -qE '^#define M_WINDOW_OFFSET +0x02B8' "$dsp" || fail "M_WINDOW_OFFSET is not 0x02B8"
grep -qF 'getenv("LD_WINOFF")' "$dsp" || fail "no LD_WINOFF switch"
# D2: live draw asks for shifted addresses at every surface read
n_raw=$(grep -c 'rsx_dsp_get_surface(&g.rsx\|rsx_dsp_get_surface_shifted(&g.rsx' "$ld" || true)
n_sh=$(grep -c 'LD_GET_SURFACE(&' "$ld" || true)
[ "$n_raw" -eq 0 ] && [ "$n_sh" -ge 20 ] || fail "live draw: $n_raw direct and $n_sh LD_GET_SURFACE reads (want 0 and >= 20)"
grep -qF '#define LD_GET_SURFACE(out) rsx_dsp_get_surface_shifted_ctx(&g.rsx, (out), g_ld_in_clear)' "$ld" ||
    fail "LD_GET_SURFACE does not pass the clear context"
# CLEAR_SURFACE reads the surface in the clear context
sc=$(sed -n '/^static void sink_clear(void\* user/,/^}/p' "$ld")
grep -qF 'g_ld_in_clear = 1;' <<<"$sc" && grep -qF 'g_ld_in_clear = 0;' <<<"$sc" || fail "sink_clear does not set the clear context"
gs=$(sed -n '/^void rsx_dsp_get_surface_shifted_ctx(/,/^}/p' "$dsp")
grep -qF 'if (clear || rsx_depth_in_use(out->depth_format,' <<<"$gs" || fail "a clear does not always move the zeta"
grep -qF 'const u32 active = rsx_rt_active_mask(out->color_target);' <<<"$gs" ||
    fail "colour targets do not move on every draw (live draw binds one for every draw)"
# the register numbers the rule reads agree with live draw's own table
for n in STENCIL_TEST_ENABLE:STENCIL_TEST_ENABLE DEPTH_TEST_ENABLE:DEPTH_TEST_ENABLE DEPTH_WRITE_ENABLE:DEPTH_WRITE \
         DEPTH_FUNC:DEPTH_FUNC DEPTH_BOUNDS_TEST_ENABLE:DEPTH_BOUNDS_ENABLE DEPTH_BOUNDS_MIN:DEPTH_BOUNDS_MIN \
         DEPTH_BOUNDS_MAX:DEPTH_BOUNDS_MAX; do
    a=$(grep -m1 -oE "^#define M_${n%%:*} +0x[0-9A-Fa-f]+" "$dsp" | awk '{print tolower($3)}')
    b=$(grep -m1 -oE "^#define M_${n##*:} +0x[0-9A-Fa-f]+" "$ld" | awk '{print tolower($3)}')
    [ -n "$a" ] && [ "$a" = "$b" ] || fail "rsx_dispatch.c M_${n%%:*} $a differs from live draw's M_${n##*:} $b"
done
# 8080: the draw engine reads every surface through the shifted getter (eng_get_surface; raw only with LD_WINOFF=0 or a
# backend without color_copy_rect) and composes its present through the same pure select (run_eng_winoff_test.sh has
# the behaviour)
E="$PT/libs/video/rsx_draw_engine.c"
grep -qF 'if (eng_winoff_on()) rsx_dsp_get_surface_shifted_ctx(rsx, sf, s_eng_in_clear);' "$E" ||
    fail "the draw engine does not read shifted addresses (8080)"
n_eraw=$(grep -c 'rsx_dsp_get_surface(&g.rsx\|rsx_dsp_get_surface(rsx, &' "$E" || true)
n_esh=$(grep -c 'eng_get_surface(&' "$E" || true)
[ "$n_eraw" -eq 0 ] && [ "$n_esh" -ge 8 ] || fail "draw engine: $n_eraw direct and $n_esh eng_get_surface reads (want 0 and >= 8)"
grep -qF 'rsx_present_compose_select(d->offset, d->pitch, d->width, d->height, 4u, ps, (int)n, dst_gen, plan,' "$E" ||
    fail "the draw engine's present does not decide through rsx_present_compose_select"
# D1: the present decision is the pure select; nothing placeable keeps 6006's choice
cmp=$(sed -n '/^static u32 ld_present_compose(/,/^}/p' "$ld")
grep -qF 'rsx_present_compose_select(db->offset, db->pitch, db->width, db->height, 4u, ps, n, dst_gen, plan,' <<<"$cmp" ||
    fail "ld_present_compose does not decide through rsx_present_compose_select"
grep -qF 'if (np <= 0) return LD_INVALID_SURFACE;' <<<"$cmp" || fail "ld_present_compose overrides 6006 when nothing is placed"
grep -qF 'ps[n].shifted = s->winoff != 0;' <<<"$cmp" || fail "the shifted flag does not reach the decision"
[ "$(grep -c 'winoff = .*win_shifted' "$ld")" -eq 3 ] || fail "winoff flag not set at the 3 colour surface_get sites"
# 6006's base match by the last content write
grep -qF 'const u32 gen = rsx_dsp_winoff_on() && rsx_dsp_winoff_seen() ? ld_surf_content_gen(&g.surfaces[i])' "$ld" ||
    fail "6006 base match not by content gen, gated on a seen window offset"
m=$(grep -n 'Patch 6006: several surfaces' "$ld" | cut -d: -f1)
c=$(grep -n 'const u32 composed = ld_present_compose(display, buffer_id);' "$ld" | cut -d: -f1)
[ -n "$m" ] && [ -n "$c" ] && [ "$c" -gt "$m" ] && [ "$c" -le $((m + 24)) ] ||
    fail "the present does not call ld_present_compose after 6006's match (6006=$m compose=$c)"
echo "static: live draw and engine shifted, select-gated compose, winoff flags, 6006 content gen ok"
mutant() {   # name, sed expression on the header
    mkdir -p "$tmp/m/$1"
    sed -e "$2" "$hdr" > "$tmp/m/$1/rsx_window_offset.h"
    if cmp -s "$hdr" "$tmp/m/$1/rsx_window_offset.h"; then echo "FAIL mutant $1 did not change the header"; exit 1; fi
    if build "$tmp/m/$1/t" "$tmp/m/$1" 2>/dev/null && "$tmp/m/$1/t" >/dev/null 2>&1; then
        echo "FAIL mutant $1 passed"; exit 1
    fi
    echo "mutant $1: caught"
}
mutant aa-ignored 's/return pitch \* y + texel_bytes \* aa_sx \* x;/return pitch * y + texel_bytes * x;/'
mutant y-scaled 's/return pitch \* y + texel_bytes \* aa_sx \* x;/return pitch * y * aa_sx + texel_bytes * aa_sx * x;/'
mutant newest-first 's/while (j > 0 \&\& s\[out\[j - 1\].src\].gen > s\[i\].gen)/while (j > 0 \&\& s[out[j - 1].src].gen < s[i].gen)/'
mutant no-gen-filter 's/ || s\[i\].gen <= base_gen//'
mutant no-pitch-rule 's/ || gp != d_pitch//'
mutant b8-as-4 's/case 0x9u:                                   return 1u;/case 0x9u: return 4u;/'
mutant d1-no-shift-gate 's/    if (!s\[newest\].shifted) return 0;/    (void)0;/'
mutant d1-newest-not-required 's/        if (out\[j\].src == newest) return k;/        if (1) return k;/'
mutant d5-all-targets 's/    case 0x02u: return 0x2u;/    case 0x02u: return 0xFu;/'
mutant d5-swizzle-register 's/return raster_type == 2u ? width_samples \* (texel_bytes ? texel_bytes : 4u) : reg_pitch;/return reg_pitch;/'
mutant d5-depth-always 's/    if (!depth_test) return 0;/    if (!depth_test) return 1;/'
mutant d10-stencil-any-zeta 's/    if (stencil_test \&\& depth_format == 2u) return 1;/    if (stencil_test) return 1;/'
# dispatch mutants (the getter's glue)
dmutant() {   # name, sed expression on rsx_dispatch.c
    mkdir -p "$tmp/dm/$1"
    sed -e "$2" "$dsp" > "$tmp/dm/$1/rsx_dispatch.c"
    if cmp -s "$dsp" "$tmp/dm/$1/rsx_dispatch.c"; then echo "FAIL mutant $1 did not change rsx_dispatch.c"; exit 1; fi
    if dsp="$tmp/dm/$1/rsx_dispatch.c" build "$tmp/dm/$1/t" "$PT/libs/video" 2>/dev/null && "$tmp/dm/$1/t" >/dev/null 2>&1; then
        echo "FAIL mutant $1 passed"; exit 1
    fi
    echo "mutant $1: caught"
}
dmutant d7-clear-draw-rule 's/    if (clear || rsx_depth_in_use(out->depth_format,/    if (rsx_depth_in_use(out->depth_format,/'
dmutant d9-seen-never 's/    if (out->win_shifted) s_winoff_seen = 1;/    (void)0;/'
dmutant d12-two-sided-register 's/^#define M_STENCIL_TEST_ENABLE   0x0328/#define M_STENCIL_TEST_ENABLE   0x0348/'
dmutant d13-masked-unmoved 's/    const u32 active = rsx_rt_active_mask(out->color_target);/    const u32 active = rsx_dsp_reg(rsx, M_COLOR_MASK) ? rsx_rt_active_mask(out->color_target) : 0u;/'
echo "run_winoff_test: PASS"
