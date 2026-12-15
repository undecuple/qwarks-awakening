#!/usr/bin/env bash
# Builds and runs test_vg_span_diag.c (R&C patch 7146, rsx_vg_span_diag.h: the tracked-write ring, its scan, the byte
# compare and the mismatch verdict) against the patched tree (RC_P3R_TREE, default work/ps3recomp-patched of the main
# checkout). gcc and clang when present (CC overrides: that one only); -Wall -Wextra -Werror, 4 writer threads + a scanner.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
main="$(cd "$(git -C "$here" rev-parse --path-format=absolute --git-common-dir)/.." && pwd)"
tree="${RC_P3R_TREE:-$main/work/ps3recomp-patched}"
hdr="$tree/libs/video/rsx_vg_span_diag.h"
[ -f "$hdr" ] || { echo "FAIL: $hdr missing (patch 7146 not applied?)"; exit 1; }
tmp="${TMPDIR:-/tmp}/vgspandiag_$$"; mkdir -p "$tmp"; trap 'rm -rf "$tmp"' EXIT
if [ -n "${CC:-}" ]; then ccs="$CC"; else ccs=""; for c in gcc clang; do command -v "$c" >/dev/null && ccs="$ccs $c"; done; fi
[ -n "$ccs" ] || { echo "FAIL: no C compiler"; exit 1; }
for cc in $ccs; do
    "$cc" -std=gnu11 -O2 -Wall -Wextra -Werror -pthread -I"$tree/libs/video" -o "$tmp/test_$cc" "$here/test_vg_span_diag.c"
    echo "== $cc"; "$tmp/test_$cc"
done
