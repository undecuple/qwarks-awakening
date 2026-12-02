#!/usr/bin/env bash
# Host test of port/rc/rc_abort_trap.cpp (the abort/terminate trap, 2026-11-26): the pure parts (RC_ABORT_TRAP levels,
# frame lines) with the host compiler and ASan/UBSan; then, when x86_64-w64-mingw32-g++ is on PATH (.#win only), the
# whole TU compiled for Windows with -Werror, linked like the port (cmake/mingw-w64.cmake: -static) into a small -mwindows exe against msvcrt (the import list must
# not grow beyond what the port already imports: no _set_abort_behavior, no ucrt), and the TLS callback entry checked
# to sit between mingw's __xl_a and __xl_z (else ExitProcess never calls it). Nothing is run under Wine here.
#   port/rc/tests/run_rc_abort_trap_test.sh
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/../../.." && pwd)"
tmp="${TMPDIR:-/tmp}/rcabort_$$"; mkdir -p "$tmp"; trap 'rm -rf "$tmp"' EXIT
cxx=""; for c in ${HOST_CXX:-} c++ g++ clang++; do command -v "$c" >/dev/null 2>&1 && { cxx="$c"; break; }; done
W="-std=c++17 -Wall -Wextra -Werror"
src=("$here/test_rc_abort_trap.cpp" "$repo/port/rc/rc_abort_trap.cpp")
if [[ -z "$cxx" ]]; then
  echo "[SKIP] host half: no host C++ compiler on PATH (.#win has only MinGW; .#ci has one)"
else
  "$cxx" $W -O2 -I"$repo/port/rc" "${src[@]}" -o "$tmp/test"
  "$tmp/test"
  if echo "int main(){return 0;}" | "$cxx" -fsanitize=address,undefined -x c++ - -o "$tmp/probe" 2>/dev/null && "$tmp/probe"; then
    "$cxx" $W -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -I"$repo/port/rc" "${src[@]}" -o "$tmp/test_asan"
    "$tmp/test_asan" >/dev/null && echo "[PASS] ASan/UBSan pass" || { echo "[FAIL] ASan/UBSan pass"; exit 1; }
  fi
fi
mg=x86_64-w64-mingw32-g++
if ! command -v "$mg" >/dev/null 2>&1; then
  echo "[SKIP] MinGW compile/link of rc_abort_trap.cpp: $mg not on PATH (nix develop .#win has it)"
  exit 0
fi
"$mg" $W -O2 -c -I"$repo/port/rc" "$repo/port/rc/rc_abort_trap.cpp" -o "$tmp/trap.o"
printf '#include "rc_abort_trap.h"\nint main(){ rc_abort_trap_install(); return rc_abort_trap_level("2") == 2 ? 0 : 1; }\n' > "$tmp/m.cpp"
"$mg" $W -O2 -I"$repo/port/rc" -c "$tmp/m.cpp" -o "$tmp/m.o"
"$mg" -mwindows -static -static-libgcc -static-libstdc++ "$tmp/m.o" "$tmp/trap.o" -o "$tmp/m.exe"
echo "[PASS] MinGW -Werror compile + -mwindows link"
dump="$(x86_64-w64-mingw32-objdump -p "$tmp/m.exe")"
dlls="$(grep -o 'DLL Name: .*' <<<"$dump" | sed 's/DLL Name: //' | tr 'A-Z' 'a-z' | sort -u | tr '\n' ' ')"
for d in $dlls; do
  case "$d" in kernel32.dll|msvcrt.dll|ntdll.dll|user32.dll|api-ms-win-*) ;; *) echo "[FAIL] unexpected import $d"; exit 1;; esac
done
if grep -qE '\b_set_abort_behavior\b|ucrtbase' <<<"$dump"; then echo "[FAIL] imports msvcr80+/ucrt only names"; exit 1; fi
echo "[PASS] imports: $dlls"
syms="$(x86_64-w64-mingw32-nm "$tmp/m.exe")"
addr() { awk -v s="$1" '$3 == s { print $1 }' <<<"$syms" | head -1; }
a="$(addr __xl_a)"; z="$(addr __xl_z)"; e="$(addr rc_abort_trap_tls_entry)"
if [[ -z "$a" || -z "$z" || -z "$e" ]]; then echo "[FAIL] TLS symbols missing (xl_a=$a xl_z=$z entry=$e)"; exit 1; fi
if (( 16#$a < 16#$e && 16#$e < 16#$z )); then echo "[PASS] TLS callback entry inside __xl_a..__xl_z"
else echo "[FAIL] TLS callback entry 0x$e outside __xl_a 0x$a .. __xl_z 0x$z"; exit 1; fi
