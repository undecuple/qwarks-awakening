#!/usr/bin/env bash
# Builds and runs test_rc_program_check.c (the startup game program check and the VFS root from the program's path,
# port/rc/rc_program_check.h) on synthetic files, as C and as C++ (main.cpp includes it), then ASan/UBSan; and the MinGW
# compile of the same test as C++ (the Windows game exe's compiler). Each half SKIPs without its compiler: .#ci has no
# x86_64-w64-mingw32-g++, .#win has no native cc.
#   port/rc/tests/run_rc_program_check_test.sh
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/../../.." && pwd)"
tmp="${TMPDIR:-/tmp}/rcprog_$$"; mkdir -p "$tmp"; trap 'rm -rf "$tmp"' EXIT
cc="${HOST_CC:-cc}"; cxx="${HOST_CXX:-c++}"
if command -v "$cc" >/dev/null && command -v "$cxx" >/dev/null; then
  "$cc" -std=c11 -Wall -Wextra -Werror -O2 -I"$repo/port/rc" "$here/test_rc_program_check.c" -o "$tmp/test"
  "$tmp/test" "$tmp"
  "$cxx" -std=c++17 -Wall -Wextra -Werror -O2 -I"$repo/port/rc" -x c++ "$here/test_rc_program_check.c" -o "$tmp/test_cxx"
  "$tmp/test_cxx" "$tmp" >/dev/null && echo "[PASS] C++ build" || { echo "[FAIL] C++ build"; exit 1; }
  if echo "int main(void){return 0;}" | "$cc" -fsanitize=address,undefined -x c - -o "$tmp/probe" 2>/dev/null && "$tmp/probe"; then
    "$cc" -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -I"$repo/port/rc" \
      "$here/test_rc_program_check.c" -o "$tmp/test_asan"
    "$tmp/test_asan" "$tmp" >/dev/null && echo "[PASS] ASan/UBSan pass" || { echo "[FAIL] ASan/UBSan pass"; exit 1; }
  fi
else
  echo "SKIP host build and run (no $cc / $cxx)"
fi
if command -v x86_64-w64-mingw32-g++ >/dev/null; then
  x86_64-w64-mingw32-g++ -std=c++17 -Wall -Wextra -Werror -I"$repo/port/rc" -x c++ "$here/test_rc_program_check.c" \
    -o "$tmp/test.exe" && echo "[PASS] MinGW C++ compile and link" || { echo "[FAIL] MinGW C++ compile and link"; exit 1; }
else
  echo "SKIP MinGW compile (no x86_64-w64-mingw32-g++)"
fi
