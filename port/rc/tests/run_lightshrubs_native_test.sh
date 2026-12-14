#!/usr/bin/env bash
# Host test of the native JobLightShrubs kernel (port/rc/spu_native, the RE notes s.46; R&C 2026-12-10).
# Part 1 (no game data): tools/spu/native_hooks.py on a synthetic lift (hooked, idempotent, --check, an unhooked copy
#   fails --check), the hooked synthetic TU compiles with the collection titles' SPU flags (plain x86-64) and the
#   -msse4.1 -DSPU_FMA_BASE flags, and the RC_NATIVE_LIGHTSHRUBS parser (unset/0/1/verify/other).
# Part 2 (local only; SKIP without the lift, which is game-derived): the real lifted job (RC_LIGHTSHRUBS_LIFT, default
#   work/spu/collection_rc1/lift/jobmod_24a6b4a806a9_e1390; RC2/RC3/DLHD have the same file) hooked, linked with the
#   patched SPU runtime, native against lifted on generated states (lightshrubs_native_test.c): whole LS + r0 r1
#   r80..r127 + pc equal, 2 seeds x RC_LS_STATES states (default 1000) x MXCSR 1F80 (IEEE), 9FC0 (FTZ|DAZ, KZ3_SPU_FTZ),
#   FFC0 (RC_SPU_XFLOAT), in both build arms; verify mode; five kernel mutants caught; ns per vertex (RC_LS_BENCH=0 skips).
# RC_P3R_TREE = a tree made by tools/ps3recomp-patched.sh (default work/ps3recomp-patched of this checkout). cc (CC).
#   nix develop .#ci --command port/rc/tests/run_lightshrubs_native_test.sh
set -uo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/../../.." && pwd)"
T="${RC_P3R_TREE:-$repo/work/ps3recomp-patched}"; SPU="$T/runtime/spu"
NAT="$repo/port/rc/spu_native"
[[ -f $SPU/spu_drain.c ]] || { echo "FAIL: no patched toolkit at $T (tools/ps3recomp-patched.sh)"; exit 1; }
if [[ -n "${RC_LS_KEEP:-}" ]]; then OUT="$RC_LS_KEEP"; mkdir -p "$OUT"   # keep the binaries (profiling by hand)
else OUT="$(mktemp -d "${TMPDIR:-/tmp}/rc-lsnative.XXXXXX")"; trap 'rm -rf "$OUT"' EXIT; fi
fail=0
ok() { echo "PASS $1"; }
bad() { echo "FAIL $1"; fail=1; }
CC="${CC:-cc}"
INC=(-I"$T/include" -I"$SPU" -I"$T/runtime/platform" -I"$T/runtime/diag")
F=(-std=gnu17 -O2 -fno-strict-aliasing -DNDEBUG -w)
RT=(-msse4.1 -ffp-contract=off)
PLAIN=(-DSPU_USE_DISPATCH_MT)                                          # collection_rc1-3 / dlhd job modules (2026-12-01 defaults)
SSE41=(-DSPU_USE_DISPATCH_MT -msse4.1 -ffp-contract=off -DSPU_FMA_BASE)   # an image in RC_SPU_SSE41_IMAGES
c() { "$CC" "$@" >>"$OUT/build.log" 2>&1 || { echo "FAIL build: $(grep -m3 -E 'error|undefined' "$OUT/build.log" | cut -c1-240)"; exit 1; }; }
JOB=jobmod_24a6b4a806a9_e1390

# ---- part 1: the rewrite on a synthetic lift ----
S="$OUT/synth/$JOB"; mkdir -p "$S"
cat >"$S/spu_recomp.h" <<EOF
#pragma once
#include "spu_context.h"
SPU_ABI void ${JOB}_spu_func_000048B4(spu_context* ctx);
SPU_ABI void ${JOB}_spu_func_000048B8(spu_context* ctx);
EOF
cat >"$S/spu_recomp.c" <<EOF
/* synthetic stand-in for a lifted job TU */
#include "spu_recomp.h"
#include "spu_helpers.h"
static int s_spu_ib_gid;
SPU_ABI void ${JOB}_spu_func_000048B4(spu_context* ctx) {
        SPU_HOP(ctx, 0x48B8, ${JOB}_spu_func_000048B8);
}

SPU_ABI void ${JOB}_spu_func_000048B8(spu_context* ctx) {
        ctx->gpr[3] = spu_fa(ctx->gpr[4], ctx->gpr[5]);
        SPU_RET(ctx);
}

void ${JOB}_spu_recomp_register(void) { (void)s_spu_ib_gid; }
EOF
cp -r "$OUT/synth" "$OUT/synth_unhooked"
r1="$(python3 -I "$repo/tools/spu/native_hooks.py" "$OUT/synth")"; r2="$(python3 -I "$repo/tools/spu/native_hooks.py" "$OUT/synth")"
python3 -I "$repo/tools/spu/native_hooks.py" "$OUT/synth" --check >/dev/null; rc=$?
python3 -I "$repo/tools/spu/native_hooks.py" "$OUT/synth_unhooked" --check >/dev/null; rcu=$?
if grep -q ' hooked (RC_NATIVE_LIGHTSHRUBS)' <<<"$r1" && grep -q 'already hooked' <<<"$r2" && [[ $rc -eq 0 && $rcu -eq 1 ]] &&
   [[ $(grep -c "_spu_func_000048B8_lifted(" "$S/spu_recomp.c") -eq 2 ]] && grep -q '^static SPU_ABI void .*_000048B8_lifted(spu_context\* ctx) {$' "$S/spu_recomp.c"; then
  ok "native_hooks.py: hooked once (lifted body renamed static, switch under the original name), idempotent, --check 0; an unhooked lift fails --check"
else bad "native_hooks.py: [$r1] [$r2] check=$rc unhooked=$rcu"; fi
c "${F[@]}" "${PLAIN[@]}" -I"$S" -I"$NAT" "${INC[@]}" -c "$S/spu_recomp.c" -o "$OUT/synth_plain.o"
c "${F[@]}" "${SSE41[@]}" -I"$S" -I"$NAT" "${INC[@]}" -c "$S/spu_recomp.c" -o "$OUT/synth_sse41.o"
ok "hooked synthetic TU compiles: plain x86-64 (the collection/DLHD job flags) and -msse4.1 -DSPU_FMA_BASE"
if command -v x86_64-w64-mingw32-gcc >/dev/null; then
  if x86_64-w64-mingw32-gcc -std=gnu17 -fsyntax-only -O2 "${PLAIN[@]}" -I"$S" -I"$NAT" "${INC[@]}" "$S/spu_recomp.c" >"$OUT/mingw.log" 2>&1
  then ok "MinGW syntax check of the hooked TU"; else bad "MinGW: $(grep -m2 error "$OUT/mingw.log")"; fi
else echo "SKIP MinGW syntax check (no x86_64-w64-mingw32-gcc; .#win has it)"; fi
if "$CC" -dumpmachine 2>/dev/null | grep -q mingw; then   # .#win: CC is the cross compiler, nothing here can run
  echo "SKIP host runs (CC=$CC is a cross compiler; .#ci runs them)"
  [[ $fail -eq 0 ]] && { echo "== run_lightshrubs_native_test: PASS"; exit 0; }
  echo "== run_lightshrubs_native_test: FAIL"; exit 1
fi

# runtime objects (shared by the parser check and part 2)
objs=()
for s in spu_channels.c spu_drain.c spu_lockstep.c spu_coherency.c spu_workload.c spurs_policy.c spurs_job.c \
         spu_tsp_weak.c spu_vm_pagemap.c spurs_policy_blob_weak.c spu_interp.c; do
  c "${F[@]}" "${RT[@]}" "${INC[@]}" -c "$SPU/$s" -o "$OUT/rt_${s%.c}.o"; objs+=("$OUT/rt_${s%.c}.o")
done
for s in "$T/runtime/platform/win32_compat.c" "$T/runtime/diag/kz3_wait_acct.c"; do
  o="$OUT/rt_$(basename "$s" .c).o"; c "${F[@]}" "${RT[@]}" "${INC[@]}" -c "$s" -o "$o"; objs+=("$o")
done

# the switch parser: rcn_lightshrubs_mode() in a TU that includes the glue the way a hooked lift does
cat >"$OUT/mode.c" <<'EOF'
#include "spu_context.h"
#include "spu_helpers.h"
#include "rc_spu_native_lifted.h"
uint8_t* vm_base; uint32_t ppu_vm_size;
void spu_thread_publish_ctx(uint32_t tid, void* c) { (void)tid; (void)c; }
void ppu_resv_break_store(uint64_t ea) { (void)ea; }
void ps3_ww_report_inline(uint32_t a, uint64_t v, int w) { (void)a; (void)v; (void)w; }
unsigned long long ps3_ms_now(void) { return 0; }
uint32_t g_ww_lo = 0xFFFFFFFFu, g_ww_hi; int g_resv_store_active; uint32_t g_barrier_sync_watch;
uint32_t g_ydkj_real_spurs_ea, g_ydkj_real_taskset_ea, g_ydkj_real_taskid;
void spurs_ef_set_from_spu(uint32_t ea, uint16_t bits) { (void)ea; (void)bits; }
void ydkj_wake_all_event_flags(void) {}
void spurs_pm_build_context(spu_context* c, uint32_t a, uint32_t b, uint32_t d) { (void)c; (void)a; (void)b; (void)d; }
uint32_t g_spu_image_src_ea, g_spu_image_ls_start, g_spu_image_span;
int main(void) { printf("mode=%d\n", rcn_lightshrubs_mode()); return 0; }
EOF
c "${F[@]}" "${PLAIN[@]}" -I"$NAT" "${INC[@]}" -c "$OUT/mode.c" -o "$OUT/mode.o"
"$CC" "$OUT/mode.o" "${objs[@]}" -pthread -lm -o "$OUT/mode" >>"$OUT/build.log" 2>&1
if [[ -x $OUT/mode ]]; then
  got="$(for v in UNSET 0 1 verify 10 yes; do if [[ $v == UNSET ]]; then env -u RC_NATIVE_LIGHTSHRUBS "$OUT/mode"; else RC_NATIVE_LIGHTSHRUBS=$v "$OUT/mode"; fi | tail -1; done | tr '\n' ' ')"
  lines="$(RC_NATIVE_LIGHTSHRUBS=1 "$OUT/mode" | grep -c '^\[spu-native\] RC_NATIVE_LIGHTSHRUBS=1: ')"
  if [[ "$got" == "mode=0 mode=0 mode=1 mode=2 mode=0 mode=0 " && $lines -eq 1 ]]; then
    ok "RC_NATIVE_LIGHTSHRUBS: unset/0/10/yes = off, 1 = native, verify = verify; one [spu-native] line when on"
  else bad "switch parser: [$got] lines=$lines"; fi
else bad "switch parser did not link: $(grep -m2 -E 'undefined|error' "$OUT/build.log")"; fi

# ---- part 2: the real lift ----
LIFT="${RC_LIGHTSHRUBS_LIFT:-$repo/work/spu/collection_rc1/lift/$JOB}"
if [[ ! -f $LIFT/spu_recomp.c ]]; then
  echo "SKIP real-lift part: no lift at $LIFT (game-derived, local only; RC_LIGHTSHRUBS_LIFT=...)"
else
  L="$OUT/lift/$JOB"; mkdir -p "$L"
  sed -e 's|#include "../../runtime/spu/|#include "|' "$LIFT/spu_recomp.c" >"$L/spu_recomp.c"
  sed -e 's|#include "../../runtime/spu/|#include "|' "$LIFT/spu_recomp.h" >"$L/spu_recomp.h"
  python3 -I "$repo/tools/spu/native_hooks.py" "$OUT/lift" >/dev/null || bad "native_hooks.py on the real lift"
  arm() {  # name flags... -> $OUT/t_<name>
    local n="$1"; shift
    c "${F[@]}" "$@" -I"$L" -I"$NAT" "${INC[@]}" -DLIFT_C="\"$L/spu_recomp.c\"" -c "$here/lightshrubs_native_test.c" -o "$OUT/t_$n.o"
    c "$OUT/t_$n.o" "${objs[@]}" -pthread -lm -o "$OUT/t_$n"
  }
  arm plain "${PLAIN[@]}"; arm sse41 "${SSE41[@]}"
  N="${RC_LS_STATES:-1000}"
  for a in plain sse41; do
    for csr in 1F80 9FC0 FFC0; do
      for seed in 1 2; do
        r="$(nice -n 19 "$OUT/t_$a" check "$seed" "$N" "$csr" 2>&1)"; rc=$?
        if [[ $rc -eq 0 ]] && grep -q '^check: PASS' <<<"$r"; then ok "[$a] $(grep '^check: PASS' <<<"$r" | sed 's/^check: PASS //')"
        else bad "[$a] seed $seed MXCSR $csr: $(grep -E '^  |^check' <<<"$r" | head -4)"; fi
      done
    done
  done
  r="$(nice -n 19 "$OUT/t_plain" check 3 200 1F80 verify 2>&1)"; rc=$?
  if [[ $rc -eq 0 ]] && grep -q '^check: PASS' <<<"$r" && grep -q 'verify counters: 200 batches, 0 differ' <<<"$r"; then
    ok "verify mode: the lifted result kept, 200 batches compared, 0 differ ($(grep -o '[0-9]* unfinished' <<<"$r" | tail -1))"
  else bad "verify mode: $(grep -E '^check|^  ' <<<"$r" | head -3)"; fi
  for m in 1 2 3 4 5; do   # each kernel mutant must be caught
    c "${F[@]}" "${PLAIN[@]}" -DRCN_MUTANT=$m -I"$L" -I"$NAT" "${INC[@]}" -DLIFT_C="\"$L/spu_recomp.c\"" -c "$here/lightshrubs_native_test.c" -o "$OUT/m$m.o"
    c "$OUT/m$m.o" "${objs[@]}" -pthread -lm -o "$OUT/m$m"
    r="$(nice -n 19 "$OUT/m$m" check 1 64 1F80 2>&1)"; rc=$?
    if [[ $rc -ne 0 ]] && grep -q '^check: FAIL' <<<"$r"; then ok "mutant $m caught: $(grep -m1 '^  ' <<<"$r" | sed 's/^  //')"
    else bad "mutant $m not caught: $(grep '^check' <<<"$r")"; fi
  done
  if [[ $m -eq 5 ]]; then   # verify mode reports a wrong kernel too
    r="$(nice -n 19 "$OUT/m3" check 1 16 1F80 verify 2>&1)"
    grep -q 'verify mode counted a difference' <<<"$r" && grep -q '^\[spu-native\] lightshrubs verify: batch .* DIFFERS' <<<"$r" &&
      ok "verify mode catches mutant 3 (DIFFERS line, counter)" || bad "verify mode missed mutant 3: $(grep -m2 -E '^check|spu-native' <<<"$r")"
  fi
  if [[ "${RC_LS_BENCH:-1}" != 0 ]]; then
    for a in plain sse41; do
      for n in 64 256; do
        r="$(nice -n 19 "$OUT/t_$a" bench "$n" 400 1F80 2>&1)"
        grep -q 'outputs equal' <<<"$r" && echo "INFO [$a] $r" || bad "[$a] bench: $r"
      done
    done
  fi
fi
[[ $fail -eq 0 ]] && echo "== run_lightshrubs_native_test: PASS" || echo "== run_lightshrubs_native_test: FAIL"
exit $fail
