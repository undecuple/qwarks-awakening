#!/usr/bin/env bash
# Run every self-contained host test of the port (no game data, no GPU, no Windows/Wine) and print one line per test
# (ok / FAIL / SKIP) and a total. Exit 1 when any test FAILs. The list is tools/host-tests.txt (one path per line,
# `#` comments; `.sh` runs with bash, `.py` with python3 -I); the export ships the list unfiltered (port/ is exported whole).
#
#   nix develop .#ci --command tools/run-host-tests.sh [-v] [LIST]       (after tools/ps3recomp-patched.sh)
#
# Needs work/ps3recomp-patched (a missing tree is a FAIL for every test that links it, never a silent pass).
# -v prints the output of failed tests. RC_HOST_TESTS_LOGDIR=DIR keeps every test's full output there.
# SKIP = the test printed SKIP and exited 0 with no PASS line (a test that cannot run here). With RC_HOST_TESTS_STRICT=1
# (CI) ANY line starting with SKIP (also indented / [SKIP] / after a [tag] prefix) is a FAIL, so a green CI run never means "tested nothing", except
# for tests named in a `#:allow-skip PATH reason` line of the list (a known partial skip, with its reason; the ok line
# then names the SKIP), and a test that exits 0 without a pass line (PASS_RE below) is a FAIL too. A partial SKIP
# (SKIP lines next to a PASS line) is shown on the ok line in every mode. tools/test_run_host_tests.py tests these rules.
# Each test is limited to RC_HOST_TESTS_TIMEOUT seconds (default 600). Run at low load: it compiles with gcc/clang.
#
# Left out on purpose (the ledger is at the end of tools/host-tests.txt): tests that need game data or lifted game code,
# or a tree the CI step does not build, or that are not pass/fail checks.
#
#   tools/run-host-tests.sh --add PATH "what it tests"   add a host test: appends PATH to the list, inserts its row in
#                                                        docs/code-map/build-and-test.md s.8 and rewrites the counts the
#                                                        docs quote (python3 tools/statuslog.py add-test; runs no test)
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
if [[ "${1:-}" == --add ]]; then
  [[ $# -eq 3 ]] || { echo 'usage: tools/run-host-tests.sh --add PATH "what it tests"' >&2; exit 2; }
  exec python3 -I tools/statuslog.py add-test "$2" "$3" --root "$ROOT"
fi
verbose=0; [[ "${1:-}" == -v ]] && { verbose=1; shift; }
LIST="${1:-tools/host-tests.txt}"
TMO="${RC_HOST_TESTS_TIMEOUT:-600}"
STRICT="${RC_HOST_TESTS_STRICT:-0}"
[[ -f "$LIST" ]] || { echo "no test list $LIST" >&2; exit 2; }
[[ -d work/ps3recomp-patched ]] || echo "warning: work/ps3recomp-patched is missing (tools/ps3recomp-patched.sh): tests that link it will FAIL" >&2
out="$(mktemp -d "${TMPDIR:-/tmp}/rc-host-tests.XXXXXX")"; trap 'rm -rf "$out"' EXIT
export TMPDIR="$out"   # every test's scratch files land here and go away with it

# What counts as a pass line in strict mode for a test without SKIP lines (case-insensitive, anywhere in a line):
# "PASS", "-> PASS", ": ok", "ok N checks", "all passed", "all checks pass", "selftest: OK".
PASS_RE='(^|[^a-z])pass([^a-z]|$)|(^|: |\] )ok([^a-z]|$)|all (checks )?pass(ed)?'

# Extra arguments per test (the list holds bare paths).
args_for() { case "$1" in
  port/rc/tests/fios_index_check.py) echo "--selftest" ;;   # the real mode needs a game-derived cache.idx
  esac; }

declare -A ALLOW_SKIP=()
while IFS= read -r l; do
  [[ "$l" =~ ^\#:allow-skip[[:space:]]+([^[:space:]]+)[[:space:]]+(.+)$ ]] && ALLOW_SKIP["${BASH_REMATCH[1]}"]="${BASH_REMATCH[2]}"
done < "$LIST"

ok=0; fail=0; skip=0; failed=()
while IFS= read -r t; do
  [[ -z "$t" || "$t" == \#* ]] && continue
  log="$out/$(echo "$t" | tr '/' '_').log"
  if [[ ! -f "$t" ]]; then printf 'FAIL  %s (listed but missing)\n' "$t"; fail=$((fail+1)); failed+=("$t"); continue; fi
  a=(); read -ra a <<<"$(args_for "$t")"
  case "$t" in
    *.sh) cmd=(bash "$t" "${a[@]}") ;;
    *.py) cmd=(python3 -I "$t" "${a[@]}") ;;
    *) printf 'FAIL  %s (unknown type)\n' "$t"; fail=$((fail+1)); failed+=("$t"); continue ;;
  esac
  t0=$SECONDS
  timeout "$TMO" "${cmd[@]}" </dev/null >"$log" 2>&1; rc=$?
  dt=$((SECONDS - t0))
  note=""; why=""
  if (( rc == 0 )); then
    # a SKIP line: "SKIP ...", "[SKIP] ...", indented, or after one "[tag] " prefix ("[test_gcm_r137] SKIP: ...", which the
    # old pattern missed, so that test was ok while it tested nothing; tools review 2026-12-07)
    skipl="$(grep -m1 -E '^[[:space:]]*(\[[^]]*\][[:space:]]+)?\[?SKIP' "$log" | sed 's/^[[:space:]]*//' | cut -c1-110)"
    if [[ -n "$skipl" ]]; then
      # the tests' own pass lines: "PASS", "[PASS] x", "[run_x_test] PASS", "test_x: PASS" (at line start only), "ok", "[ok]"
      if grep -qE '^(PASS|ok|\[ok\]|\[PASS\]|\[[A-Za-z0-9_]+\] PASS|[A-Za-z0-9_]+: PASS)' "$log"; then st=ok; note="; partial SKIP: $skipl"; else st=SKIP; fi
      # strict: any SKIP line fails, unless the test is on the explicit partial-skip allow-list
      if [[ "$STRICT" == 1 && -z "${ALLOW_SKIP[$t]:-}" ]]; then st=FAIL; why="strict: SKIP line: $skipl"; fi
      [[ "$STRICT" == 1 && -n "${ALLOW_SKIP[$t]:-}" ]] && note="; allowed partial SKIP: $skipl"
    else
      st=ok
      # strict: exit 0 is not enough, the test must also say it passed (audit 2026-11-25 L50)
      if [[ "$STRICT" == 1 ]] && ! grep -qiE "$PASS_RE" "$log"; then st=FAIL; why="strict: exit 0 but no pass line"; fi
    fi
  else st=FAIL; fi
  [[ "$st" == SKIP && "$STRICT" == 1 ]] && { st=FAIL; why="strict: SKIP line: $skipl"; }
  case "$st" in
    ok) ok=$((ok+1)); printf 'ok    %s (%ss%s)\n' "$t" "$dt" "$note" ;;
    SKIP) skip=$((skip+1)); printf 'SKIP  %s (%s)\n' "$t" "$skipl" ;;
    FAIL) fail=$((fail+1)); failed+=("$t")
          if (( rc == 0 )); then printf 'FAIL  %s (%s)\n' "$t" "$why"
          else printf 'FAIL  %s (exit %s, %ss)\n' "$t" "$rc" "$dt"; fi
          if (( verbose )); then tail -40 "$log" | sed 's/^/      | /'; fi ;;
  esac
  if [[ -n "${RC_HOST_TESTS_LOGDIR:-}" ]]; then mkdir -p "$RC_HOST_TESTS_LOGDIR"; cp "$log" "$RC_HOST_TESTS_LOGDIR/"; fi
done < "$LIST"
echo "total: $ok ok, $fail FAIL, $skip SKIP"
if (( fail )); then echo "failed: ${failed[*]}"; exit 1; fi
exit 0
