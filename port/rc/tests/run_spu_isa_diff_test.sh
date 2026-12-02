#!/usr/bin/env bash
# Do the SPU helpers compute the same bits with and without the SPU ISA flags of port/rc/CMakeLists.txt?
# Builds test_spu_isa_diff.c (call table from gen_spu_isa_diff.py, every public helper of runtime/spu/spu_helpers.h,
# plus the file's own edge rows) four ways and compares the raw results lane by lane:
#   base   = -O2                                    (the lifted SPU sources before RC_SPU_SSE41, plain x86-64)
#   sse41  = -O2 -msse4.1 -ffp-contract=off         (the RC_SPU_SSE41 flag set without the 7127 guard)
#   fma    = sse41 + -mfma                          (RC_SPU_FMA, off by default)
#   sse41b = sse41 + -DSPU_FMA_BASE                 (R&C patch 7127: what RC_SPU_SSE41_IMAGES images build with)
# under each runtime fma mode g_kz3_spu_slowcg (0 = default with the patch-1040 flush to zero, 1 = old per-lane path,
# 2 = fast path without the flush) and each MXCSR state (0x1F80 host default, 0x9FC0 FTZ|DAZ, 0xFFC0 the SPU
# single-precision mode of RC patch 7107). Checks (any failure = FAIL):
#   1. sse41b == base for EVERY helper and edge row, spu_fma/fms/fnms included, every lane, mode and MXCSR state
#      (the 7127 guard: an RC_SPU_SSE41_IMAGES image computes the bits of the plain build);
#   2. sse41 == base, every helper except spu_fma/fms/fnms, in all modes and MXCSR states (R&C 2026-11-23: without the
#      guard the fma family differs in every mode, beyond patch 1040's flush in mode 0); the fma family's differing
#      lanes are counted and must be > 0 (the inputs reach the difference the guard removes: check 1 is not vacuous);
#   3. fma == sse41, every helper, in all modes and MXCSR states;
#   4. the byte permutes (shufb, shufb1, hoisted shufb1, rotqby/rotqbyi/shlqby/shlqbyi/rotqmby/rotqmbyi and the *bi
#      forms) and the fma family are among the compared rows, generated and edge (a generator change cannot drop them).
# Edge rows (test_spu_isa_diff.c): fma/fms/fnms over the whole 28^3 cube of special values (signed zeros, subnormals,
# FLT_MIN, FLT_MAX, exponent 255, NaN patterns, under/overflowing products); shufb forms with every control byte in
# every position; the quadword byte rotates/shifts with every count -64..95.
# Double-precision helpers (spu_df*): a NaN result counts as one canonical NaN (its payload follows the host operand
# order; ASSUMPTION, as the KZ2 port's test: the SPU code cannot observe it beyond "is NaN").
# Same idea as the Killzone 2 port's tools/runtime/test_spu_isa_diff.sh, written here for R&C.
# RC_P3R_TREE = the patched tree (default work/ps3recomp-patched of this checkout, else of the main checkout); CC (gcc).
#   nix develop .#ci --command port/rc/tests/run_spu_isa_diff_test.sh
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/../../.." && pwd)"
main="$(cd "$(git -C "$here" rev-parse --path-format=absolute --git-common-dir)/.." && pwd)"
tree="${RC_P3R_TREE:-}"
if [[ -z "$tree" ]]; then
  for t in "$repo/work/ps3recomp-patched" "$main/work/ps3recomp-patched"; do
    [[ -f "$t/runtime/spu/spu_helpers.h" ]] && { tree="$t"; break; }
  done
fi
[[ -n "$tree" && -f "$tree/runtime/spu/spu_helpers.h" ]] || { echo "SKIP run_spu_isa_diff_test: no patched tree"; exit 0; }
cc="${CC:-gcc}"
tmp="${TMPDIR:-/tmp}/spuisa_$$"; mkdir -p "$tmp"; trap 'rm -rf "$tmp"' EXIT
python3 -I "$here/gen_spu_isa_diff.py" "$tree/runtime/spu/spu_helpers.h" > "$tmp/spu_isa_diff.inc"
CF=(-std=gnu17 -O2 -w -fno-strict-aliasing -I"$tmp" -I"$tree/runtime/spu" -I"$tree/include" -I"$tree/runtime")
declare -A FL=([base]="" [sse41]="-msse4.1 -ffp-contract=off" [fma]="-msse4.1 -ffp-contract=off -mfma"
              [sse41b]="-msse4.1 -ffp-contract=off -DSPU_FMA_BASE")
# A helper defined under one ISA only (an #if __SSE4_1__ branch without a twin) cannot be compared: drop it, say so.
for v in base fma; do
  # shellcheck disable=SC2086
  miss=$("$cc" "${CF[@]}" ${FL[$v]} -fsyntax-only -Werror=implicit-function-declaration "$here/test_spu_isa_diff.c" 2>&1 \
         | grep -o "implicit declaration of function .spu_[a-z0-9_]*" | grep -o "spu_[a-z0-9_]*" | sort -u || true)
  for m in $miss; do
    grep -v -E "(call_$m\(|\"$m\")" "$tmp/spu_isa_diff.inc" > "$tmp/x.inc"; mv "$tmp/x.inc" "$tmp/spu_isa_diff.inc"
    echo "(only under one ISA, not compared: $m)"
  done
done
for v in base sse41 fma sse41b; do
  # shellcheck disable=SC2086
  "$cc" "${CF[@]}" ${FL[$v]} -o "$tmp/t_$v" "$here/test_spu_isa_diff.c" -lm
  for cgm in 0 1 2; do for mx in 1F80 9FC0 FFC0; do
    "$tmp/t_$v" "$cgm" "$tmp/$v.$cgm.$mx.names" "$tmp/$v.$cgm.$mx.bin" "$mx"
  done; done
done
python3 -I - "$tmp" <<'PYEOF'
import struct, sys
d = sys.argv[1]
MX = ('1F80', '9FC0', 'FFC0')
def load(v, cgm, mx):
    names = open(f"{d}/{v}.{cgm}.{mx}.names").read().split('\n')
    n = int(names[0]); rows = [l.split() for l in names[1:] if l]
    data = open(f"{d}/{v}.{cgm}.{mx}.bin", 'rb').read()
    out = {}
    for i, (name, dbl) in enumerate(rows):
        w = struct.unpack_from('<%dI' % (n * 4), data, i * n * 16)
        if dbl == '1':   # dword k = words 2k (high), 2k+1 (low): canonical NaN
            w = list(w)
            for j in range(0, len(w), 2):
                if (w[j] >> 20) & 0x7FF == 0x7FF and ((w[j] & 0xFFFFF) or w[j + 1]):
                    w[j], w[j + 1] = 0x7FF80000, 0
        out[name] = w
    return out
def diff(a, b):   # {name: (ftz lanes, other lanes)}; ftz = a subnormal, b its signed zero
    res = {}
    if a.keys() != b.keys():
        return {'(row sets differ)': (0, len(set(a) ^ set(b)))}
    for name in a:
        f = o = 0
        for x, y in zip(a[name], b[name]):
            if x == y: continue
            if (x & 0x7F800000) == 0 and (x & 0x7FFFFF) and y == (x & 0x80000000): f += 1
            else: o += 1
        if f or o: res[name] = (f, o)
    return res
R = {(v, c, m): load(v, c, m) for v in ('base', 'sse41', 'fma', 'sse41b') for c in (0, 1, 2) for m in MX}
b0 = R[('base', 0, '1F80')]
nh = len([k for k in b0 if not k.startswith('edge_')]); ne = len(b0) - nh; nl = len(next(iter(b0.values())))
fail = []
FMA = ('spu_fma', 'spu_fms', 'spu_fnms', 'edge_spu_fma', 'edge_spu_fms', 'edge_spu_fnms')
PERM = ('spu_shufb', 'spu_shufb1', 'spu_rotqby', 'spu_rotqbyi', 'spu_shlqby', 'spu_shlqbyi', 'spu_rotqmby',
        'spu_rotqmbyi', 'spu_rotqbybi', 'spu_shlqbybi', 'spu_rotqmbybi')
need = set(FMA) | set(PERM) | {'edge_' + p for p in PERM} | {'edge_spu_shufb1_h'}
miss = sorted(need - set(b0))
if miss: fail.append(f"rows missing (not compared): {miss}")
teeth = {}
for c in (0, 1, 2):
    for m in MX:
        dd = diff(R[('base', c, m)], R[('sse41b', c, m)])
        if dd: fail.append(f"mode {c} mxcsr {m} sse41b != base (7127 guard): {dd}")
        dd = diff(R[('base', c, m)], R[('sse41', c, m)])
        bad = {k: v for k, v in dd.items() if k not in FMA}
        if bad: fail.append(f"mode {c} mxcsr {m} sse41 != base: {bad}")
        for k, v in dd.items():
            if k in FMA: teeth[f"{k} m{c} {m}"] = v[0] + v[1]
        dd = diff(R[('sse41', c, m)], R[('fma', c, m)])
        if dd: fail.append(f"mode {c} mxcsr {m} fma != sse41: {dd}")
if not teeth:
    fail.append("sse41 (no guard) == base in the fma family on every input: the inputs no longer reach the difference "
                "SPU_FMA_BASE removes, so check 1 proves nothing")
print(f"{nh} helpers + {ne} edge rows x {nl} lanes x 3 modes x 3 MXCSR states x 4 flag sets")
if fail:
    for f in fail: print("FAIL", f)
    sys.exit(1)
top = dict(sorted(teeth.items(), key=lambda kv: -kv[1])[:4])
print(f"INFO without the guard (sse41) the fma family differs from base in {sum(teeth.values())} lanes over "
      f"{len(teeth)} row/mode/MXCSR cells (largest: {top})")
print(f"INFO compared byte permutes (generated + edge rows): {', '.join(PERM)}, edge_spu_shufb1_h")
print("PASS run_spu_isa_diff_test: sse41b (-msse4.1 -DSPU_FMA_BASE) == base bit for bit for every helper and edge row, "
      "fma family included, in all modes and MXCSR states; sse41 == base except the fma family; fma == sse41")
PYEOF
