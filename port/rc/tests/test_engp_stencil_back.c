/* Host test for R&C patch 8057 (rsx_draw_engine.c rsx_draw_engine_decode_render_state and
 * rsx_draw_engine_hash_render_state): with two-sided stencil on, the back face takes its own read and write masks
 * (SET_BACK_STENCIL_FUNC_MASK 0x0358, SET_BACK_STENCIL_MASK 0x034C) and they are pipeline identity; with it off the
 * back masks are the front ones, so a one-sided state decodes and keys the same whatever the back registers hold.
 * (The back REFERENCE, 0x0354, is dynamic state: set_stencil_ref_back, recorded per draw by the Vulkan backend.)
 * engp-sources: rsx_draw_engine.c rsx_dispatch.c rsx_vertex_compact.c rsx_vertex_fetch.c rsx_texture_layout.c
 * engp-sources: rsx_vp_decompiler.c rsx_fp_decompiler.c rsx_tiling.c */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rsx_draw_engine.h"
#include "rsx_dispatch.h"

/* The engine's links to the guest (cellGcmSys, the PPU VM), never reached by the render-state decode. */
static uint8_t ram[4096];
uint8_t* vm_base = ram;
uint32_t ppu_vm_size = sizeof ram;
uint32_t cellGcmResolveIO(uint32_t offset) { return offset < sizeof ram ? offset : 0; }
uint32_t cellGcmResolveLocated(int local, uint32_t offset) { return local ? 0 : cellGcmResolveIO(offset); }
void cellGcm_replay_display_buffers_to_engine(void) {}

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)

static void setreg(rsx_dispatch* r, uint32_t method, uint32_t v) { r->regs[(method & 0xFFFFCu) >> 2] = v; }

int main(void)
{
    rsx_dispatch* r = calloc(1, sizeof *r);
    if (!r) return 2;
    setreg(r, 0x0328, 1);          /* STENCIL_TEST_ENABLE */
    setreg(r, 0x032C, 0xF0);       /* STENCIL_MASK (front write) */
    setreg(r, 0x0338, 0x0F);       /* STENCIL_FUNC_MASK (front read) */
    setreg(r, 0x034C, 0x3C);       /* BACK_STENCIL_MASK */
    setreg(r, 0x0358, 0xC3);       /* BACK_STENCIL_FUNC_MASK */
    rsx_be_render_state rs;

    setreg(r, 0x0348, 1);          /* TWO_SIDED_STENCIL */
    memset(&rs, 0, sizeof rs);
    rsx_draw_engine_decode_render_state(r, &rs);
    CHECK(rs.stencil_two_sided == 1, "two-sided decoded");
    CHECK(rs.s_func_mask == 0x0F && rs.s_write_mask == 0xF0, "front masks %02X/%02X", rs.s_func_mask, rs.s_write_mask);
    CHECK(rs.bs_func_mask == 0xC3 && rs.bs_write_mask == 0x3C, "back masks %02X/%02X", rs.bs_func_mask, rs.bs_write_mask);
    const uint64_t k_two = rsx_draw_engine_hash_render_state(&rs, 1469598103934665603ull);
    setreg(r, 0x0358, 0xC7);
    rsx_draw_engine_decode_render_state(r, &rs);
    CHECK(rsx_draw_engine_hash_render_state(&rs, 1469598103934665603ull) != k_two, "a back read mask change is a new key");

    setreg(r, 0x0348, 0);          /* one-sided */
    rsx_draw_engine_decode_render_state(r, &rs);
    CHECK(rs.bs_func_mask == 0x0F && rs.bs_write_mask == 0xF0, "one-sided: back masks = front (%02X/%02X)",
          rs.bs_func_mask, rs.bs_write_mask);
    const uint64_t k_one = rsx_draw_engine_hash_render_state(&rs, 1469598103934665603ull);
    setreg(r, 0x034C, 0x00);
    setreg(r, 0x0358, 0x00);
    rsx_draw_engine_decode_render_state(r, &rs);
    CHECK(rsx_draw_engine_hash_render_state(&rs, 1469598103934665603ull) == k_one,
          "one-sided: the back registers are not identity");
    free(r);
    if (fails) { fprintf(stderr, "test_engp_stencil_back: %d failed\n", fails); return 1; }
    printf("test_engp_stencil_back: all passed\n");
    return 0;
}
