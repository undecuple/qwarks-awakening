#!/usr/bin/env bash
# Host test of toolkit patch 7143 (runtime/ppu/ppu_soft_fma.h): exact, correctly rounded software fma/fmaf for lifted
# PPU code built without FMA hardware, and its two callers (the lifter's ppu_fmadd_core text, ppu_vmx.h's vmx_fmaf).
# test_ppu_soft_fma.c compares ppu_soft_fma (+ its slow path alone), ppu_soft_fmaf (+ slow path alone) and
# vmx_vmaddfp/vmx_vnmsubfp bit for bit with an exact big-integer reference on a hard input mix (midpoints, cancellation,
# subnormal results, overflow, huge exponent gaps, zeros, inf/NaN, the fast-path window's edges) plus random inputs;
# five deliberately wrong variants must each mismatch (negative controls). check_soft_fma_ref.py checks the reference
# itself against Python Fractions on a sample. Built natively with every available compiler (gcc, clang; RC_TEST_CC=...
# for one) and, when x86_64-w64-mingw32-gcc and wine are on PATH (`nix develop .#win`, system wine), as a MinGW exe
# run under plain Wine (no Proton, no GPU, own throwaway prefix); that half also prints the MinGW library's own
# fma/fmaf mismatch counts (report only). No game data. Exit 0 = PASS.
#   nix develop --command nice -n 19 port/rc/tests/run_ppu_soft_fma_test.sh
#   nix develop .#win --command nice -n 19 port/rc/tests/run_ppu_soft_fma_test.sh     (adds the MinGW + Wine half)
# RC_SOFT_FMA_N = cases per path (default 1300000 = 100000 per input kind).
set -uo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; root="$(cd "$here/../../.." && pwd)"
main="$(cd "$(git -C "$here" rev-parse --path-format=absolute --git-common-dir 2>/dev/null)/.." 2>/dev/null && pwd || echo "$root")"
pt="${RC_P3R_TREE:-$root/work/ps3recomp-patched}"; [[ -f "$pt/runtime/ppu/ppu_vmx.h" ]] || pt="$main/work/ps3recomp-patched"
[[ -f "$pt/runtime/ppu/ppu_vmx.h" ]] || { echo "SKIP: no patched toolkit (tools/ps3recomp-patched.sh)"; exit 0; }
N="${RC_SOFT_FMA_N:-1300000}"
tmp="${TMPDIR:-/tmp}/softfma_$$"; mkdir -p "$tmp/runtime/ppu" "$tmp/tools"; trap 'rm -rf "$tmp"' EXIT
cp "$pt/runtime/ppu/ppu_vmx.h" "$tmp/runtime/ppu/"; cp "$pt/tools/ppu_lifter.py" "$tmp/tools/"
if [[ -f "$pt/runtime/ppu/ppu_soft_fma.h" ]]; then cp "$pt/runtime/ppu/ppu_soft_fma.h" "$tmp/runtime/ppu/"
else
  # a tree made before 7143: apply it to the copies (git apply, as tools/ps3recomp_patched.py does)
  (cd "$tmp" && git apply "$root/port/patches/7143-ppu-exact-soft-fma.patch") || { echo "FAIL: 7143 does not apply"; exit 1; }
fi
inc="$tmp/runtime/ppu"
fails=0; checks=0
ok()  { checks=$((checks+1)); }
bad() { checks=$((checks+1)); fails=$((fails+1)); echo "  FAIL: $*"; }

# the callers use the new entry points
[[ "$(grep -c 'double r = ppu_fma_exact(a, c, neg_b ? -b : b);' "$tmp/tools/ppu_lifter.py")" == 2 ]] && ok || bad "ppu_fmadd_core does not call ppu_fma_exact twice"
grep -q '^#include "ppu_soft_fma.h"' "$tmp/tools/ppu_lifter.py" && ok || bad "lifter preamble lacks #include \"ppu_soft_fma.h\""
grep -q 'return ppu_soft_fmaf(x, z, y);' "$inc/ppu_vmx.h" && ok || bad "vmx_fmaf does not call ppu_soft_fmaf"
grep -qE '^\s*double r = fma\(' "$tmp/tools/ppu_lifter.py" && bad "a direct fma() call is left in the lifter" || ok

CFLAGS_T=(-std=gnu11 -O2 -ffp-contract=off -mno-fma -Wall -Wextra -Wno-misleading-indentation -I"$inc")   # the last: upstream ppu_vmx.h style
compilers=()
if [[ -n "${RC_TEST_CC:-}" ]]; then compilers=("$RC_TEST_CC"); else
  for c in gcc clang; do command -v "$c" >/dev/null && compilers+=("$c"); done; fi
[[ ${#compilers[@]} -gt 0 ]] || echo "SKIP: no native C compiler on PATH (gcc, clang): the native half did not run"
first=""
for cc in "${compilers[@]}"; do
  for opt in "-O2 -msse4.1" "-O0"; do
    echo "== $cc $opt (native)"
    # shellcheck disable=SC2086
    if ! "$cc" "${CFLAGS_T[@]}" $opt -o "$tmp/t_$cc" "$here/test_ppu_soft_fma.c" -lm 2>"$tmp/w.txt"; then
      bad "$cc $opt build"; cat "$tmp/w.txt"; continue; fi
    [[ -s "$tmp/w.txt" ]] && { echo "  (warnings:)"; head -5 "$tmp/w.txt"; }
    n="$N"; [[ "$opt" == "-O0" ]] && n=$((N / 4))
    "$tmp/t_$cc" soft "$n" > "$tmp/out.txt"; rc=$?
    sed 's/^/  /' "$tmp/out.txt"
    [[ $rc -eq 0 ]] && grep -q '^PASS$' "$tmp/out.txt" && ok || bad "$cc $opt soft: exit $rc"
    [[ -z "$first" ]] && first="$tmp/t_$cc"
  done
  # the header in C++ (the lifted TUs are C++) and with -mfma (the hardware path still compiles)
  if command -v "${cc/gcc/g++}" >/dev/null && [[ "$cc" == gcc ]]; then
    printf '#include "ppu_soft_fma.h"\n#include "ppu_vmx.h"\ndouble f(double a,double c,double b){return ppu_fma_exact(a,c,b);}\n' > "$tmp/cxx.cpp"
    g++ -std=gnu++17 -O2 -Wall -Wextra -Wno-misleading-indentation -fsyntax-only -I"$inc" "$tmp/cxx.cpp" && ok || bad "g++ compile of the headers"
    g++ -std=gnu++17 -O2 -mfma -Wall -Wextra -Wno-misleading-indentation -fsyntax-only -I"$inc" "$tmp/cxx.cpp" && ok || bad "g++ -mfma compile of the headers"
  fi
done

# the reference itself vs Python Fractions
if [[ -n "$first" ]] && command -v python3 >/dev/null; then
  echo "== reference vs Python Fraction"
  "$first" dump 26000 > "$tmp/dump.txt"
  python3 -I "$here/check_soft_fma_ref.py" < "$tmp/dump.txt" > "$tmp/py.txt"; rc=$?
  sed 's/^/  /' "$tmp/py.txt"
  [[ $rc -eq 0 ]] && ok || bad "reference disagrees with Fraction arithmetic"
else
  echo "SKIP: reference cross-check (needs a native build and python3)"
fi

# MinGW exe under plain Wine
if command -v x86_64-w64-mingw32-gcc >/dev/null && command -v wine >/dev/null; then
  echo "== x86_64-w64-mingw32-gcc -O2 -msse4.1 (Wine)"
  if x86_64-w64-mingw32-gcc "${CFLAGS_T[@]}" -O2 -msse4.1 -static -o "$tmp/t.exe" "$here/test_ppu_soft_fma.c" 2>"$tmp/w.txt"; then
    ok
    export WINEPREFIX="$tmp/wpfx" WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=" DISPLAY=
    wine "$tmp/t.exe" soft "$N" > "$tmp/wout.txt" 2>"$tmp/werr.txt"; rc=$?
    tr -d '\r' < "$tmp/wout.txt" | sed 's/^/  /'
    [[ $rc -eq 0 ]] && tr -d '\r' < "$tmp/wout.txt" | grep -q '^PASS$' && ok || { bad "MinGW soft under Wine: exit $rc"; tail -3 "$tmp/werr.txt"; }
    echo "== MinGW library fma/fmaf vs the exact reference (report only)"
    wine "$tmp/t.exe" lib "$N" 2>/dev/null | tr -d '\r' | sed 's/^/  /'
  else bad "MinGW build"; cat "$tmp/w.txt"; fi
else
  echo "SKIP: MinGW + Wine half (needs x86_64-w64-mingw32-gcc from nix develop .#win and wine on PATH)"
fi

echo "$checks checks, $fails failed"
[[ $fails -eq 0 ]] && { echo "PASS"; exit 0; }
echo "FAIL"; exit 1
