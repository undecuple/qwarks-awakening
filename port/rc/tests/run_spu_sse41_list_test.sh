#!/usr/bin/env bash
# Which lifted SPU images build with -msse4.1, per title, and with which flags (cmake/rc_spu_sse41_images.cmake, used by
# port/rc/CMakeLists.txt RC_SPU_SSE41_IMAGES). Runs the module with cmake -P (no configure, no lift) and checks:
#   1. the default list of every title (2026-12-01: SSE4.1 job images a default for A4O only, until each other family is measured):
#      a4o = the 27 ig job images of data/titles/a4o_igjobs.json plus the ig kernel (dir names igjob_<ea> /
#      igkernel_<ea>); dlhd = elf_008e3500 (its Edge LZMA task, default since 2026-11-23); every other title empty;
#   1b. the opt-in candidate list of every title (rc_spu_sse41_candidate, the 2026-11-30 lists): a4o, nexus101 and ffa
#      = their 27 ig job images + the ig kernel; dlhd = elf_008e3500 + the four Boomrang audio job modules;
#      collection_rc1/rc2/rc3 = their Edge LZMA task + the same four; tods and qfb = 25 images each (the Edge zlib task,
#      the policy module, igcollspu, igcollbroadspu, 21 job modules), and where the lift is on disk
#      (work/spu/<title>/lift, or RC_SPU_LIFT_ROOT) exactly its image dirs; every other title empty;
#   2. a listed image's flags: -O2 -msse4.1 -ffp-contract=off and the definitions SPU_USE_DISPATCH_MT and SPU_FMA_BASE
#      (R&C patch 7127: without SPU_FMA_BASE the fma family computes other bits, run_spu_isa_diff_test.sh);
#   3. an existing build dir's cache: an a4o cache still holding the old default (empty) follows the new default, a
#      hand-set list stays, and a later default change follows RC_SPU_SSE41_IMAGES_AUTO; NONE (the A/B's plain side)
#      selects no image, on a fresh a4o dir (no AUTO yet, where an empty value follows the 28 images) and on a
#      configured one; a build dir configured with a 2026-11-30 candidate default (AUTO = that list) follows back to
#      the new default. The count is of the list the build uses (rc_spu_sse41_selected).
# Prints the default and candidate lists.
#   nix develop .#ci --command port/rc/tests/run_spu_sse41_list_test.sh
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/../../.." && pwd)"
command -v cmake >/dev/null || { echo "SKIP run_spu_sse41_list_test: no cmake"; exit 0; }
tmp="${TMPDIR:-/tmp}/spusse41_$$"; mkdir -p "$tmp"; trap 'rm -rf "$tmp"' EXIT
mod="${RC_SSE41_MODULE:-$repo/cmake/rc_spu_sse41_images.cmake}"
# the ig images from the lift input: kernel + jobs, as lift_igjobs.py names their dirs
igjobs() {
python3 -I - "$repo/data/titles/$1_igjobs.json" <<'PYEOF'
import json, sys
j = json.load(open(sys.argv[1]))
names = ['igkernel_%08x' % int(j['kernel']['ea'], 16)] + ['igjob_%08x' % int(x['ea'], 16) for x in j['jobs']]
print(';'.join(names))
PYEOF
}
want_a4o=$(igjobs a4o); want_nexus101=$(igjobs nexus101); want_ffa=$(igjobs ffa)
brb="jobmod_0417fb7918e0_e0080;jobmod_75a815b8c089_e0080;jobmod_d1e42528bc79_e0080;jobmod_559b1c254c74_e0080"
# tods/qfb: the image dirs of the lift when it is on disk (the host test machine; CI has no lift)
lift_root="${RC_SPU_LIFT_ROOT:-$repo/work/spu}"
lift_images() {
  local d="$lift_root/$1/lift"
  [[ -d "$d" ]] || return 0
  for f in "$d"/*/spu_recomp.c; do if [[ -e "$f" ]]; then basename "$(dirname "$f")"; fi; done | tr '\n' ';'
}
cat > "$tmp/list.cmake" <<EOF
include("$mod")
foreach(g tods qfb acit acit120 nexus nexus101 a4o ffa dlhd collection collection_rc1 collection_rc2 collection_rc3)
    rc_spu_sse41_candidate("\${g}" l)
    list(LENGTH l n)
    message("LIST \${g} \${n} \${l}")
    rc_spu_sse41_default("\${g}" l)
    list(LENGTH l n)
    message("DEFAULT \${g} \${n} \${l}")
endforeach()
rc_spu_sse41_flags(o d)
message("FLAGS \${o} | \${d}")
EOF
out=$(cmake -P "$tmp/list.cmake" 2>&1) || { echo "FAIL cmake -P on the module:"; echo "$out" | head -5; exit 1; }
echo "$out" | sed -n 's/^DEFAULT \([a-z0-9_]*\) \([0-9]*\).*/default: \1 \2 image(s)/p'
echo "$out" | sed -n 's/^LIST \([a-z0-9_]*\) \([0-9]*\).*/candidate: \1 \2 image(s)/p'
fail=0
# 1. defaults: a4o its 28 ig images, dlhd its LZMA task, every other title none
while read -r tag g n l; do
  [[ "$tag" == DEFAULT ]] || continue
  case "$g" in
    a4o)  exp="$want_a4o" ;;
    dlhd) exp="elf_008e3500" ;;
    *)    exp="" ;;
  esac
  got=$(tr ';' '\n' <<<"${l:-}" | sed '/^$/d' | sort | tr '\n' ';')
  want=$(tr ';' '\n' <<<"$exp" | sed '/^$/d' | sort | tr '\n' ';')
  [[ "$got" == "$want" ]] || { echo "FAIL default $g: '$l', expected '$exp'"; fail=1; }
done <<<"$out"
[[ $(grep -c "^DEFAULT a4o 28 " <<<"$out") == 1 ]] || { echo "FAIL default a4o: expected 28 images (27 jobs + kernel)"; fail=1; }
[[ $(grep -c "^DEFAULT " <<<"$out") == 13 ]] || { echo "FAIL default: expected 13 titles listed"; fail=1; }
# 1b. candidates
while read -r tag g n l; do
  [[ "$tag" == LIST ]] || continue
  case "$g" in
    dlhd) exp="elf_008e3500;$brb" ;;
    a4o)  exp="$want_a4o" ;;
    nexus101) exp="$want_nexus101" ;;
    ffa)  exp="$want_ffa" ;;
    collection_rc1) exp="elf_006be100;$brb" ;;
    collection_rc2) exp="elf_0124a280;$brb" ;;
    collection_rc3) exp="elf_00b35800;$brb" ;;
    tods|qfb)
      exp=$(lift_images "$g")
      if [[ -z "$exp" ]]; then
        echo "note: no lift for $g under $lift_root, checking its shape only"
        n_job=$(tr ';' '\n' <<<"${l:-}" | grep -c '^jobmod_' || true)
        n_other=$(tr ';' '\n' <<<"${l:-}" | grep -cE '^(elf_[0-9a-f]{8}|pm_[0-9a-f]+|igcollspu|igcollbroadspu)$' || true)
        [[ "$n" == 25 && "$n_job" == 21 && "$n_other" == 4 ]] || { echo "FAIL $g: $n images ($n_job job modules, $n_other others), expected 25 (21 + 4)"; fail=1; }
        continue
      fi ;;
    *)    exp="" ;;
  esac
  got=$(tr ';' '\n' <<<"${l:-}" | sed '/^$/d' | sort | tr '\n' ';')
  want=$(tr ';' '\n' <<<"$exp" | sed '/^$/d' | sort | tr '\n' ';')
  if [[ "$got" != "$want" ]]; then echo "FAIL candidate $g: list '$l', expected '$exp'"; fail=1; fi
done <<<"$out"
for g in a4o nexus101 ffa; do
  [[ $(grep -c "^LIST $g 28 " <<<"$out") == 1 ]] || { echo "FAIL $g: expected 28 images (27 jobs + kernel)"; fail=1; }
done
for g in dlhd collection_rc1 collection_rc2 collection_rc3; do
  [[ $(grep -c "^LIST $g 5 " <<<"$out") == 1 ]] || { echo "FAIL $g: expected 5 images (LZMA + 4 Boomrang audio)"; fail=1; }
done
for g in tods qfb; do
  [[ $(grep -c "^LIST $g 25 " <<<"$out") == 1 ]] || { echo "FAIL $g: expected 25 images"; fail=1; }
done
flags=$(sed -n 's/^FLAGS //p' <<<"$out")
for f in -O2 -msse4.1 -ffp-contract=off; do
  grep -q -- "$f" <<<"${flags%%|*}" || { echo "FAIL flags: no $f in '$flags'"; fail=1; }
done
for f in SPU_USE_DISPATCH_MT SPU_FMA_BASE; do
  grep -qw -- "$f" <<<"${flags#*|}" || { echo "FAIL definitions: no $f in '$flags' (patch 7127 guard)"; fail=1; }
done
# 3. cache follow: run the module's function in a script with a fake cache (cmake -P has a cache API only through
#    set(CACHE), which works in script mode for the current run)
cat > "$tmp/cache.cmake" <<EOF
include("$mod")
function(case name game cached auto)
    unset(RC_SPU_SSE41_IMAGES CACHE)
    unset(RC_SPU_SSE41_IMAGES_AUTO CACHE)
    if(NOT cached STREQUAL "<none>")
        set(RC_SPU_SSE41_IMAGES "\${cached}" CACHE STRING "")
    endif()
    if(NOT auto STREQUAL "<none>")
        set(RC_SPU_SSE41_IMAGES_AUTO "\${auto}" CACHE INTERNAL "")
    endif()
    rc_spu_sse41_default("\${game}" def)
    rc_spu_sse41_cache_follow("\${game}" "\${def}")
    rc_spu_sse41_selected("\$CACHE{RC_SPU_SSE41_IMAGES}" v)
    list(LENGTH v n)
    message("CASE \${name} \${n}")
endfunction()
case(a4o_old_empty a4o "" "<none>")
case(a4o_hand_set a4o "igjob_00cac780" "<none>")
case(a4o_auto_old a4o "" "")
case(dlhd_old dlhd "elf_008e3500" "<none>")
case(tods_old tods "" "<none>")
case(tods_auto_old tods "" "")
case(nexus101_hand_set nexus101 "igjob_00c82100" "")
case(ffa_fresh_none ffa "NONE" "<none>")
case(dlhd_auto_lzma dlhd "elf_008e3500" "elf_008e3500")
case(a4o_fresh_none a4o "NONE" "<none>")
case(a4o_auto_none a4o "NONE" "\${RC_A4O_IGJOB_IMAGES}")
case(dlhd_fresh_none dlhd "NONE" "<none>")
case(tods_auto_cand tods "\${RC_TODS_SPU_IMAGES}" "\${RC_TODS_SPU_IMAGES}")
case(ffa_auto_cand ffa "\${RC_FFA_IGJOB_IMAGES}" "\${RC_FFA_IGJOB_IMAGES}")
case(dlhd_auto_cand dlhd "elf_008e3500;\${RC_BRB_AUDIO_IMAGES}" "elf_008e3500;\${RC_BRB_AUDIO_IMAGES}")
case(ffa_hand_cand ffa "\${RC_FFA_IGJOB_IMAGES}" "")
EOF
cout=$(cmake -P "$tmp/cache.cmake" 2>&1 | grep '^CASE' || true)
declare -A WANT=([a4o_old_empty]=28 [a4o_hand_set]=1 [a4o_auto_old]=28 [dlhd_old]=1 [tods_old]=0
               [tods_auto_old]=0 [nexus101_hand_set]=1 [ffa_fresh_none]=0 [dlhd_auto_lzma]=1
               [a4o_fresh_none]=0 [a4o_auto_none]=0 [dlhd_fresh_none]=0
               [tods_auto_cand]=0 [ffa_auto_cand]=0 [dlhd_auto_cand]=1 [ffa_hand_cand]=28)
for k in "${!WANT[@]}"; do
  got=$(sed -n "s/^CASE $k //p" <<<"$cout")
  [[ "$got" == "${WANT[$k]}" ]] || { echo "FAIL cache case $k: $got image(s), expected ${WANT[$k]}"; fail=1; }
done
[[ $fail == 0 ]] || exit 1
echo "PASS run_spu_sse41_list_test: defaults a4o 27 ig jobs + kernel, dlhd LZMA, others none; candidates a4o/nexus101/ffa 27 ig jobs + kernel, dlhd/collection_rc1-3 LZMA + 4 Boomrang audio, tods/qfb 25 lifted images; flags carry SPU_FMA_BASE; cache follows the default (also back from a candidate default); NONE selects none"
