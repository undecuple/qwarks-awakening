/* Host test for R&C patch 8073 (rsx_vk_pipeline_cache.h): the Vulkan pipeline cache file's header and its checks.
 * A file is handed to the driver only when its magic/format, vendor, device, driver version and pipelineCacheUUID
 * match the loading device, its size is the file's (a torn write is refused), its hash is the blob's, and the blob's
 * own VkPipelineCacheHeaderVersionOne agrees; the file name is per title and device, the title sanitised. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rsx_vk_pipeline_cache.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)

/* A file for `id` with a blob whose Vulkan header says `bvendor`/`bdevice`/`buuid0`, payload n bytes. */
static u8* make_file(const rsx_vkpc_ident* id, u32 bvendor, u32 bdevice, u8 buuid0, u32 n, u64* size)
{
    const u32 bsz = 32u + n;
    u8* f = calloc(1, RSX_VKPC_HDR_BYTES + bsz);
    u8* b = f + RSX_VKPC_HDR_BYTES;
    rsx_vkpc_put32(b, 32u);
    rsx_vkpc_put32(b + 4, 1u);
    rsx_vkpc_put32(b + 8, bvendor);
    rsx_vkpc_put32(b + 12, bdevice);
    memcpy(b + 16, id->uuid, 16);
    b[16] = buuid0;
    for (u32 i = 0; i < n; i++) b[32 + i] = (u8)(i * 7u + 3u);
    rsx_vkpc_header(f, id, b, bsz);
    *size = RSX_VKPC_HDR_BYTES + bsz;
    return f;
}

int main(void)
{
    rsx_vkpc_ident id = { 0x10DE, 0x2684, 0x8A2C4000, { 0 } };
    for (int i = 0; i < 16; i++) id.uuid[i] = (u8)(0xA0 + i);
    const u8* blob; u64 bn; u64 size;

    u8* f = make_file(&id, id.vendor, id.device, id.uuid[0], 1000, &size);
    CHECK(rsx_vkpc_check(f, size, &id, &blob, &bn) == RSX_VKPC_OK, "round trip");
    CHECK(blob == f + RSX_VKPC_HDR_BYTES && bn == 1032, "blob span (%llu)", (unsigned long long)bn);
    CHECK(rsx_vkpc_get32(f) == RSX_VKPC_MAGIC && memcmp(f, "RVPC", 4) == 0, "magic bytes on disk are RVPC");

    rsx_vkpc_ident o = id; o.vendor = 0x1002;
    CHECK(rsx_vkpc_check(f, size, &o, &blob, &bn) == RSX_VKPC_DEVICE && !blob, "another vendor");
    o = id; o.device++;
    CHECK(rsx_vkpc_check(f, size, &o, &blob, &bn) == RSX_VKPC_DEVICE, "another device");
    o = id; o.driver++;
    CHECK(rsx_vkpc_check(f, size, &o, &blob, &bn) == RSX_VKPC_DEVICE, "another driver version");
    o = id; o.uuid[15] ^= 1;
    CHECK(rsx_vkpc_check(f, size, &o, &blob, &bn) == RSX_VKPC_UUID, "another pipelineCacheUUID");
    CHECK(rsx_vkpc_check(f, size - 1, &id, &blob, &bn) == RSX_VKPC_SIZE, "torn file (one byte short)");
    CHECK(rsx_vkpc_check(f, 20, &id, &blob, &bn) == RSX_VKPC_SHORT, "shorter than the header");
    CHECK(rsx_vkpc_check(NULL, 0, &id, &blob, &bn) == RSX_VKPC_SHORT, "no file");
    f[RSX_VKPC_HDR_BYTES + 500] ^= 0x40;
    CHECK(rsx_vkpc_check(f, size, &id, &blob, &bn) == RSX_VKPC_HASH, "a changed blob byte");
    f[RSX_VKPC_HDR_BYTES + 500] ^= 0x40;
    f[4] = 2;
    CHECK(rsx_vkpc_check(f, size, &id, &blob, &bn) == RSX_VKPC_MAGIC_BAD, "another format");
    free(f);

    /* The blob's own Vulkan header must agree too (a file header rewritten over a foreign blob). */
    f = make_file(&id, 0x8086, id.device, id.uuid[0], 64, &size);
    CHECK(rsx_vkpc_check(f, size, &id, &blob, &bn) == RSX_VKPC_VK_HDR, "blob from another vendor");
    free(f);
    f = make_file(&id, id.vendor, id.device, (u8)(id.uuid[0] ^ 0xFF), 64, &size);
    CHECK(rsx_vkpc_check(f, size, &id, &blob, &bn) == RSX_VKPC_VK_HDR, "blob with another UUID");
    free(f);
    f = make_file(&id, id.vendor, id.device, id.uuid[0], 0, &size);
    rsx_vkpc_put32(f + RSX_VKPC_HDR_BYTES + 4, 2u);   /* header version 2 */
    rsx_vkpc_header(f, &id, f + RSX_VKPC_HDR_BYTES, size - RSX_VKPC_HDR_BYTES);
    CHECK(rsx_vkpc_check(f, size, &id, &blob, &bn) == RSX_VKPC_VK_HDR, "blob header version 2");
    free(f);

    /* Names: per title and device, title sanitised, empty title "default", too long refused. */
    char path[256];
    CHECK(rsx_vkpc_path(path, sizeof path, "scratch", "BCUS98127", &id) &&
          strcmp(path, "scratch/vk_pipeline_cache_BCUS98127_000010de_00002684.bin") == 0, "name: %s", path);
    CHECK(rsx_vkpc_path(path, sizeof path, "/c", "a b/../c", &id) &&
          strcmp(path, "/c/vk_pipeline_cache_a_b____c_000010de_00002684.bin") == 0, "sanitised: %s", path);
    CHECK(rsx_vkpc_path(path, sizeof path, "d", "", &id) &&
          strcmp(path, "d/vk_pipeline_cache_default_000010de_00002684.bin") == 0, "default: %s", path);
    CHECK(rsx_vkpc_path(path, sizeof path, "d", NULL, &id) && strstr(path, "_default_"), "null title");
    CHECK(!rsx_vkpc_path(path, 20, "scratch", "BCUS98127", &id), "too long for the buffer");
    CHECK(!rsx_vkpc_path(path, sizeof path, NULL, "x", &id), "no directory");

    if (fails) { fprintf(stderr, "test_engp_vk_pcache: %d failed\n", fails); return 1; }
    printf("test_engp_vk_pcache: all passed\n");
    return 0;
}
