/* The game program check at startup (port/rc/main.cpp, before ppu_load_elf) and the VFS root taken from the program's
 * path. Header-only C, so the host test (port/rc/tests/test_rc_program_check.c) builds it without the runtime.
 *
 * Before this, every failed load showed one message ("could not load the game program (the build may be incomplete: see
 * the log)") whatever the cause, and the VFS root was the program's path with three levels cut off unchecked. Players who
 * started a game with a missing, still-encrypted or wrong file saw the same words as a broken build (issues #58, #59).
 *
 *   rc_program_check(path, msg, cap)   -> RC_PROG_OK, or one of three causes with the player's words in msg: the file
 *                                          cannot be opened / it is still encrypted (an SCE header: the encrypted
 *                                          EBOOT.BIN or RCn.ppu.self) / it is not a PS3 program (not a 64-bit big-endian
 *                                          PowerPC ELF, e_machine 21: the same test as catalog.py check_eboot)
 *   rc_vfs_root_from_program(path, out, cap) -> the folder the PS3 mount points map into, and the layout it found:
 *                                          .../PS3_GAME/USRDIR/<file> (disc layout: the folder holding PS3_GAME),
 *                                          .../USRDIR/<file> (PS3_GAME's contents under another name, or an installed
 *                                          game: the folder holding USRDIR; the runtime's PS3_GAME fallback in sys_fs.c
 *                                          serves /dev_bdvd/PS3_GAME/... from it), anything else (the program's own
 *                                          folder: a guess, main.cpp prints a warning). Folder names compare without
 *                                          case (Windows); both separators are accepted, out uses '/'. */
#ifndef RC_PROGRAM_CHECK_H
#define RC_PROGRAM_CHECK_H

#include <stdio.h>
#include <string.h>
#include <errno.h>

enum { RC_PROG_OK = 0, RC_PROG_CANNOT_OPEN = 1, RC_PROG_ENCRYPTED = 2, RC_PROG_NOT_PS3 = 3 };
enum { RC_LAYOUT_OTHER = 0, RC_LAYOUT_USRDIR = 2, RC_LAYOUT_DISC = 3 };

static inline int rc_program_check(const char* path, char* msg, size_t cap)
{
    unsigned char h[20];
    size_t n = 0;
    FILE* f = (path && *path) ? fopen(path, "rb") : NULL;
    if (!f) {
        if (path && *path)
            snprintf(msg, cap, "cannot open the game program %s (%s). Check that the file is still there, or choose it "
                     "again on the launcher's Files page", path, strerror(errno));
        else
            snprintf(msg, cap, "no game program was given (start the game from the launcher)");
        return RC_PROG_CANNOT_OPEN;
    }
    n = fread(h, 1, sizeof h, f);
    fclose(f);
    if (n >= 4 && h[0] == 'S' && h[1] == 'C' && h[2] == 'E' && h[3] == 0) {
        snprintf(msg, cap, "the game program %s is still encrypted. The port needs the decrypted program made from your "
                 "own copy of the game", path);
        return RC_PROG_ENCRYPTED;
    }
    if (!(n == sizeof h && h[0] == 0x7F && h[1] == 'E' && h[2] == 'L' && h[3] == 'F' && h[4] == 2 && h[5] == 2
          && h[18] == 0 && h[19] == 21)) {
        snprintf(msg, cap, "%s is not a PS3 game program. Choose the decrypted program made from your own copy of the "
                 "game", path);
        return RC_PROG_NOT_PS3;
    }
    if (cap) msg[0] = 0;
    return RC_PROG_OK;
}

static inline int rc__is_sep(char c) { return c == '/' || c == '\\'; }

/* the index of the last separator in s[0..end), or -1 */
static inline long rc__last_sep(const char* s, long end)
{
    while (end > 0 && !rc__is_sep(s[end - 1])) end--;
    return end - 1;
}

static inline int rc__name_is(const char* p, long n, const char* want)
{
    long i;
    if (n != (long)strlen(want)) return 0;
    for (i = 0; i < n; i++) {
        char c = p[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (c != want[i]) return 0;
    }
    return 1;
}

static inline int rc_vfs_root_from_program(const char* path, char* out, size_t cap)
{
    long len = path ? (long)strlen(path) : 0, k, i;
    long s0 = rc__last_sep(path, len);                  /* ...<s0>file */
    long s1 = s0 > 0 ? rc__last_sep(path, s0) : -1;     /* ...<s1>folder<s0>file */
    long s2 = s1 > 0 ? rc__last_sep(path, s1) : -1;     /* ...<s2>parent<s1>folder<s0>file */
    int layout = RC_LAYOUT_OTHER;
    if (s0 > 0 && rc__name_is(path + s1 + 1, s0 - s1 - 1, "USRDIR"))
        layout = s1 > 0 && rc__name_is(path + s2 + 1, s1 - s2 - 1, "PS3_GAME") ? RC_LAYOUT_DISC : RC_LAYOUT_USRDIR;
    if (cap == 0) return layout;
    k = layout == RC_LAYOUT_DISC ? s2 : layout == RC_LAYOUT_USRDIR ? s1 : s0;
    if (k < 0) k = 0;
    if (k == 0 && len > 0 && rc__is_sep(path[0])) k = 1;   /* the file system root itself */
    if (k == 2 && path[1] == ':' && len > 2) k = 3;        /* "D:\EBOOT.elf" -> "D:/", not the drive's current folder */
    if (k >= (long)cap) k = (long)cap - 1;
    for (i = 0; i < k; i++) out[i] = path[i] == '\\' ? '/' : path[i];
    out[k] = 0;
    if (!k && cap > 1) { out[0] = '.'; out[1] = 0; }
    return layout;
}

#endif
