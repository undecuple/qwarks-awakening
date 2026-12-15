#!/usr/bin/env bash
# Host test of tools/spu/lift_igjobs.py's code-only job spans and fixed-LS overlays (the RE notes s.43, 2026-12-10):
# test_igjob_span.py checks the igCollBroad entries and A4O's igCollNarrow overlays in data/titles/*_igjobs.json, lifts a
# synthetic kernel + job with a data tail + overlay at two LS addresses, links them with the patched SPU runtime and runs
# an image -1 policy context (GETs into the job's tail and code, a bad overlay, the real A4O span against a GETL to
# 0x73C0). No game data. RC_P3R_TREE = a tree made by tools/ps3recomp-patched.sh (default work/ps3recomp-patched of this
# checkout). cc (CC). Exit 0 = PASS.
#   nix develop --command tools/sandbox.sh -- port/rc/tests/run_igjob_span_test.sh
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/../../.." && pwd)"
tree="${RC_P3R_TREE:-$repo/work/ps3recomp-patched}"
[[ -f "$tree/runtime/spu/spu_interp.c" ]] || { echo "SKIP: no runtime tree at $tree"; exit 0; }
grep -q "R&C patch 7039" "$tree/runtime/spu/spu_interp.c" || { echo "SKIP: $tree has no patch 7039"; exit 0; }
python3 -I "$here/test_igjob_span.py" "$tree"
echo "PASS run_igjob_span_test"
