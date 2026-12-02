/* Host test (POSIX, no game data): the R&C patch 7014 overlay through the cellFs HLE (runtime/ppu/ppu_fs.cpp, unity build
 * FS_SRC), the path ToD's own /dev_hdd0 reads take (global_cached.psarc on hdd0). Lower-only file: cellFsOpen read-only
 * and cellFsStat answer from the lower (its mtime); cellFsOpen O_RDWR copies it up; cellFsOpen O_CREAT creates in the
 * upper; cellFsMkdir creates in the upper; cellFsOpendir + cellFsReaddir and cellFsGetDirectoryEntries list both layers
 * once each. The lower stays byte-identical. Exit 0 = PASS. */
#include FS_SRC
#include <utime.h>
#include <sys/stat.h>

extern "C" {
uint8_t* vm_base;
uint32_t ppu_vm_size = 0;
ps3_guest_caller_fn g_ps3_guest_caller;
void ppu_guest_caller(char* out, size_t n) { snprintf(out, n, "test"); }
void ps3_hle_register_ctx(uint32_t, const char*, void (*)(ppu_context*)) {}
void ps3_vfs_ps3game_fallback(char*, size_t) {}
void ydkj_host_bt(const char*) {}
void vm_write32(uint64_t a, uint32_t v) { v = __builtin_bswap32(v); memcpy(vm_base + (uint32_t)a, &v, 4); }
void vm_write64(uint64_t a, uint64_t v) { v = __builtin_bswap64(v); memcpy(vm_base + (uint32_t)a, &v, 8); }
}
const char* edat_resolve(const char* host_path, char*, size_t) { return host_path; }
static uint64_t rd64(uint32_t a) { uint64_t v; memcpy(&v, vm_base + a, 8); return __builtin_bswap64(v); }
static uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, vm_base + a, 4); return __builtin_bswap32(v); }
static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)
static void put(const char* s) { strcpy((char*)vm_base + 0x100, s); }
static void mk(const char* p, const char* d, time_t mt) { FILE* f = fopen(p, "wb"); fputs(d, f); fclose(f); struct utimbuf t = { mt, mt }; utime(p, &t); }
static void slurp(const char* p, char* o) { FILE* f = fopen(p, "rb"); int n = f ? (int)fread(o, 1, 255, f) : 0; if (f) fclose(f); o[n] = 0; }

static int32_t open_and_close(const char* path, uint32_t flags)
{
    ppu_context ctx = {};
    put(path);
    vm_write32(0x300, 0xdeadbeef);
    ctx.gpr[3] = 0x100;
    ctx.gpr[4] = flags;
    ctx.gpr[5] = 0x300;
    cellFsOpen(&ctx);
    const int32_t result = (int32_t)ctx.gpr[3];
    if (result == 0) {
        ctx.gpr[3] = rd32(0x300);
        cellFsClose(&ctx);
    } else {
        CHECK(rd32(0x300) == 0xdeadbeef, "failed open must leave the fd output untouched");
    }
    return result;
}

/* Publish a racing upper file after the overlay precheck and before host open. */
static void create_before_open(const char*, const char* path)
{
    mk(path, "OTHER-CREATOR", 1600000002);
}

static void create_directory_before_open(const char* guest, const char* host)
{
    const char* rel = nullptr;
    CHECK(hdd0ov_match(guest, &rel) && hdd0ov_merged_kind(rel) == 0,
          "the lower entry stays hidden before the exclusive host open");
    CHECK(mkdir(host, 0777) == 0, "a competing directory create succeeds");
}

static void check_exclusive_create(const char* lo, const char* up)
{
    constexpr int32_t exists = (int32_t)0x80010014;
    const uint32_t flags = CELL_FS_O_WRONLY | CELL_FS_O_CREAT | CELL_FS_O_EXCL | CELL_FS_O_TRUNC;
    char path[512], bytes[256];
    struct stat st;

    snprintf(path, sizeof path, "%s/game/exclusive-lower.dat", lo);
    mk(path, "LOWER", 1600000002);
    CHECK(open_and_close("/dev_hdd0/game/exclusive-lower.dat", flags) == exists,
          "exclusive create rejects a lower-only file");
    snprintf(path, sizeof path, "%s/game/exclusive-lower.dat", up);
    CHECK(stat(path, &st) == -1 && errno == ENOENT, "failed exclusive create leaves no shadow in the upper");
    snprintf(path, sizeof path, "%s/game/exclusive-lower.dat", lo);
    slurp(path, bytes);
    CHECK(!strcmp(bytes, "LOWER"), "failed exclusive create preserves the lower file");

    const char* fresh = "/dev_hdd0/game/exclusive.dat";
    CHECK(open_and_close(fresh, flags) == CELL_OK, "exclusive create succeeds for a missing file");
    snprintf(path, sizeof path, "%s/game/exclusive.dat", up);
    mk(path, "UPPER", 1600000002);
    CHECK(open_and_close(fresh, flags) == exists, "exclusive create rejects an upper file");
    slurp(path, bytes);
    CHECK(!strcmp(bytes, "UPPER"), "failed exclusive create preserves the upper file");

    g_ps3_fs_preopen_hook = create_before_open;
    CHECK(open_and_close("/dev_hdd0/game/raced.dat", flags) == exists, "the host open rejects a competing create");
    g_ps3_fs_preopen_hook = nullptr;
    snprintf(path, sizeof path, "%s/game/raced.dat", up);
    slurp(path, bytes);
    CHECK(!strcmp(bytes, "OTHER-CREATOR"), "the competing creator's bytes survive");

    const char* hidden = "/dev_hdd0/game/hidden.dat";
    snprintf(path, sizeof path, "%s/game/hidden.dat", lo);
    mk(path, "HIDDEN-LOWER", 1600000003);
    CHECK(hdd0ov_unlink("game/hidden.dat") == 0, "overlay unlink hides the lower file");

    g_ps3_fs_preopen_hook = create_directory_before_open;
    CHECK(open_and_close(hidden, flags) == exists, "exclusive create loses to a competing directory");
    g_ps3_fs_preopen_hook = nullptr;
    snprintf(path, sizeof path, "%s/game/hidden.dat", up);
    CHECK(rmdir(path) == 0, "remove the competing directory fixture");
    CHECK(open_and_close(hidden, CELL_FS_O_RDONLY) == CELL_FS_ENOENT,
          "failed exclusive create keeps the lower entry hidden");
    CHECK(open_and_close(hidden, flags) == CELL_OK, "exclusive create succeeds over a whiteout");
    snprintf(path, sizeof path, "%s/game/.wh.hidden.dat", up);
    CHECK(stat(path, &st) == 0, "exclusive create keeps the marker beneath the new upper entry");
    snprintf(path, sizeof path, "%s/game/hidden.dat", lo);
    slurp(path, bytes);
    CHECK(!strcmp(bytes, "HIDDEN-LOWER"), "exclusive create over a whiteout preserves the lower bytes");
}

int main()
{
    vm_base = (uint8_t*)calloc(1, 1 << 20);
    const char* tmp = getenv("TMPDIR"); if (!tmp) tmp = "/tmp";
    char lo[256], up[256], p[512];
    snprintf(lo, sizeof lo, "%s/cfl_%d", tmp, (int)getpid()); snprintf(up, sizeof up, "%s/cfu_%d", tmp, (int)getpid());
    mkdir(lo, 0777); mkdir(up, 0777);
    snprintf(p, sizeof p, "%s/game", lo); mkdir(p, 0777);
    snprintf(p, sizeof p, "%s/game/g.psarc", lo); mk(p, "PSAR-LOWER", 1600000000);
    setenv("PS3_HDD0_ROOT", up, 1); setenv("PS3_HDD0_LOWER", lo, 1);
    ppu_context c;
    /* stat and read from the lower */
    memset(&c, 0, sizeof c); put("/dev_hdd0/game/g.psarc"); c.gpr[3] = 0x100; c.gpr[4] = 0x200; cellFsStat(&c);
    CHECK(c.gpr[3] == 0 && rd64(0x200 + 0x14) == 1600000000ull && rd64(0x200 + 0x24) == 10, "stat from the lower");
    memset(&c, 0, sizeof c); c.gpr[3] = 0x100; c.gpr[4] = 0; c.gpr[5] = 0x300; cellFsOpen(&c);
    const uint32_t fd = rd32(0x300);
    CHECK(c.gpr[3] == 0, "open read-only");
    memset(&c, 0, sizeof c); c.gpr[3] = fd; c.gpr[4] = 0x400; c.gpr[5] = 4; c.gpr[6] = 0x320; cellFsRead(&c);
    CHECK(!memcmp(vm_base + 0x400, "PSAR", 4), "read the lower bytes");
    memset(&c, 0, sizeof c); c.gpr[3] = fd; cellFsClose(&c);
    snprintf(p, sizeof p, "%s/game/g.psarc", up); struct stat st;
    CHECK(stat(p, &st) != 0, "a read must not copy up");
    /* open for write: copy-up */
    memset(&c, 0, sizeof c); c.gpr[3] = 0x100; c.gpr[4] = CELL_FS_O_RDWR; c.gpr[5] = 0x300; cellFsOpen(&c);
    CHECK(c.gpr[3] == 0 && stat(p, &st) == 0 && st.st_mtime == 1600000000, "O_RDWR copies up with the times");
    memset(&c, 0, sizeof c); c.gpr[3] = rd32(0x300); cellFsClose(&c);
    /* create, mkdir */
    memset(&c, 0, sizeof c); put("/dev_hdd0/game/new.dat"); c.gpr[3] = 0x100; c.gpr[4] = CELL_FS_O_WRONLY | CELL_FS_O_CREAT; c.gpr[5] = 0x300; cellFsOpen(&c);
    snprintf(p, sizeof p, "%s/game/new.dat", up);
    CHECK(c.gpr[3] == 0 && stat(p, &st) == 0, "O_CREAT in the upper");
    memset(&c, 0, sizeof c); c.gpr[3] = rd32(0x300); cellFsClose(&c);
    memset(&c, 0, sizeof c); put("/dev_hdd0/game/d1/d2"); c.gpr[3] = 0x100; cellFsMkdir(&c);
    snprintf(p, sizeof p, "%s/game/d1/d2", up);
    CHECK(stat(p, &st) == 0, "mkdir -p in the upper");
    /* listings */
    snprintf(p, sizeof p, "%s/game/only_lower.txt", lo); mk(p, "L", 1600000001);
    memset(&c, 0, sizeof c); put("/dev_hdd0/game"); c.gpr[3] = 0x100; c.gpr[4] = 0x300; cellFsOpendir(&c);
    const uint32_t dfd = rd32(0x300); int n_g = 0, n_l = 0, n_new = 0, n_all = 0;
    for (;;) {
        memset(&c, 0, sizeof c); c.gpr[3] = dfd; c.gpr[4] = 0x500; c.gpr[5] = 0x320; cellFsReaddir(&c);
        if (!rd64(0x320)) break;
        const char* nm = (const char*)vm_base + 0x502; n_all++;
        if (!strcmp(nm, "g.psarc")) n_g++; if (!strcmp(nm, "only_lower.txt")) n_l++; if (!strcmp(nm, "new.dat")) n_new++;
    }
    memset(&c, 0, sizeof c); c.gpr[3] = dfd; cellFsClosedir(&c);
    CHECK(n_g == 1 && n_l == 1 && n_new == 1, "readdir merged: g.psarc %d, only_lower %d, new %d (entries %d)", n_g, n_l, n_new, n_all);
    memset(&c, 0, sizeof c); c.gpr[3] = 0x100; c.gpr[4] = 0x300; cellFsOpendir(&c);
    const uint32_t dfd2 = rd32(0x300);
    memset(&c, 0, sizeof c); c.gpr[3] = dfd2; c.gpr[4] = 0x10000; c.gpr[5] = 312 * 16; c.gpr[6] = 0x330; cellFsGetDirectoryEntries(&c);
    const uint32_t cnt = rd32(0x330); int saw_l = 0;
    for (uint32_t i = 0; i < cnt; i++) {
        const uint32_t e = 0x10000 + i * 312;
        if (!memcmp(vm_base + e + 54, "only_lower.txt", 14)) { saw_l = 1; CHECK(rd64(e + 0x14) == 1600000001ull, "entry mtime from the lower"); }
    }
    memset(&c, 0, sizeof c); c.gpr[3] = dfd2; cellFsClosedir(&c);
    CHECK(c.gpr[3] == 0 && saw_l, "GetDirectoryEntries lists the lower-only file (%u entries)", cnt);
    char b[256]; snprintf(p, sizeof p, "%s/game/g.psarc", lo); slurp(p, b); stat(p, &st);
    CHECK(!strcmp(b, "PSAR-LOWER") && st.st_mtime == 1600000000, "the lower file is unchanged");
    snprintf(p, sizeof p, "%s/game/new.dat", lo); CHECK(stat(p, &st) != 0, "nothing created in the lower");
    check_exclusive_create(lo, up);
    printf("cellFs overlay: %s (%d failures)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
