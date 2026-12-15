#!/usr/bin/env bash
# Host test for R&C patch 8082 (the draw engine's side of 7134 with 7142's bytes rule: texture gather across several
# same-pitch colour surfaces). Usage: port/rc/tests/run_eng_tex_gather_test.sh [patched tree]
# Builds test_engp_tex_gather.c (the engine with the toolkit's stub backend and a recording color_copy_rect) and runs
# it, default and PS3RECOMP_ENG_TEX_GATHER=0 (guest bytes, the engine before 8082). Then mutants, each of which must
# fail: the bind call removed, the 4-bytes-per-pixel source rule dropped, the cache key blind to a source's new write,
# depth writers left out (the =2 diagnostic as default), guest bands not uploaded, other colour writers ignored, guest
# rows read before their writers are stored, a guest change not re-hashed, a writer dropped at the TG_MAX_SRC cap,
# a surface stored alone (refuter 2 D1), range stores ordered by the last draw (D3), the forced stores not counted (D2). Negative control: red on a tree
# without 8082.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
PT=${1:-"$here/../../../work/ps3recomp-patched"}
V="$PT/libs/video"
eng="$V/rsx_draw_engine.c"
grep -q 'R&C patch 8082' "$eng" || { echo "FAIL rsx_draw_engine.c has no patch 8082"; exit 1; }
tmp=$(mktemp -d "${TMPDIR:-/tmp}/engtgath.XXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
srcs=(rsx_dispatch.c rsx_vertex_compact.c rsx_texture_layout.c rsx_vp_decompiler.c rsx_fp_decompiler.c)
for f in "${srcs[@]}"; do
    "${CC:-cc}" -std=gnu17 -O1 -w -I"$V" -I"$PT/include" -c "$V/$f" -o "$tmp/${f%.c}.o"
done
build() {   # out, directory holding the rsx_draw_engine.c to test
    "${CC:-cc}" -std=gnu17 -O1 -Wall -Wextra -Werror -I"$2" -I"$V" -I"$PT/include" -c "$here/test_engp_tex_gather.c" \
        -o "$1.o" && "${CC:-cc}" "$1.o" "${srcs[@]/#/$tmp/}" -lm -lpthread -o "$1"
}
srcs=("${srcs[@]/%.c/.o}")
build "$tmp/t" "$V"
"$tmp/t" >/dev/null 2>"$tmp/err" || { grep FAIL "$tmp/err"; echo "FAIL test_engp_tex_gather (default)"; exit 1; }
PS3RECOMP_ENG_TEX_GATHER=0 "$tmp/t" >/dev/null 2>"$tmp/err" || { grep FAIL "$tmp/err"; echo "FAIL test_engp_tex_gather (PS3RECOMP_ENG_TEX_GATHER=0)"; exit 1; }
echo "test_engp_tex_gather: default and PS3RECOMP_ENG_TEX_GATHER=0 pass"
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
mutant no-bind-call rsx_draw_engine.c 's/            const u32 gat = eng_tex_gather(&t);/            const u32 gat = 0;/'
mutant any-bytes-source rsx_draw_engine.c 's/                           eng_surf_bytes(s) == 4u \&\& gp == t->pitch;/                           gp == t->pitch;/'
mutant key-blind-to-writes rsx_draw_engine.c 's/        res\[n\] = source ? ((u64)s->handle << 40) ^ s->content_serial : 0u;/        res[n] = source ? (u64)s->handle : 0u;/'
mutant other-writers-ignored rsx_draw_engine.c 's/        src\[n\].off = s->offset; src\[n\].pitch = gp; src\[n\].w = s->w; src\[n\].h = s->h;/        if (!source) continue; \&/'
mutant no-store-before-guest rsx_draw_engine.c 's/            s_tgath_wb += eng_writeback_dirty(t->location, t->offset + b\[i\].row0 \* t->pitch,/            if (0) s_tgath_wb += eng_writeback_dirty(t->location, t->offset + b[i].row0 * t->pitch,/'
mutant guest-change-ignored rsx_draw_engine.c 's/            s_tgath\[k\].guest_frame = g.frames - 1u;/            (void)0;/'
mutant cap-drops-writer rsx_draw_engine.c 's/        if (n == TG_MAX_SRC) return eng_tgath_decline(t, "more writers than TG_MAX_SRC");/        if (n == TG_MAX_SRC) break;/'
mutant depth-ignored rsx_draw_engine.c 's/    for (u32 i = 0; eng_tgath_on() != 2 \&\& i < g.n_zdepths/    for (u32 i = 0; 0 \&\& i < g.n_zdepths/'
mutant guest-not-uploaded rsx_draw_engine.c 's/            g.be->color_target_write(g.be->user, s_tgath\[k\].tex, 0, b\[i\].row0,/            if (0) g.be->color_target_write(g.be->user, s_tgath[k].tex, 0, b[i].row0,/'
mutant surface-stored-alone rsx_draw_engine.c 's/    (void)eng_writeback_dirty(s->location, s->offset, end > 0xFFFFFFFFull ? 0xFFFFFFFFu : (u32)end);/    (void)eng_surface_writeback(slot);/'
mutant order-by-last-draw rsx_draw_engine.c 's/        q\[n\].serial = s->content_serial ? s->content_serial : s->color_serial;/        q[n].serial = s->color_serial;/'
mutant forced-stores-uncounted rsx_draw_engine.c 's/            s_tgath_wb += eng_writeback_dirty(/            (void)eng_writeback_dirty(/'
echo "run_eng_tex_gather_test: PASS"
