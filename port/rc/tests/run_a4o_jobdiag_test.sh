#!/usr/bin/env bash
# RC_JOBWAIT_TRACE (keyed by caller) and RC_IGJOB_PROF (per-job SPU time) of port/rc/a4o: the tables in a4o_jobdiag.h
# (test_a4o_jobdiag.cpp), then a syntax-only compile of a4o_ppu_overrides.cpp against stub lift headers, with the host
# g++ and, when x86_64-w64-mingw32-g++ is on PATH (nix develop .#win), with MinGW (windows.h is included there: a
# macro of the Windows headers that clashes with a new identifier fails this step; 2f58953 was such a case).
# The table test runs 8 threads on the shared RC_IGJOB_PROF table through the non-Windows lock, once plain and once
# under ThreadSanitizer when the host compiler can link it (a data race fails the run).
#   nix develop .#ci --command port/rc/tests/run_a4o_jobdiag_test.sh
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
a4o="$(cd "$here/../a4o" && pwd)"
plat="$(cd "$here/../../../third_party/ps3recomp/runtime/platform" && pwd)"   # win32_compat.h (non-Windows QPC)
tmp="${TMPDIR:-/tmp}/a4ojd_$$"; mkdir -p "$tmp/stub"; trap 'rm -rf "$tmp"' EXIT
cxx="${RC_HOST_CXX:-g++}"   # not $CXX: nix develop .#win sets it to the MinGW compiler
host=0; command -v "$cxx" >/dev/null && host=1
if [[ $host == 1 ]]; then
  "$cxx" -std=gnu++17 -O1 -Wall -Wextra -Werror -pthread -I"$a4o" -o "$tmp/t" "$here/test_a4o_jobdiag.cpp"
  "$tmp/t"
  if "$cxx" -std=gnu++17 -O1 -g -fsanitize=thread -pthread -I"$a4o" -o "$tmp/t_tsan" "$here/test_a4o_jobdiag.cpp" \
       2>"$tmp/tsan_build.txt"; then
    TSAN_OPTIONS="halt_on_error=1 exitcode=66" "$tmp/t_tsan" >/dev/null
    echo "ThreadSanitizer run of the table test: ok"
  else
    echo "(ThreadSanitizer run skipped: $cxx cannot build with -fsanitize=thread here)"
  fi
fi
cat > "$tmp/stub/ppu_recomp.h" <<'EOF'
#include <stdint.h>
struct ppu_context { uint64_t gpr[32]; uint64_t lr; };
EOF
cat > "$tmp/stub/ppu_overrides.h" <<'EOF'
#define PPU_OVERRIDE_007733F0 1
void func_007733F0__lifted(ppu_context* ctx);
void func_007733F0(ppu_context* ctx);
EOF
if [[ $host == 1 ]]; then
  "$cxx" -std=gnu++17 -fsyntax-only -Wall -Werror -I"$tmp/stub" -I"$a4o" -I"$plat" "$a4o/a4o_ppu_overrides.cpp"
  echo "host syntax check of a4o_ppu_overrides.cpp: ok"
fi
if command -v x86_64-w64-mingw32-g++ >/dev/null; then
  x86_64-w64-mingw32-g++ -std=gnu++17 -fsyntax-only -Wall -Werror -I"$tmp/stub" -I"$a4o" "$a4o/a4o_ppu_overrides.cpp"
  echo "MinGW syntax check of a4o_ppu_overrides.cpp (windows.h): ok"
else
  echo "(MinGW syntax check skipped: x86_64-w64-mingw32-g++ not on PATH; nix develop .#win runs it)"
fi
[[ $host == 1 ]] || { echo "FAIL run_a4o_jobdiag_test: no host $cxx (run it in nix develop .#ci)"; exit 1; }
echo "PASS run_a4o_jobdiag_test"
