/* Host test for R&C patch 8095: the disc TROPHY.TRP is found through the runtime's PS3_GAME layout rule
 * (runtime/syscalls/sys_fs.c ps3_vfs_ps3game_fallback, linked for real), so both game folder layouts the launcher
 * accepts read it:
 *   disc     <root>/PS3_GAME/TROPDIR/<commId>/TROPHY.TRP     (the folder holding PS3_GAME)
 *   contents <root>/TROPDIR/<commId>/TROPHY.TRP              (PS3_GAME's contents under another name, e.g. a folder
 *                                                             named BCUS98282 holding PARAM.SFO, USRDIR/, TROPDIR/;
 *                                                             0.4.3 takes it by its PARAM.SFO CATEGORY "DG")
 * Cases: disc; contents; contents with a lower-case "tropdir" (Linux case fold, the same rule); a root holding both
 * PS3_GAME/TROPDIR and a stray TROPDIR (the PS3_GAME one wins); an empty root (no TRP: the 128 anonymous slots, as
 * before). Synthetic TRPs only (no game data): 9 trophies (P + 8 B) in the real ones, 3 in the stray one.
 * Built by port/rc/tests/run_trophy_trp_layout_test.sh: TROPHY_SRC names the tree's libs/network/sceNpTrophy.c, which
 * this file includes; sys_fs.c is a second translation unit. Usage: test SCRATCH_DIR. Exit 0 = every case passed. */
#include TROPHY_SRC
#include <assert.h>
#include <sys/stat.h>

/* The runtime symbols sceNpTrophy.c and sys_fs.c reach that are not under test. */
uint8_t* vm_base;
uint32_t ppu_vm_size = 65536;
int g_resv_store_active;
uint32_t g_ww_lo, g_ww_hi;
void ppu_resv_break_store(uint64_t ea) { (void)ea; }
void ps3_ww_report_inline(uint32_t a, uint64_t v, int w) { (void)a; (void)v; (void)w; }
int spu_coh_is_reserved(uint32_t a) { (void)a; return 0; }
void spu_coh_notify_write(uint32_t a) { (void)a; }
void spu_lockline_lock(void) {}
void spu_lockline_unlock(void) {}
void cellMsgDialog_tick(void) {}
void np_psnr_pump(void) {}
void ps3_np_eula_tick(void) {}
const char* edat_resolve(const char* host_path, char* buf, size_t cap) { (void)buf; (void)cap; return host_path; }
const char* ppu_vfs_root = ".";

#define EA_COMM 0x100u
#define EA_CTX  0x200u
#define CID "NPWR00000_00"

static int g_fail, g_pass;
#define CHECK(c, ...) do { if (c) { g_pass++; printf("ok   "); } else { g_fail++; printf("FAIL "); } \
                           printf(__VA_ARGS__); printf("\n"); } while (0)

static void put32(u8* p, u32 v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void put64(u8* p, u64 v) { put32(p, (u32)(v >> 32)); put32(p + 4, (u32)v); }

static void mkdirs(const char* path)   /* mkdir -p of path's directory part */
{
    char d[1024];
    snprintf(d, sizeof d, "%s", path);
    for (char* p = d + 1; *p; p++)
        if (*p == '/') { *p = 0; mkdir(d, 0755); *p = '/'; }
}

/* A TROPHY.TRP whose TROP.SFM lists `bronze` bronze trophies with pid 0 under platinum id 0. */
static void write_trp(const char* path, int bronze)
{
    char sfm[4096];
    int n = snprintf(sfm, sizeof sfm, "<?xml version=\"1.0\"?>\n<trophyconf version=\"1.1\">\n"
                     "<title-name>Layout</title-name>\n"
                     "<trophy id=\"000\" hidden=\"no\" ttype=\"P\" pid=\"-1\"><name>All</name><detail>p</detail></trophy>\n");
    for (int i = 1; i <= bronze; i++)
        n += snprintf(sfm + n, sizeof sfm - (size_t)n,
                      "<trophy id=\"%03d\" hidden=\"no\" ttype=\"B\" pid=\"0\"><name>T%d</name><detail>b</detail></trophy>\n", i, i);
    n += snprintf(sfm + n, sizeof sfm - (size_t)n, "</trophyconf>\n");
    u8 hdr[0x40] = {0}, ent[0x40] = {0};
    put32(hdr, TRP_MAGIC); put32(hdr + 4, 1);
    put64(hdr + 8, sizeof hdr + sizeof ent + (u64)n);
    put32(hdr + 0x10, 1); put32(hdr + 0x14, sizeof ent);
    memcpy(ent, "TROP.SFM", 8);
    put64(ent + 32, sizeof hdr + sizeof ent); put64(ent + 40, (u64)n);
    mkdirs(path);
    FILE* f = fopen(path, "wb"); assert(f);
    assert(fwrite(hdr, 1, sizeof hdr, f) == sizeof hdr);
    assert(fwrite(ent, 1, sizeof ent, f) == sizeof ent);
    assert(fwrite(sfm, 1, (size_t)n, f) == (size_t)n);
    assert(fclose(f) == 0);
}

static void touch(const char* path)
{
    mkdirs(path);
    FILE* f = fopen(path, "wb"); assert(f);
    fputs("x", f);
    fclose(f);
}

/* CreateContext with the VFS root at `root` -> the context's (have_trp, total_trophies). */
static void load(const char* root, int* have, u32* total)
{
    ppu_vfs_root = root;
    assert(sceNpTrophyInit(NULL, 0, 0, 0) == CELL_OK);
    assert(sceNpTrophyCreateContext((void*)(uintptr_t)EA_CTX, (void*)(uintptr_t)EA_COMM, NULL, 0) == CELL_OK);
    SceNpTrophyContext ctx = (SceNpTrophyContext)vm_read32(EA_CTX);
    *have = s_contexts[ctx].have_trp;
    *total = s_contexts[ctx].total_trophies;
    assert(sceNpTrophyDestroyContext(ctx) == CELL_OK);
    assert(sceNpTrophyTerm() == CELL_OK);
}

int main(int argc, char** argv)
{
    if (argc != 2) { fprintf(stderr, "usage: %s SCRATCH_DIR\n", argv[0]); return 2; }
    const char* dir = argv[1];
    char root[600], p[1024], hdd0[700];
    int have; u32 total;

    unsetenv("PS3_TROPHY_TRP");
    unsetenv("PS3_TITLE");
    snprintf(hdd0, sizeof hdd0, "%s/hdd0", dir);   /* an empty hdd0: no installed update's TROPDIR */
    mkdir(hdd0, 0755);
    setenv("PS3_HDD0_ROOT", hdd0, 1);
    vm_base = calloc(1, 65536); assert(vm_base);
    memcpy(vm_base + EA_COMM, "NPWR00000", 10);   /* data + term = 0, num = 0 */

    /* disc layout */
    snprintf(root, sizeof root, "%s/disc", dir);
    snprintf(p, sizeof p, "%s/PS3_GAME/TROPDIR/" CID "/TROPHY.TRP", root); write_trp(p, 8);
    snprintf(p, sizeof p, "%s/PS3_GAME/PARAM.SFO", root); touch(p);
    snprintf(p, sizeof p, "%s/PS3_GAME/USRDIR/EBOOT.BIN", root); touch(p);
    load(root, &have, &total);
    CHECK(have && total == 9, "disc layout <root>/PS3_GAME/TROPDIR: TRP read (have %d, %u trophies, want 9)", have, total);

    /* PS3_GAME's contents under another name (the layout of a 0.4.3 play run) */
    snprintf(root, sizeof root, "%s/BCUS98282", dir);
    snprintf(p, sizeof p, "%s/TROPDIR/" CID "/TROPHY.TRP", root); write_trp(p, 8);
    snprintf(p, sizeof p, "%s/PARAM.SFO", root); touch(p);
    snprintf(p, sizeof p, "%s/USRDIR/EBOOT.BIN", root); touch(p);
    load(root, &have, &total);
    CHECK(have && total == 9, "contents layout <root>/TROPDIR (folder BCUS98282): TRP read (have %d, %u trophies, want 9)",
          have, total);

    /* the same, TROPDIR spelled in lower case (Linux: the rule folds case; NTFS and the console ignore it) */
    snprintf(root, sizeof root, "%s/lower", dir);
    snprintf(p, sizeof p, "%s/tropdir/" CID "/TROPHY.TRP", root); write_trp(p, 8);
    load(root, &have, &total);
#if defined(__linux__)
    CHECK(have && total == 9, "contents layout, lower-case tropdir: TRP read (have %d, %u trophies, want 9)", have, total);
#endif

    /* both: PS3_GAME/TROPDIR exists, so it is the one read (the fallback only acts on a miss) */
    snprintf(root, sizeof root, "%s/both", dir);
    snprintf(p, sizeof p, "%s/PS3_GAME/TROPDIR/" CID "/TROPHY.TRP", root); write_trp(p, 8);
    snprintf(p, sizeof p, "%s/TROPDIR/" CID "/TROPHY.TRP", root); write_trp(p, 2);
    load(root, &have, &total);
    CHECK(have && total == 9, "both layouts present: PS3_GAME/TROPDIR wins (have %d, %u trophies, want 9, stray has 3)",
          have, total);

    /* no TRP anywhere: unchanged, 128 anonymous slots */
    snprintf(root, sizeof root, "%s/empty", dir);
    snprintf(p, sizeof p, "%s/USRDIR/EBOOT.BIN", root); touch(p);
    load(root, &have, &total);
    CHECK(!have && total == SCE_NP_TROPHY_MAX_NUM_TROPHIES, "no TRP: %u anonymous slots (have %d)", total, have);

    free(vm_base);
    printf("%d/%d checks %s\n", g_pass, g_pass + g_fail, g_fail ? "FAILED" : "pass");
    return g_fail ? 1 : 0;
}
