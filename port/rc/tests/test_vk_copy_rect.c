/* Lavapipe test for the Vulkan hook vk_eng_color_copy_rect (R&C patch 8080; recorded into the open batch by 8094).
 * Refuter A4 on batch 3A: the host tests used a recording stub, so the layouts, both copy offsets and the bounds checks
 * had never run on a Vulkan device; A3: the hook waited on the queue for every copy.
 * Creates a 16x16 and a 32x32 RGBA8 colour target through the engine backend table, fills the source with a
 * coordinate pattern and the destination with zeros, copies the 6x4 rectangle at (2,3) to (5,7), reads the destination
 * back and checks every pixel (inside: the source pixel; outside: still 0). Then the refusals: a source or destination
 * overrun and a copy onto itself return 0 and change nothing. Then 8 frames, each rewriting the source with a pattern of
 * its own, copying it into its own rectangle of the destination and presenting the destination (each present ends a
 * frame: with VK_DRAW_BATCH=1 the frames go into the slots in flight, so a copy may be recorded while the previous
 * frame's is still running and the source is rewritten under it); the destination read back holds every frame's
 * rectangle. With VK_DRAW_BATCH=1 batching must be on and no copy may have taken a submission and wait of its own
 * (8090's per-caller count of submit-and-wait sites). Synthetic data only. Built by run_vk_copy_rect_test.sh, which
 * compiles this file with rsx_vulkan_backend.c included (its static table, hook and counters are reachable). */
#include "cellGcmSys.h"
#include "rsx_draw_engine.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rsx_vulkan_backend.c"

static u8 ram[0x10000];
u8* vm_base = ram;
u32 ppu_vm_size = sizeof ram;
static rsx_backend* vtable;
u32 cellGcmResolveIO(u32 offset) { return offset < sizeof ram ? offset : 0; }
u32 cellGcmResolveLocated(int local, u32 offset) { return local ? 0 : cellGcmResolveIO(offset); }
void cellGcm_replay_display_buffers_to_engine(void) {}
void rsx_set_backend(rsx_backend* backend) { vtable = backend; }
rsx_backend* rsx_get_backend(void) { return vtable; }

static int fails;
#define T(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)

#define SW 16u
#define DW 32u
#define FRAMES 8u
static u8 src_px[SW * SW * 4], dst_px[DW * DW * 4], out[DW * DW * 4];
static u32 expect[DW * DW];

static u32 pattern(u32 x, u32 y, u32 k) { return x | (y << 8) | ((0x40u + k) << 16) | (0xFFu << 24); }

static void fill_src(const rsx_draw_backend* b, u32 src, u32 k)
{
    for (u32 y = 0; y < SW; y++)
        for (u32 x = 0; x < SW; x++) { const u32 v = pattern(x, y, k); memcpy(src_px + ((size_t)y * SW + x) * 4u, &v, 4); }
    b->color_target_write(b->user, src, 0, 0, SW, SW, src_px, SW * 4u);
}

static void expect_copy(u32 sx, u32 sy, u32 dx, u32 dy, u32 w, u32 h, u32 k)
{
    for (u32 y = 0; y < h; y++)
        for (u32 x = 0; x < w; x++) expect[(dy + y) * DW + dx + x] = pattern(sx + x, sy + y, k);
}

static int check_dst(const rsx_draw_backend* b, u32 dst, const char* what)
{
    memset(out, 0xEE, sizeof out);
    b->readback(b->user, dst, 0, 0, DW, DW, out, DW * 4u);
    int bad = 0;
    for (u32 i = 0; i < DW * DW; i++) {
        u32 v;
        memcpy(&v, out + (size_t)i * 4u, 4);
        if (v != expect[i]) {
            if (bad < 4) fprintf(stderr, "  %s: (%u,%u) = %08X, want %08X\n", what, i % DW, i / DW, v, expect[i]);
            bad++;
        }
    }
    return bad;
}

/* submissions-and-waits of their own that `fn` made while batching was on (8090's site count) */
static unsigned long long site_waits(const char* fn)
{
    for (u32 i = 0; i < VK_EB_SITES; i++)
        if (s_eb_sites[i].fn && !strcmp(s_eb_sites[i].fn, fn)) return s_eb_sites[i].n;
    return 0;
}

int main(void)
{
    const char* batch_env = getenv("VK_DRAW_BATCH");
    const int batch = batch_env && *batch_env == '1';
    if (rsx_vulkan_backend_init(64, 64, "copy-rect fixture") != 0) {
        fprintf(stderr, "FAIL: no Vulkan device (lavapipe)\n");
        return 1;
    }
    const rsx_draw_backend* b = &s_vk_engine_backend;
    T(b->color_copy_rect == vk_eng_color_copy_rect, "the table names the hook");
    if (batch) {
        (void)vk_eb_on();
        T(vk_eb_active() && s_eb.nslots >= 2u, "VK_DRAW_BATCH=1: batching on with two frames in flight (on %d slots %u)",
          vk_eb_active(), s_eb.nslots);
    }
    const u32 src = b->color_target_create(b->user, RSX_BE_FMT_R8G8B8A8, SW, SW, NULL, 0);
    const u32 dst = b->color_target_create(b->user, RSX_BE_FMT_R8G8B8A8, DW, DW, NULL, 0);
    T(src && dst, "two RGBA8 colour targets (%u %u)", src, dst);
    if (!src || !dst) { rsx_vulkan_backend_shutdown(); return 1; }
    fill_src(b, src, 0);
    b->color_target_write(b->user, dst, 0, 0, DW, DW, dst_px, DW * 4u);

    T(b->color_copy_rect(b->user, src, 2, 3, dst, 5, 7, 6, 4) == 1, "copy (2,3) 6x4 -> (5,7)");
    expect_copy(2, 3, 5, 7, 6, 4, 0);
    T(!check_dst(b, dst, "copy"), "destination pixels after the copy");

    /* refusals: nothing changes */
    T(b->color_copy_rect(b->user, src, 12, 12, dst, 0, 0, 6, 6) == 0, "source overrun refused");
    T(b->color_copy_rect(b->user, src, 0, 0, dst, 30, 30, 4, 4) == 0, "destination overrun refused");
    T(b->color_copy_rect(b->user, dst, 0, 0, dst, 8, 8, 4, 4) == 0, "copy onto itself refused");
    T(!check_dst(b, dst, "after refusals"), "destination unchanged by the refused copies");

    /* frames: the source rewritten, copied into the frame's own rectangle, the destination presented */
    for (u32 k = 1; k <= FRAMES; k++) {
        fill_src(b, src, k);
        const u32 dx = 1u + 7u * ((k - 1u) % 4u), dy = 12u + 5u * ((k - 1u) / 4u);
        T(b->color_copy_rect(b->user, src, 1, k, dst, dx, dy, 6, 4) == 1, "frame %u copy", k);
        expect_copy(1, k, dx, dy, 6, 4, k);
        b->present(b->user, dst);
    }
    T(!check_dst(b, dst, "frames"), "every frame's rectangle in the destination after %u frames", FRAMES);
    if (batch)
        T(site_waits("vk_eng_color_copy_rect") == 0 && site_waits("vk_op_end") == 0,
          "VK_DRAW_BATCH=1: no copy submitted and waited on its own (%llu, vk_op_end %llu)",
          site_waits("vk_eng_color_copy_rect"), site_waits("vk_op_end"));

    b->color_target_release(b->user, src);
    b->color_target_release(b->user, dst);
    rsx_vulkan_backend_shutdown();
    if (fails) { fprintf(stderr, "test_vk_copy_rect: %d failed\n", fails); return 1; }
    printf("test_vk_copy_rect: all passed (VK_DRAW_BATCH=%d)\n", batch);
    return 0;
}
