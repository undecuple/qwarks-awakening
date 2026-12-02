/* Host test of port/rc/rc_abort_trap.cpp: RC_ABORT_TRAP parsing and the frame line format (the pure parts). */
#include <stdio.h>
#include <string.h>
#include "rc_abort_trap.h"
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL: %s\n", #c); fails++; } } while (0)
int main()
{
    CHECK(rc_abort_trap_level(NULL) == 1);
    CHECK(rc_abort_trap_level("") == 1);
    CHECK(rc_abort_trap_level("1") == 1);
    CHECK(rc_abort_trap_level("0") == 0);
    CHECK(rc_abort_trap_level("2") == 2);
    CHECK(rc_abort_trap_level("00") == 1);   /* anything else: the default */
    CHECK(rc_abort_trap_level("yes") == 1);

    char b[128];
    size_t n = rc_abort_trap_frame(b, sizeof b, 3, 0x140123456ull, "a4o.exe", 0x140000000ull);
    CHECK(!strcmp(b, "[abort-trap]   #3 0x0000000140123456 a4o.exe+0x123456\n"));
    CHECK(n == strlen(b));
    rc_abort_trap_frame(b, sizeof b, 0, 0x7f00ull, NULL, 0);
    CHECK(!strcmp(b, "[abort-trap]   #0 0x0000000000007f00 ?\n"));
    rc_abort_trap_frame(b, sizeof b, 1, 0x10ull, "x.dll", 0x20ull);   /* address below the base: no offset */
    CHECK(!strcmp(b, "[abort-trap]   #1 0x0000000000000010 ?\n"));
    rc_abort_trap_frame(b, sizeof b, 1, 0x10ull, "", 0x0ull);
    CHECK(!strcmp(b, "[abort-trap]   #1 0x0000000000000010 ?\n"));
    char s[24];
    n = rc_abort_trap_frame(s, sizeof s, 5, 0x140123456ull, "a4o.exe", 0x140000000ull);   /* truncated: newline kept */
    CHECK(n == sizeof s - 1 && s[sizeof s - 2] == '\n' && s[sizeof s - 1] == 0);
    CHECK(rc_abort_trap_frame(s, 0, 0, 0, NULL, 0) == 0);

    printf(fails ? "[FAIL] rc_abort_trap: %d check(s)\n" : "[PASS] rc_abort_trap: level parsing, frame lines\n", fails);
    return fails != 0;
}
