/* Host tests for patches 7024 (cellGameDataExitBroken) and 7040 (game data callback): unity build of the patched libs/system/cellGame.c. The call must log the
 * directory (a guest address, or NULL), ask the host to quit once per call with its reason, and return CELL_OK.
 * Run with tests/run_imports_test.sh. */
#include "libs/system/cellGame.c"
#include "rc_vm_stubs.h"
#include <stdlib.h>

const char* ppu_vfs_root = ".";
static int quits; static char quit_why[64];
void ps3_host_quit(const char* why) { quits++; snprintf(quit_why, sizeof quit_why, "%s", why); }
void ps3_hle_register_ctx(uint32_t nid, const char* name, void (*fn)(ppu_context*)) { (void)nid; (void)name; (void)fn; }

static u32 reported_new;
static void record_stat(u32 opd, u64 cb, u64 get, u64 set,
                        u64 a3, u64 a4, u64 a5, u64 a6, u64 a7)
{
    assert(opd == 0x200 && set > get);
    (void)a3; (void)a4; (void)a5; (void)a6; (void)a7;
    reported_new = vm_read32(get + 4);
    vm_write32(cb, CELL_GAMEDATA_CBRESULT_OK);
}

static void check_game_data_overlay(void)
{
    char scratch[] = "/tmp/rc-game-data.XXXXXX";
    assert(mkdtemp(scratch));
    char upper[128], lower[128], upper_game[160], lower_game[160], installed[192], shadow[192];
    snprintf(upper, sizeof upper, "%s/upper", scratch);
    snprintf(lower, sizeof lower, "%s/lower", scratch);
    snprintf(upper_game, sizeof upper_game, "%s/game", upper);
    snprintf(lower_game, sizeof lower_game, "%s/game", lower);
    snprintf(installed, sizeof installed, "%s/INSTALLED", lower_game);
    snprintf(shadow, sizeof shadow, "%s/INSTALLED", upper_game);
    assert(mkdir(upper, 0700) == 0 && mkdir(lower, 0700) == 0);
    assert(mkdir(upper_game, 0700) == 0 && mkdir(lower_game, 0700) == 0);
    assert(mkdir(installed, 0700) == 0);
    assert(setenv("PS3_HDD0_ROOT", upper, 1) == 0 && setenv("PS3_HDD0_LOWER", lower, 1) == 0);
    g_ps3_guest_caller = record_stat;

    char* guest_dir = (char*)vm_base + 0x100;
    const char* dir_ea = (const char*)(uintptr_t)0x100;
    void* callback_ea = (void*)(uintptr_t)0x200;
    strcpy(guest_dir, "INSTALLED");
    assert(cellGameDataCheckCreate2(0, dir_ea, 0, callback_ea, 0) == CELL_OK);
    assert(reported_new == 0 && !dir_exists(shadow));

    strcpy(guest_dir, "FRESH");
    char usrdir[192], fresh[192];
    snprintf(fresh, sizeof fresh, "%s/FRESH", upper_game);
    snprintf(usrdir, sizeof usrdir, "%s/FRESH/USRDIR", upper_game);
    assert(cellGameDataCheckCreate2(0, dir_ea, 0, callback_ea, 0) == CELL_OK);
    assert(reported_new == 1 && dir_exists(usrdir));
    assert(cellGameDataCheckCreate2(0, dir_ea, 0, callback_ea, 0) == CELL_OK && reported_new == 0);

    assert(rmdir(usrdir) == 0 && rmdir(fresh) == 0 && rmdir(installed) == 0);
    assert(rmdir(upper_game) == 0 && rmdir(lower_game) == 0);
    assert(rmdir(upper) == 0 && rmdir(lower) == 0 && rmdir(scratch) == 0);
}

int main(void)
{
    vm_base = calloc(1, GAMEDATA_CB_BASE + 0x2000); assert(vm_base);
    strcpy((char*)vm_base + 0x100, "BCUS98148GAME");
    assert(cellGameDataExitBroken((const char*)(uintptr_t)0x100) == CELL_OK);
    assert(quits == 1 && !strcmp(quit_why, "cellGameDataExitBroken"));
    assert(cellGameDataExitBroken(NULL) == CELL_OK && quits == 2);   /* NULL dirName: no crash, still quits */
    check_game_data_overlay();
    free(vm_base);
    puts("cellGameDataExitBroken and merged game data checks passed");
    return 0;
}
