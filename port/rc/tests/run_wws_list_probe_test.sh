#!/usr/bin/env bash
# Host test for R&C patch 7148 (RC_WWS_PROBE: the WWS job-list probe). Usage: port/rc/tests/run_wws_list_probe_test.sh
# [patched tree]. test_wws_list_probe.c (linked with runtime/diag/wws_list_probe.c) runs twice: RC_WWS_PROBE unset
# (pure checks, and the sampler prints nothing) and RC_WWS_PROBE=0.3,1 (the real sampler thread reports held=100%).
# Static checks on the glue in libs/spurs/cellSpurs.c. Mutants of the header (busy counted from record[1], the wait
# minimum over record[0..7], the type read from bytes 0..1, wait ranked above held, the queue scan past the list end,
# list t ignored, AllocateJob's type rule ignored (any nonzero type a job), control entries counted as queued, the
# dependency counter read at EA + 14, the queue scan past a list switch) and of the sampler (on by default) must fail.
# Negative control: red on a tree without 7148.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
PT=${1:-"$here/../../../work/ps3recomp-patched"}
hdr="$PT/runtime/diag/wws_list_probe.h"
src="$PT/runtime/diag/wws_list_probe.c"
sp="$PT/libs/spurs/cellSpurs.c"
[ -f "$hdr" ] && [ -f "$src" ] || { echo "FAIL wws_list_probe.{h,c} missing (patch 7148 not applied): $hdr"; exit 1; }
tmp=$(mktemp -d "${TMPDIR:-/tmp}/wwsprobe.XXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
build() {   # out, include dir for the header, sampler source
    "${CC:-cc}" -std=gnu17 -O1 -Wall -Wextra -Werror -I"$2" -c "$here/test_wws_list_probe.c" -o "$1.o" &&
    "${CC:-cc}" -std=gnu17 -O1 -Wall -Wextra -Werror -I"$2" -c "$3" -o "$1-s.o" &&
    "${CC:-cc}" "$1.o" "$1-s.o" -lpthread -o "$1"
}
run2() {   # binary: both modes must pass
    env -u RC_WWS_PROBE TMPDIR="$tmp" "$1" off && RC_WWS_PROBE=0.3,1 TMPDIR="$tmp" "$1" on
}
cp "$src" "$tmp/wws_list_probe.c"; cp "$hdr" "$tmp/wws_list_probe.h"
build "$tmp/t" "$tmp" "$tmp/wws_list_probe.c"
run2 "$tmp/t" || { echo "FAIL test_wws_list_probe"; exit 1; }
fail() { echo "FAIL $*"; exit 1; }
# glue: every Wws_Job workload is registered after a successful add, with the header EA (data) and the wid read back
grep -qF '#include "../../runtime/diag/wws_list_probe.h"' "$sp" || fail "cellSpurs.c does not include the probe header"
wa=$(sed -n '/^s32 cellSpursAddWorkloadWithAttribute(/,/^}/p' "$sp")
grep -qF 'if (rc == CELL_OK && nmcls && !strcmp((const char*)(vm_base + nmcls), "Wws_Job"))' <<<"$wa" ||
    fail "AddWorkloadWithAttribute does not gate the registration on CELL_OK and the Wws_Job name class"
grep -qF 'wws_probe_register((u32)(uintptr_t)spurs, vm_read32((u32)(uintptr_t)wid), (u32)data,' <<<"$wa" ||
    fail "the registration does not pass spurs, the guest wid and the data EA"
grep -qF 'return rc;' <<<"$wa" || fail "AddWorkloadWithAttribute does not return the add's result"
grep -qF 'getenv("RC_WWS_PROBE")' "$src" || fail "no RC_WWS_PROBE switch"
echo "static: cellSpurs.c registers Wws_Job workloads after CELL_OK, RC_WWS_PROBE switch ok"
mutant() {   # name, file (h|c), sed expression
    local d="$tmp/m/$1"; mkdir -p "$d"; cp "$tmp/wws_list_probe.h" "$tmp/wws_list_probe.c" "$d/"
    local f="$d/wws_list_probe.$2"
    sed -i -e "$3" "$f"
    if cmp -s "$f" "$tmp/wws_list_probe.$2"; then echo "FAIL mutant $1 did not change the source"; exit 1; fi
    if build "$d/t" "$d" "$d/wws_list_probe.c" 2>/dev/null && run2 "$d/t" >/dev/null 2>&1; then
        echo "FAIL mutant $1 passed"; exit 1
    fi
    echo "mutant $1: caught"
}
mutant busy-from-cursor h 's/for (unsigned k = 2; k < 8; k++) n += /for (unsigned k = 1; k < 8; k++) n += /'
mutant min-with-record0 h 's/unsigned m = wws_be16(rec + 2);/unsigned m = wws_be16(rec);/'
mutant type-bytes-0-1 h 's/const unsigned type = wws_be16(ent + 2);/const unsigned type = wws_be16(ent);/'
mutant wait-over-held h 's/if (busy) return WWS_HELD;/if (busy \&\& kind != WWS_E_JOB) return WWS_HELD;/'
mutant scan-past-end h 's/for (unsigned e = cursor; e <= last \&\& scanned < max; e++, scanned++) {/for (unsigned e = cursor; scanned < max; e++, scanned++) {/'
mutant type-rule-ignored h 's/if (type == 1) return WWS_E_JOB;/if (type) return WWS_E_JOB;/'
mutant queued-counts-control h 's/if (k == WWS_E_JOB) n++;/if (k != WWS_E_EMPTY) n++;/'
mutant dep-at-ea-plus-14 h 's/return wws_be16(mem + ea) ? WWS_E_BLOCKED : WWS_E_PASS;/return wws_be16(mem + ea + 14) ? WWS_E_BLOCKED : WWS_E_PASS;/'
mutant scan-past-switch h 's/else if (k != WWS_E_CTL \&\& k != WWS_E_PASS) break;/else if (k == WWS_E_EMPTY || k == WWS_E_BLOCKED) break;/'
mutant list-t-ignored h 's/const unsigned t = wws_be32(H + 8) \& 3u;/const unsigned t = 3u;/'
mutant on-by-default c 's/s_on = secs > 0.0;/s_on = 1;/'
echo "run_wws_list_probe_test: PASS"
