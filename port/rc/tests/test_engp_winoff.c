/* Host test for R&C patch 8080 (the draw engine's side of 7141): NV4097_SET_WINDOW_OFFSET moves the engine's colour and
 * zeta addresses (rsx_dsp_get_surface_shifted_ctx; the clear context for CLEAR_SURFACE), each surface keeps a content
 * serial (draw, clear, guest transfer, compose) and a winoff flag, and the present composes the surfaces inside a
 * display buffer through rsx_present_compose_select and the backend's color_copy_rect. Runs twice (run_eng_winoff_test.sh):
 * default and LD_WINOFF=0 (raw addresses, no compose: the engine as before 8080). The engine runs against the
 * toolkit's stub backend (libs/video/tests/test_rsx_draw_engine.c) plus a recording copy hook; synthetic addresses.
 * engp-sources: rsx_dispatch.c rsx_vertex_compact.c rsx_texture_layout.c rsx_vp_decompiler.c rsx_fp_decompiler.c */
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#endif
#define main engine_tests_main
#include "tests/test_rsx_draw_engine.c"
#undef main
#include "rsx_draw_engine.c"
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

static int fails;
#define T(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)

#define M_WINDOW_OFFSET 0x02B8
#define BUF   0x100000u            /* display buffer 0: 1280x720 A8R8G8B8, pitch 5120, local */
#define PITCH 5120u
#define ZETA  0x500000u
#define ROW8  (BUF + 8u * PITCH)   /* ToD's resolve: row 8 of the buffer (0xA000 past its base) */

static rsx_draw_backend be;
#define NCOPY 16
static struct { u32 src, sx, sy, dst, dx, dy, w, h; } cp[NCOPY];
static int n_cp;

static int stub_copy_rect(void* u, u32 src, u32 sx, u32 sy, u32 dst, u32 dx, u32 dy, u32 w, u32 h)
{
    (void)u;
    if (n_cp < NCOPY) {
        cp[n_cp].src = src; cp[n_cp].sx = sx; cp[n_cp].sy = sy; cp[n_cp].dst = dst;
        cp[n_cp].dx = dx; cp[n_cp].dy = dy; cp[n_cp].w = w; cp[n_cp].h = h;
    }
    n_cp++;
    return 1;
}

static int on;   /* LD_WINOFF not 0 */

static void up(int with_hook)
{
    be = g_stub_backend;
    be.color_copy_rect = with_hook ? stub_copy_rect : NULL;
    engine_up_with(&be);
    n_cp = 0;
    presented_surface = 0;
    rsx_draw_engine_set_display_buffer(0, RSX_LOCATION_LOCAL, BUF, PITCH, 1280, 720);
    m(M_SURFACE_FORMAT, 0x148u);          /* A8R8G8B8 colour, Z24S8, linear */
    m(M_COLOR_A_PITCH, PITCH);
    m(M_COLOR_TARGET, 1u);                /* target A (RT_ENABLE 1): the target a window offset moves */
    m(M_CONTEXT_DMA_ZETA, DMA_LOCAL);
    m(M_ZETA_OFFSET, ZETA);
    m(M_ZETA_PITCH, PITCH);
}

static void target(u32 offset, u32 w, u32 h, u32 winoff)
{
    m(M_SURFACE_CLIP_H, w << 16);
    m(M_SURFACE_CLIP_V, h << 16);
    m(M_COLOR_A_OFFSET, offset);
    m(M_WINDOW_OFFSET, winoff);
}

static int surf_at(u32 offset)
{
    for (u32 i = 0; i < g.n_surfaces; i++)
        if (g.surfaces[i].handle && g.surfaces[i].offset == offset) return (int)i;
    return -1;
}
static u32 handle_at(u32 offset) { const int i = surf_at(offset); return i < 0 ? 0u : g.surfaces[i].handle; }

static int zeta_at(u32 offset)
{
    for (u32 i = 0; i < g.n_zdepths; i++)
        if (g.zdepths[i].handle && g.zdepths[i].offset == offset) return (int)i;
    return -1;
}

static void flip(void) { rsx_draw_engine_present_buffer(0); }

int main(void)
{
    vm_base = calloc(1, GUEST_BYTES);
    ppu_vm_size = GUEST_BYTES;
    if (!vm_base) return 2;
    { const char* e = getenv("LD_WINOFF"); on = !(e && e[0] == '0'); }

    /* 1. ToD-like: the 1280x720 buffer cleared at its base, then the 1280x704 resolve declared at COLOR_OFFSET BUF with
     *    window offset y = 8 (it lands at row 8); the flip shows the buffer with the resolve at rows 8..711. */
    up(1);
    target(BUF, 1280, 720, 0);
    m(M_CLEAR_BUFFERS, 0xF0u);
    const u32 base = handle_at(BUF);
    T(base && stub.n_color_create == 1, "the buffer surface at the base");
    target(BUF, 1280, 704, 8u << 16);
    draw_triangle();
    if (on) {
        const int r = surf_at(ROW8);
        T(r >= 0 && g.surfaces[r].w == 1280 && g.surfaces[r].h == 704 && g.surfaces[r].winoff == 1,
          "the row-8 draw has its own 1280x704 surface at BUF + 0xA000, flagged winoff");
        T(r >= 0 && stub.bound_rt[0] == g.surfaces[r].handle, "the draw renders into it");
        flip();
        T(n_cp == 1 && r >= 0 && cp[0].src == g.surfaces[r].handle && cp[0].dst == base && cp[0].sx == 0 && cp[0].sy == 0 &&
          cp[0].dx == 0 && cp[0].dy == 8 && cp[0].w == 1280 && cp[0].h == 704,
          "compose: one copy of the resolve to (0,8) 1280x704 of the base (copies %d: %u -> %u at %u,%u %ux%u)", n_cp,
          cp[0].src, cp[0].dst, cp[0].dx, cp[0].dy, cp[0].w, cp[0].h);
        T(presented_surface == base, "the composed base surface is presented (%u, base %u)", presented_surface, base);
        /* 2. a re-flip with nothing written since: the base is the newest, no copy */
        flip();
        T(n_cp == 1 && presented_surface == base, "re-flip: no new copy (%d)", n_cp);
        /* 3. a new resolve, then a write at the base (a HUD, unshifted) after it: the base is newest, presented alone.
         *    KNOWN OPEN ITEM, not the intended behaviour (7141's D3, refuter A2 on 8080): on the RSX that HUD lands on
         *    this frame's resolve; here the shifted surface reaches the base only at a flip that composes, so this
         *    presents the last composite under the HUD. Pinned so a change is seen; the GPU run decides whether ToD
         *    does this, and the fix would compose newer shifted surfaces into the base before the base is bound. */
        draw_triangle();
        target(BUF, 1280, 720, 0);
        draw_triangle();
        flip();
        T(n_cp == 1 && presented_surface == base, "base written last: no compose (%d)", n_cp);
        /* 4. a guest transfer into the base counts as a content write (8080's content serial) */
        target(BUF, 1280, 704, 8u << 16);
        draw_triangle();
        rsx_draw_engine_guest_wrote(RSX_LOCATION_LOCAL, BUF + 4u * PITCH, PITCH, 16u, 2u);
        flip();
        T(n_cp == 1 && presented_surface == base, "transfer into the base after the resolve: no compose (%d)", n_cp);
        /* 5. the composed base is a colour write: its serial passes the resolve's */
        draw_triangle();
        flip();
        T(n_cp == 2 && g.surfaces[surf_at(BUF)].color_serial > g.surfaces[surf_at(ROW8)].color_serial,
          "compose bumps the base's colour serial (windows of the buffer recopy)");
        /* 6. a fully colour-masked draw under y = 8 still lands on the shifted surface (7141 ) */
        m(M_COLOR_MASK, 0u);
        draw_triangle();
        T(stub.bound_rt[0] == handle_at(ROW8), "masked draw binds the shifted surface");
        m(M_COLOR_MASK, 0x01010101u);
    } else {
        T(surf_at(ROW8) < 0 && stub.n_color_create == 1 && stub.bound_rt[0] == base,
          "LD_WINOFF=0: the draw reuses the base surface (raw address)");
        flip();
        T(n_cp == 0 && presented_surface == base, "LD_WINOFF=0: no compose, base presented");
    }
    engine_down();

    /* 7. a depth clear under y = 8 with the depth test off clears the moved zeta (the clear context, 7141 ) */
    up(1);
    target(BUF, 1280, 704, 8u << 16);
    m(M_DEPTH_TEST, 0u);
    m(M_CLEAR_BUFFERS, 0x03u);
    T(zeta_at(on ? ZETA + 8u * PITCH : ZETA) >= 0, "depth clear: zeta at %s", on ? "ZETA + 8 rows" : "ZETA (raw)");
    T(zeta_at(on ? ZETA : ZETA + 8u * PITCH) < 0, "depth clear: no zeta at the other address");
    /* and a draw with the depth test off leaves the zeta unmoved (depth not in use) */
    m(M_DEPTH_WRITE, 0u);
    draw_triangle();
    T(zeta_at(ZETA) >= 0 && stub.bound_depth == g.zdepths[zeta_at(ZETA)].handle,
      "depth unused: the draw binds the unmoved zeta");
    engine_down();

    /* 8. nothing at the base: the compose creates the buffer surface and copies into it */
    up(1);
    target(BUF, 1280, 704, 8u << 16);
    draw_triangle();
    flip();
    if (on) {
        const u32 dst = handle_at(BUF);
        T(dst && stub.n_color_create == 2 && stub.color_w == 1280 && stub.color_h == 720, "buffer surface created");
        T(n_cp == 1 && cp[0].dst == dst && cp[0].dy == 8 && presented_surface == dst, "composed into it, presented");
    } else {
        T(n_cp == 0 && handle_at(ROW8) == 0, "LD_WINOFF=0: no shifted surface, no compose");
    }
    engine_down();

    /* 9. a smaller surface at the base (1280x704, written before the resolve) is grown to the buffer in place: its
     *    content first (oldest), then the resolve; the old image released */
    up(1);
    target(BUF, 1280, 704, 0);
    m(M_CLEAR_BUFFERS, 0xF0u);
    const u32 small = handle_at(BUF);
    target(BUF, 1280, 704, 8u << 16);
    draw_triangle();
    flip();
    if (on) {
        const u32 grown = handle_at(BUF);
        T(grown && grown != small && !stub.alive[small], "base grown: new image, old released");
        T(surf_at(BUF) >= 0 && g.surfaces[surf_at(BUF)].w == 1280 && g.surfaces[surf_at(BUF)].h == 720, "grown to 1280x720");
        T(n_cp == 2 && cp[0].src == small && cp[0].dst == grown && cp[0].dy == 0 && cp[0].h == 704 &&
          cp[1].src == handle_at(ROW8) && cp[1].dst == grown && cp[1].dy == 8,
          "old base content first at (0,0), then the resolve at (0,8) (copies %d)", n_cp);
        T(presented_surface == grown, "grown surface presented");
    }
    engine_down();

    /* 10. a written surface at the base that cannot be placed (another pitch) keeps the old choice */
    up(1);
    m(M_COLOR_A_PITCH, 4096u);
    target(BUF, 1024, 720, 0);
    m(M_CLEAR_BUFFERS, 0xF0u);
    const u32 other = handle_at(BUF);
    m(M_COLOR_A_PITCH, PITCH);
    target(BUF, 1280, 704, 8u << 16);
    draw_triangle();
    flip();
    T(n_cp == 0 && (!on || (presented_surface == other && stub.alive[other])),
      "unplaceable written base: presented as before");
    engine_down();

    /* 11. a backend without the copy hook keeps raw addresses */
    up(0);
    target(BUF, 1280, 704, 8u << 16);
    draw_triangle();
    T(handle_at(ROW8) == 0 && handle_at(BUF) != 0, "no color_copy_rect: raw address");
    engine_down();

#ifdef __linux__
    /* 12. refuter A1: a guest transfer into an FP32 (F_X32) surface bumps its content serial too, as the RGBA8 path */
    up(1);
    m(M_SURFACE_FORMAT, 0x14Du);          /* F_X32 colour, Z24S8, linear */
    target(0x600000u, 64, 64, 0);
    m(M_CLEAR_BUFFERS, 0xF0u);
    {
        const int sl = surf_at(0x600000u);
        const u64 c0 = sl >= 0 ? g.surfaces[sl].content_serial : 0u;
        rsx_draw_engine_guest_wrote(RSX_LOCATION_LOCAL, 0x600000u + PITCH, PITCH, 4u, 2u);
        T(sl >= 0 && eng_fp32_bpp(g.surfaces[sl].fmt) && g.surfaces[sl].content_serial > c0,
          "FP32 transfer: content serial bumped (%llu -> %llu)", (unsigned long long)c0,
          sl >= 0 ? (unsigned long long)g.surfaces[sl].content_serial : 0ull);
    }
    engine_down();
#endif

    if (fails) { fprintf(stderr, "test_engp_winoff: %d failed (LD_WINOFF %s)\n", fails, on ? "on" : "0"); return 1; }
    printf("test_engp_winoff: all passed (LD_WINOFF %s)\n", on ? "on" : "0");
    return 0;
}
