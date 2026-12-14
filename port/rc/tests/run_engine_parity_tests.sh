#!/usr/bin/env bash
# Host tests of R&C's Vulkan draw-engine parity patches (8052 upward, docs/in-progress/vulkan-families.md): builds and
# runs every port/rc/tests/test_engp_*.c against the patched tree's libs/video headers. A test whose header has
# "engp-sources: a.c b.c" lines is linked with those libs/video sources too (the engine itself, no backend).
# CPU only, no GPU, no game data.
# Usage: port/rc/tests/run_engine_parity_tests.sh [patched tree] [name...]   (name = test_engp_<name>.c; default all)
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
PT=${1:-"$here/../../../work/ps3recomp-patched"}
shift || true
tmp=$(mktemp -d "${TMPDIR:-/tmp}/rc-engp.XXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
if (( $# )); then srcs=(); for n in "$@"; do srcs+=("$here/test_engp_$n.c"); done
else srcs=("$here"/test_engp_*.c); fi
fails=0
for src in "${srcs[@]}"; do
    name=$(basename "$src" .c)
    extra=()
    while read -r f; do [[ -n "$f" ]] && extra+=("$PT/libs/video/$f"); done < <(
        sed -n 's/^.*engp-sources: *//p' "$src" | tr ' ' '\n' | grep -E '^[A-Za-z0-9_]+\.c$' || true)
    if (( ${#extra[@]} )); then
        # the engine's own sources: its warnings are upstream's, so only the test itself builds with -Werror
        ok=1
        "${CC:-cc}" -std=gnu17 -O1 -Wall -Wextra -Werror -I"$PT/libs/video" -I"$PT/include" -c "$src" -o "$tmp/$name.o" || ok=0
        objs=("$tmp/$name.o")
        for e in "${extra[@]}"; do
            o="$tmp/$name-$(basename "$e" .c).o"
            "${CC:-cc}" -std=gnu17 -O1 -w -I"$PT/libs/video" -I"$PT/include" -c "$e" -o "$o" || ok=0
            objs+=("$o")
        done
        (( ok )) && "${CC:-cc}" "${objs[@]}" -lm -lpthread -o "$tmp/$name" || ok=0
        if (( !ok )); then echo "FAIL: $name does not build"; fails=$((fails + 1)); continue; fi
    elif ! "${CC:-cc}" -std=c11 -O1 -Wall -Wextra -Werror -I"$PT/libs/video" -I"$PT/include" "$src" -lm -o "$tmp/$name"; then
        echo "FAIL: $name does not build"; fails=$((fails + 1)); continue
    fi
    if "$tmp/$name"; then :; else echo "FAIL: $name"; fails=$((fails + 1)); fi
done
(( fails == 0 )) && echo "engine parity tests: ${#srcs[@]} passed" || { echo "engine parity tests: $fails of ${#srcs[@]} failed"; exit 1; }
