#!/usr/bin/env bash
# Host test of relocatable ig plugin blobs (A4O igFXVis's plugins, the RE notes s.44; R&C patches 7152/7153):
# test_igjob_plugin.py checks data/titles/a4o_igjobs.json's "plugins", lifts a synthetic kernel + igFXVis-like job +
# position-independent plugins with tools/spu/lift_igjobs.py (--reloc, verified reloc registration), links them with the
# patched SPU runtime and runs an image -1 policy context: a plugin GET into a buffer runs lifted, another blob GET into
# the same buffer replaces it, a new placement runs lifted with its delta, a data-tail GET keeps it, a changed byte runs
# it interpreted, SPU_RELOC_OFF=1 is off, 9 resident spans fit (12 slots; a 4-slot build is the control). No game data.
# RC_P3R_TREE = a tree made by tools/ps3recomp-patched.sh (default work/ps3recomp-patched of this checkout). cc (CC).
# Exit 0 = PASS.
#   nix develop .#ci --command tools/sandbox.sh -- port/rc/tests/run_igjob_plugin_test.sh
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/../../.." && pwd)"
tree="${RC_P3R_TREE:-$repo/work/ps3recomp-patched}"
[[ -f "$tree/runtime/spu/spu_interp.c" ]] || { echo "SKIP: no runtime tree at $tree"; exit 0; }
grep -q "R&C patch 7039" "$tree/runtime/spu/spu_interp.c" || { echo "SKIP: $tree has no patch 7039"; exit 0; }
grep -q "spu_overlay_register_verified_region_reloc" "$tree/runtime/spu/spu_overlay_residency.h" ||
    { echo "FAIL: $tree has no patch 7152 (spu_overlay_register_verified_region_reloc)"; exit 1; }
python3 -I "$here/test_igjob_plugin.py" "$tree"
echo "PASS run_igjob_plugin_test"
