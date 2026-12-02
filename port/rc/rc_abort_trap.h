/* Abort/terminate trap (port/rc/rc_abort_trap.cpp, 2026-11-26): a silent exit code 3 (abort(), std::terminate, an
 * exit(3) from somewhere) gets one '[abort-trap] ...' line and a backtrace (module+offset per frame) on stderr before
 * the process ends with the code it would have had anyway. Diagnostic; RC_ABORT_TRAP=0 installs nothing. */
#ifndef RC_ABORT_TRAP_H
#define RC_ABORT_TRAP_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* RC_ABORT_TRAP: unset/empty/"1" -> 1 (SIGABRT, std::terminate, invalid-parameter and purecall handlers);
 * "0" -> 0 (nothing installed); "2" -> 2 (level 1, plus a backtrace of the thread that ends the process through
 * ExitProcess (exit, _exit, abort's _exit(3) in any module), and CRT error messages to stderr instead of a box).
 * Anything else -> 1. Pure, for the host test. */
int rc_abort_trap_level(const char* env);

/* One frame line: "[abort-trap]   #N 0xADDR MODULE+0xOFF" (module NULL: "?"), newline-terminated, always
 * NUL-terminated within cap. Returns the length written. Pure, for the host test. */
size_t rc_abort_trap_frame(char* out, size_t cap, unsigned idx, uintptr_t addr, const char* module, uintptr_t base);

/* Call first thing in main() (after rc_cpu_check). Reads RC_ABORT_TRAP; a no-op off Windows. */
void rc_abort_trap_install(void);

#ifdef __cplusplus
}
#endif
#endif
