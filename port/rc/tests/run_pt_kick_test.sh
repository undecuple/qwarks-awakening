#!/usr/bin/env bash
# Host test for R&C patch 7149 (a PSO miss wakes the template scout). Usage: port/rc/tests/run_pt_kick_test.sh [patched tree]
# 1. the model cases (test_pt_kick.c) against the shipped rsx_pt_kick.h must pass;
# 2. each mutant of a COPY of the header (the switch ignored, the 'all queued' stop dropped, no floor, a pass that does
#    not consume the kick, another timer) must fail the same cases (the test catches each);
# 3. rsx_live_draw.c must wire it: the include, the miss path's kick, the scout's consume and wait, the default-off switch,
#    and no leftover copy of the old timer loop in the scout.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
PT=${1:-"$here/../../../work/ps3recomp-patched"}
hdr="$PT/libs/video/rsx_pt_kick.h"
[[ -f "$hdr" ]] || { echo "FAIL: $hdr missing (tools/ps3recomp-patched.sh)" >&2; exit 1; }
tmp=$(mktemp -d "${TMPDIR:-/tmp}/test_pt_kick.XXXXXX"); trap 'rm -rf "$tmp"' EXIT
CC=(cc -std=c11 -O1 -Wall -Wextra -Werror)
"${CC[@]}" -I"$PT/libs/video" "$here/test_pt_kick.c" -o "$tmp/t"
"$tmp/t"

mutant() {  # NAME SED-EXPR: the copy must change and the cases must fail
  local name="$1" expr="$2" d="$tmp/m_$1"
  mkdir -p "$d"; sed -e "$expr" "$hdr" > "$d/rsx_pt_kick.h"
  if cmp -s "$hdr" "$d/rsx_pt_kick.h"; then echo "FAIL: mutant $name did not change the header (stale sed)" >&2; exit 1; fi
  cc -std=c11 -O1 -w -I"$d" "$here/test_pt_kick.c" -o "$d/t"   # warnings off: a mutant may leave a parameter unused
  if "$d/t" >/dev/null 2>&1; then echo "FAIL: mutant $name passes the cases (the test would not catch it)" >&2; exit 1; fi
  echo "mutant $name: caught"
}
mutant switch_ignored 's/if (!on || !scout_live/if (!scout_live/'
mutant all_queued_kicks 's/ || queued >= n_in) return 0;/) return 0;/'
mutant no_floor 's/if (w >= floor_ms \&\& __atomic_load_n/if (__atomic_load_n/'
mutant no_consume 's/__atomic_store_n(&k->pending, 0L, __ATOMIC_RELEASE);/(void)k;/'
mutant timer_changed 's/else if (passes > 40) wait_ms = 5000;/else if (passes > 40) wait_ms = 1500;/'

ld="$PT/libs/video/rsx_live_draw.c"
need() { grep -qF -- "$1" "$ld" || { echo "FAIL: rsx_live_draw.c lacks: $1" >&2; exit 1; }; }
need '#include "rsx_pt_kick.h"'
need 'if (g_pt.in_on) (void)rsx_pt_kick_miss(&g_pt.kick, ld_pt_kick_on(), (int)g_pt.scout_live, (u32)g_pt.queued_all, g_pt.n_in);'
need 'rsx_pt_kick_consume(&g_pt.kick);'
need 'kicked = rsx_pt_scout_wait(&g_pt.kick, &g_pt.stop, wait_ms, rsx_pt_scout_floor_ms(us, 50u), 50u, ld_pt_sleep_ms)'
need 'const unsigned wait_ms = rsx_pt_scout_backoff_ms(g_pt.passes, us);'
need 'InterlockedExchange(&g_pt.queued_all, (LONG)queued);'
need 'const char* e = getenv("LD_PSO_TEMPLATE_KICK"); on = (e && atoi(e) != 0) ? 1 : 0;'
# the kick sits in the demand await (a real miss), not in the lookahead's submit path
awk '/^static void\* ld_apso_await_demand\(u32 idx\)/{f=1} f&&/rsx_pt_kick_miss/{hit=1} f&&/^}/{exit} END{exit !hit}' "$ld" \
  || { echo "FAIL: the kick is not in ld_apso_await_demand" >&2; exit 1; }
if grep -qF 'for (unsigned w = 0; w < wait_ms && !g_pt.stop; w += 50) Sleep(50);' "$ld"; then
  echo "FAIL: the scout still has the old timer loop" >&2; exit 1; fi
echo "rsx_live_draw.c wiring: ok"
echo "PASS"
