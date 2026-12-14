#!/usr/bin/env bash
# Builds and runs test_vg_span_gen.c (R&C patch 7147: rsx_vg_span_gen.h, the write-generation check of
# rsx_vg_span_reuse.h) against the patched tree (RC_P3R_TREE, default work/ps3recomp-patched of the main checkout), with
# gcc and clang when present (CC overrides: that one only); -Wall -Wextra -Werror, a writer thread against the walker.
# Then four mutants of copies of the headers, each of which must FAIL:
#   page-under  rsx_vgg_clean skips the last page of the range (off by one page)
#   page-over   rsx_vgg_clean's last page from off + size instead of off + size - 1 (off by one page the other way)
#   seq-after   rsx_vgs_write_g reads E after the copy instead of before it
#   entry-gen   rsx_vgs_match checks the whole entry's pages instead of the contained range's
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
main="$(cd "$(git -C "$here" rev-parse --path-format=absolute --git-common-dir)/.." && pwd)"
tree="${RC_P3R_TREE:-$main/work/ps3recomp-patched}"
vid="$tree/libs/video"
[ -f "$vid/rsx_vg_span_gen.h" ] || { echo "FAIL: $vid/rsx_vg_span_gen.h missing (patch 7147 not applied?)"; exit 1; }
tmp="${TMPDIR:-/tmp}/vgspangen_$$"; mkdir -p "$tmp"; trap 'rm -rf "$tmp"' EXIT
if [ -n "${CC:-}" ]; then ccs="$CC"; else ccs=""; for c in gcc clang; do command -v "$c" >/dev/null && ccs="$ccs $c"; done; fi
[ -n "$ccs" ] || { echo "FAIL: no C compiler"; exit 1; }
build() {   # build OUT [INCLUDE-FIRST]
    local out="$1" first="${2:-}" inc=()
    [ -n "$first" ] && inc+=("-I$first")
    inc+=("-I$vid" "-I$tree/include" "-I$tree")
    "$cc" -std=gnu11 -O2 -Wall -Wextra -Werror -pthread "${inc[@]}" -o "$out" "$here/test_vg_span_gen.c"
}
for cc in $ccs; do
    build "$tmp/test_$cc"
    echo "== $cc"; "$tmp/test_$cc"
done
cc="${ccs%% *}"; [ -n "$cc" ] || cc="${ccs# }"; cc="${cc%% *}"
[ -n "$cc" ] || cc=gcc
mutate() {   # mutate NAME FILE PYTHON-REPLACE-OLD PYTHON-REPLACE-NEW
    local name="$1" file="$2" old="$3" new="$4" d="$tmp/m_$1"
    mkdir -p "$d"; cp "$vid/rsx_vg_span_gen.h" "$vid/rsx_vg_span_reuse.h" "$d/"
    python3 -I - "$d/$file" "$old" "$new" <<'EOF'
import sys
p, old, new = sys.argv[1:4]
s = open(p).read()
if s.count(old) != 1: sys.exit(f"mutant anchor not found once in {p}: {old!r}")
open(p, "w").write(s.replace(old, new))
EOF
    build "$d/test" "$d"
    local out rc=0
    out="$("$d/test" 2>&1)" || rc=$?
    if [ "$rc" -eq 0 ]; then echo "FAIL: mutant $name survived"; echo "$out" | tail -3; exit 1; fi
    echo "mutant $name: caught ($(printf '%s\n' "$out" | grep -m1 FAIL))"
}
mutate page-under rsx_vg_span_gen.h \
    "for (uint32_t p = off >> RSX_VGG_PAGE_SHIFT; p <= p1; p++)" \
    "for (uint32_t p = off >> RSX_VGG_PAGE_SHIFT; p < p1; p++)"
mutate page-over rsx_vg_span_gen.h \
    "const uint32_t p1 = (uint32_t)(((uint64_t)off + size - 1u) >> RSX_VGG_PAGE_SHIFT);" \
    "const uint32_t p1 = (uint32_t)(((uint64_t)off + size) >> RSX_VGG_PAGE_SHIFT);"
mutate seq-after rsx_vg_span_reuse.h \
    "    L->seq = gen ? rsx_vgg_begin(gen) : 0u;   /* E: before the first byte is copied */
    rsx_vgs_write(d, L, ring, tab, fresh_off);
    RSX_VGS_AFTER_COPY();" \
    "    rsx_vgs_write(d, L, ring, tab, fresh_off);
    RSX_VGS_AFTER_COPY();
    L->seq = gen ? rsx_vgg_begin(gen) : 0u;"
mutate entry-gen rsx_vg_span_reuse.h \
    "rsx_vgg_clean(x->gen, en->loc, en->roff + (u32)(s - en->src), bytes, en->seq)" \
    "rsx_vgg_clean(x->gen, en->loc, en->roff, en->bytes, en->seq)"
echo "PASS: test_vg_span_gen ($ccs) and 4 mutants caught"
