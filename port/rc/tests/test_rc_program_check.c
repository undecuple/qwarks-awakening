/* Host test of port/rc/rc_program_check.h: the startup check of the game program (missing / still encrypted / not a PS3
 * program / a PS3 program) on synthetic files, and the VFS root taken from the program's path. No game data.
 *   port/rc/tests/run_rc_program_check_test.sh */
#include "rc_program_check.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0, n = 0;
static void check(int cond, const char* what)
{
    n++;
    printf("%s %s\n", cond ? "ok  " : "FAIL", what);
    if (!cond) fails++;
}

static void wr(const char* path, const unsigned char* b, size_t len)
{
    FILE* f = fopen(path, "wb");
    if (!f) { perror(path); exit(2); }
    fwrite(b, 1, len, f);
    fclose(f);
}

static void root_is(const char* path, int want_layout, const char* want_root, const char* what)
{
    char out[256];
    int layout = rc_vfs_root_from_program(path, out, sizeof out);
    char line[512];
    snprintf(line, sizeof line, "vfs root: %s (%s -> layout %d, root '%s')", what, path, layout, out);
    check(layout == want_layout && strcmp(out, want_root) == 0, line);
}

int main(int argc, char** argv)
{
    const char* dir = argc > 1 ? argv[1] : ".";
    char p[1024], msg[1400];
    unsigned char elf[64] = {0x7F, 'E', 'L', 'F', 2, 2, 1, 0};
    elf[16] = 0; elf[17] = 2; elf[18] = 0; elf[19] = 21;   /* ET_EXEC, EM_PPC64, big-endian */

    snprintf(p, sizeof p, "%s/EBOOT.elf", dir);
    wr(p, elf, sizeof elf);
    check(rc_program_check(p, msg, sizeof msg) == RC_PROG_OK && msg[0] == 0, "program: a 64-bit big-endian PPC ELF passes");

    snprintf(p, sizeof p, "%s/missing.elf", dir);
    check(rc_program_check(p, msg, sizeof msg) == RC_PROG_CANNOT_OPEN && strstr(msg, "cannot open the game program")
          && strstr(msg, "missing.elf"), "program: a missing file -> cannot open <path>");
    printf("     %s\n", msg);
    check(rc_program_check("", msg, sizeof msg) == RC_PROG_CANNOT_OPEN && strstr(msg, "no game program"),
          "program: an empty path -> no game program given");

    static const unsigned char sce[24] = {'S', 'C', 'E', 0, 0, 0, 0, 2};
    snprintf(p, sizeof p, "%s/RC1.ppu.self", dir);
    wr(p, sce, sizeof sce);
    check(rc_program_check(p, msg, sizeof msg) == RC_PROG_ENCRYPTED && strstr(msg, "still encrypted")
          && strstr(msg, "RC1.ppu.self"), "program: an SCE header -> still encrypted");
    printf("     %s\n", msg);

    unsigned char x86[64];
    memcpy(x86, elf, sizeof x86);
    x86[5] = 1; x86[18] = 62; x86[19] = 0;   /* little-endian x86-64 */
    snprintf(p, sizeof p, "%s/game.elf", dir);
    wr(p, x86, sizeof x86);
    check(rc_program_check(p, msg, sizeof msg) == RC_PROG_NOT_PS3 && strstr(msg, "is not a PS3 game program"),
          "program: an x86-64 ELF -> not a PS3 program");
    printf("     %s\n", msg);
    unsigned char spu[64];
    memcpy(spu, elf, sizeof spu);
    spu[4] = 1; spu[19] = 23;                /* 32-bit SPU ELF */
    wr(p, spu, sizeof spu);
    check(rc_program_check(p, msg, sizeof msg) == RC_PROG_NOT_PS3, "program: a 32-bit SPU ELF -> not a PS3 program");
    wr(p, (const unsigned char*)"text", 4);
    check(rc_program_check(p, msg, sizeof msg) == RC_PROG_NOT_PS3, "program: a 4-byte text file -> not a PS3 program");
    wr(p, elf, 19);
    check(rc_program_check(p, msg, sizeof msg) == RC_PROG_NOT_PS3, "program: a truncated header -> not a PS3 program");
    char tiny[8];
    snprintf(p, sizeof p, "%s/EBOOT.elf", dir);
    check(rc_program_check(p, tiny, 0) == RC_PROG_OK, "program: cap 0 writes nothing");

    root_is("/g/Ratchet/PS3_GAME/USRDIR/EBOOT.elf", RC_LAYOUT_DISC, "/g/Ratchet", "disc layout");
    root_is("C:\\Games\\RC\\ps3_game\\usrdir\\RC1.ppu.elf", RC_LAYOUT_DISC, "C:/Games/RC", "disc layout, Windows, any case");
    root_is("/g/BCUS98127/USRDIR/EBOOT.elf", RC_LAYOUT_USRDIR, "/g/BCUS98127", "PS3_GAME contents under another name");
    root_is("/hdd0/game/NPUA00009/USRDIR/EBOOT.elf", RC_LAYOUT_USRDIR, "/hdd0/game/NPUA00009",
            "installed game: game/<id> (the old 3-level cut gave /hdd0/game)");
    root_is("/srv/games/Downloads/EBOOT.elf", RC_LAYOUT_OTHER, "/srv/games/Downloads", "any other place: its own folder");
    root_is("D:\\EBOOT.elf", RC_LAYOUT_OTHER, "D:/", "a drive's top folder");
    root_is("EBOOT.elf", RC_LAYOUT_OTHER, ".", "a bare name: the working folder");
    root_is("USRDIR/EBOOT.elf", RC_LAYOUT_USRDIR, ".", "relative USRDIR/");
    root_is("PS3_GAME/USRDIR/EBOOT.elf", RC_LAYOUT_DISC, ".", "relative PS3_GAME/USRDIR/");
    root_is("/USRDIR/EBOOT.elf", RC_LAYOUT_USRDIR, "/", "USRDIR at the file system root");
    root_is("/g/XUSRDIR/EBOOT.elf", RC_LAYOUT_OTHER, "/g/XUSRDIR", "a folder only ending in USRDIR is not USRDIR");
    root_is("/g/MY_PS3_GAME/USRDIR/EBOOT.elf", RC_LAYOUT_USRDIR, "/g/MY_PS3_GAME", "a parent only ending in PS3_GAME");
    {
        char small[6];
        int l = rc_vfs_root_from_program("/abcdefgh/PS3_GAME/USRDIR/EBOOT.elf", small, sizeof small);
        check(l == RC_LAYOUT_DISC && strcmp(small, "/abcd") == 0, "vfs root: cut to the buffer, NUL-terminated");
    }

    printf("%d/%d checks %s\n", n - fails, n, fails ? "FAILED" : "pass");
    return fails ? 1 : 0;
}
