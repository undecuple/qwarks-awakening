#!/usr/bin/env bash
# Host test for R&C patch 2178 (sampled render surfaces stay in PIXEL_SHADER_RESOURCE between draws).
# Usage: port/rc/tests/run_surf_keep_test.sh [patched tree]
# Negative control: red on a tree without 2178 (rsx_surf_keep.h missing, or the post-draw PIXEL_SHADER_RESOURCE ->
# RENDER_TARGET loop still unconditional). Static checks on rsx_live_draw.c: the three hook macros come before the
# first hooked call and are never undone, the only unhooked barrier calls are 2178's own two, every Close of g.list
# restores the lent set first, the present path, the upscaler hand-off and retire_texture are covered.
# Two tests: test_surf_keep.c drives rsx_surf_keep.h; test_surf_keep_glue.c compiles the glue of rsx_live_draw.c itself
# (the lines between "R&C patch 2178 glue begin" and "glue end") against a fake command list and a state model.
# Mutants, all must fail: header (no bound restore, no Close restore, no retire drop, no hook take, the rejected eager
# rule) and glue, one-line edits of a copy of rsx_live_draw.c (review 2026-11-24 M1-M7: the barrier hook never
# restores, the clear/bind hook does not restore, RTV slot off by one, the current draw's sampled set never reset, no
# re-acquire after a flush, Close empties the set without barriers, the acquire's StateBefore = PSR; rebase 2026-11-30
# M8: the switch on by default again, since 2178 is opt-in with LD_SURF_KEEP=1).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
PT=${1:-"$here/../../../work/ps3recomp-patched"}
src="$PT/libs/video/rsx_live_draw.c"
[ -f "$src" ] || { echo "FAIL no $src"; exit 1; }
[ -f "$PT/libs/video/rsx_surf_keep.h" ] || { echo "FAIL rsx_surf_keep.h missing (patch 2178 not applied)"; exit 1; }
# the post-draw loop: the line before 'bar.Transition.StateBefore = ..._PIXEL_SHADER_RESOURCE;' must be the guarded for
post=$(grep -n -B2 -F 'bar.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;' "$src" || true)
if ! printf '%s\n' "$post" | grep -qF 'if (!sk_keep) for (u32 k = 0; k < n_surf_used; k++) {'; then
    echo "FAIL tree still records the per-draw PSR->RT pair unconditionally (patch 2178 not applied): $src"; exit 1
fi
first_line() { grep -n -m1 -E "$1" "$src" | cut -d: -f1; }   # -m1: a | head -1 got SIGPIPE (141) under pipefail once the file had more matches
m_bar=$(first_line '^#define ResourceBarrier\(l, n, b\) ResourceBarrier\(ld_sk_bar_hook\(')
m_clr=$(first_line '^#define ClearRenderTargetView\(l, h, \.\.\.\) ClearRenderTargetView\(ld_sk_clear_hook\(')
m_om=$(first_line '^#define OMSetRenderTargets\(l, n, h, s, d\) OMSetRenderTargets\(ld_sk_om_hook\(')
[ -n "$m_bar" ] && [ -n "$m_clr" ] && [ -n "$m_om" ] || { echo "FAIL a hook macro is missing"; exit 1; }
c_bar=$(first_line 'lpVtbl->ResourceBarrier\(')
c_clr=$(first_line 'lpVtbl->ClearRenderTargetView\(')
c_om=$(first_line 'lpVtbl->OMSetRenderTargets\(')
[ "$c_bar" -gt "$m_bar" ] && [ "$c_clr" -gt "$m_clr" ] && [ "$c_om" -gt "$m_om" ] ||
    { echo "FAIL a hooked call comes before its macro (bar $c_bar/$m_bar clear $c_clr/$m_clr om $c_om/$m_om)"; exit 1; }
if grep -qE '^[[:space:]]*#[[:space:]]*undef[[:space:]]+(ResourceBarrier|ClearRenderTargetView|OMSetRenderTargets)' "$src"; then
    echo "FAIL a hook macro is undefined again"; exit 1
fi
raw=$(grep -cF -- '->ResourceBarrier)(' "$src" || true)
[ "$raw" = 2 ] || { echo "FAIL $raw unhooked '(...->ResourceBarrier)(' calls, want 2 (ld_sk_record, ld_sk_draw)"; exit 1; }
for w in ClearRenderTargetView OMSetRenderTargets; do
    n=$(grep -cF -- "->$w)(" "$src" || true)
    [ "$n" = 0 ] || { echo "FAIL $n unhooked $w calls"; exit 1; }
done
closes=$(grep -c 'g\.list->lpVtbl->Close(g\.list)' "$src" || true)
guarded=$(grep -B1 'g\.list->lpVtbl->Close(g\.list)' "$src" | grep -c 'ld_sk_restore_all(1, ' || true)
[ "$closes" -ge 2 ] && [ "$closes" = "$guarded" ] ||
    { echo "FAIL $closes Close(g.list) sites, $guarded with ld_sk_restore_all(1, ...) on the line before"; exit 1; }
for want in 'ld_sk_restore_all(0, "ld_present_body");' 'ld_sk_restore_tex(g.list, presented_surface->tex, "ld_present_body(ld_dm_blit)");' \
            'sk_drop(&g_sk, tex);' 'ld_sk_before_draw(surf_used, n_surf_used, mrt, n_mrt);' \
            'const int sk_keep = ld_sk_pre_draw(surf_used, n_surf_used, mrt, n_mrt);' \
            'ld_sk_after_draw(sk_keep, n_surf_used);'; do
    grep -qF -- "$want" "$src" || { echo "FAIL missing: $want"; exit 1; }
done
ups=$(grep -c 'cmd_list = g\.list' "$src" || true)
[ "$ups" = 1 ] || { echo "FAIL $ups places hand g.list to code outside the file (review them for lent surfaces)"; exit 1; }
grep -qF 'rsx_live_draw_debug_surf_keep_stats' "$PT/libs/video/cellGcmSys.c" || { echo "FAIL [perf-skeep] line missing"; exit 1; }
echo "static checks: macros at lines $m_bar/$m_clr/$m_om before the first calls ($c_bar/$c_clr/$c_om), 2 raw barrier calls, $closes Close sites restore first"
tmpd=$(mktemp -d "${TMPDIR:-/tmp}/test_surf_keep.XXXXXX")
trap 'rm -rf "$tmpd"' EXIT
bin="$tmpd/t"
cc -std=c11 -O1 -Wall -Wextra -I"$PT/libs/video" "$here/test_surf_keep.c" -o "$bin"
"$bin"
for m in SK_MUTANT_NO_BOUND_RESTORE SK_MUTANT_NO_CLOSE_RESTORE SK_MUTANT_NO_DROP SK_MUTANT_NO_TAKE SK_MUTANT_EAGER; do
    cc -std=c11 -O1 -Wall -Wextra -D$m -I"$PT/libs/video" "$here/test_surf_keep.c" -o "$bin.m"
    if "$bin.m" > "$bin.out" 2>&1; then echo "FAIL mutant $m passed (the test does not see it)"; exit 1; fi
    echo "mutant $m: caught ($(grep -c '^FAIL ' "$bin.out") failing checks)"
done

# The glue: extract it (with the file's own sizes) and build the harness; $1 = the rsx_live_draw.c to take it from.
glue_build() {
    local from=$1 dir=$2 nb ne
    nb=$(grep -cxF '/* R&C patch 2178 glue begin */' "$from" || true)
    ne=$(grep -cxF '/* R&C patch 2178 glue end */' "$from" || true)
    [ "$nb" = 1 ] && [ "$ne" = 1 ] || { echo "FAIL glue markers: $nb begin, $ne end, want 1 each"; return 2; }
    mkdir -p "$dir"
    { grep -E '^#define (LD_SWAP_BUFFERS|MAX_SURFACES|SRV_TABLE_SIZE)[[:space:]]' "$from"
      awk '$0 == "/* R&C patch 2178 glue begin */" {f = 1} f {print} $0 == "/* R&C patch 2178 glue end */" {f = 0}' "$from"
    } > "$dir/sk_glue.inc"
    cc -std=c11 -O1 -Wall -Wextra -Wno-unused-function -I"$dir" -I"$PT/libs/video" "$here/test_surf_keep_glue.c" \
        -o "$dir/g" > "$dir/cc.out" 2>&1 || { cat "$dir/cc.out"; echo "FAIL glue harness does not build"; return 2; }
}
glue_build "$src" "$tmpd/glue" || exit 1
"$tmpd/glue/g" 2> "$tmpd/glue/err" || { tail -5 "$tmpd/glue/err"; exit 1; }
# one-line mutants of the glue (old text -> new text, the old text must occur exactly once)
mutate() {
    python3 -c 'import sys
p, old, new = sys.argv[1:4]
s = open(p).read()
if s.count(old) != 1: sys.exit("anchor occurs %d times: %r" % (s.count(old), old))
open(p, "w").write(s.replace(old, new))' "$@"
}
glue_mutant() {   # name old new
    local d="$tmpd/$1"
    mkdir -p "$d"; cp "$src" "$d/src.c"
    mutate "$d/src.c" "$2" "$3" || { echo "FAIL glue mutant $1: anchor not found (update the mutant)"; exit 1; }
    glue_build "$d/src.c" "$d" || { echo "FAIL glue mutant $1 does not build (not a valid mutant)"; exit 1; }
    if "$d/g" > "$d/out" 2> "$d/err"; then echo "FAIL glue mutant $1 passed (the test does not see it)"; exit 1; fi
    echo "glue mutant $1: caught ($(sed -n 's/^[0-9]* checks, \([0-9]*\) failed$/\1/p' "$d/out") failing checks, verify miss lines $(grep -c '^\[skeep-miss\]' "$d/err"))"
}
glue_mutant M1_barhook_never 'b[i].Transition.StateBefore == D3D12_RESOURCE_STATE_RENDER_TARGET &&' \
    'b[i].Transition.StateBefore == D3D12_RESOURCE_STATE_COPY_SOURCE &&'
glue_mutant M2_needrt_norestore $'    ld_sk_restore_tex(l, t, fn);\n    if (g_sk_verify && g_sk_vst[s]' \
    $'    if (g_sk_verify && g_sk_vst[s]'
glue_mutant M3_rtvslot_off1 'return (int)(k - LD_SWAP_BUFFERS);' 'return (int)(k - LD_SWAP_BUFFERS + 1);'
glue_mutant M4_stale_cur $'    if (!keep) g_sk_st[0] += nu, g_sk_st[6] += nu;\n    g_sk_ncur = 0;\n' \
    $'    if (!keep) g_sk_st[0] += nu, g_sk_st[6] += nu;\n'
glue_mutant M5_no_reacq 'nu && g_sk_draw_gen != g_sk_list_gen)' 'nu && 0)'
glue_mutant M6_close_no_barrier '    if (n && g.list) {' '    if (0) {'
glue_mutant M7_acquire_swapped $'StateBefore = i < nr ? D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE\n                                             : D3D12_RESOURCE_STATE_RENDER_TARGET;' \
    'StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;'
glue_mutant M8_default_on "g_sk_mode = (e && e[0] == '1') ? 1 : 0;" "g_sk_mode = (e && e[0] == '0') ? 0 : 1;"
echo "PASS run_surf_keep_test"
