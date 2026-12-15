/* Host test for R&C patch 8061 (rsx_colour_window.h and rsx_draw_engine.c's colour windows): an A8R8G8B8 linear
 * texture whose rows start inside a live RGBA8 colour surface (not at its base), same pitch, wholly inside it, is bound
 * to a backend copy of that rectangle (rsx_draw_backend.color_window), cached and copied again only after the surface
 * was written (draw, clear or guest write); a window that wraps past the pitch or runs past the surface, another pitch,
 * a swizzled texture or a backend without the hook read guest bytes as before (7129's window rules). The engine runs
 * against the toolkit's own stub backend (libs/video/tests/test_rsx_draw_engine.c); synthetic addresses only.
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

static rsx_draw_backend be;
static u32 n_win, win_src, win_x, win_y, win_w, win_h, win_last;
static u32 src_surface;

static u32 stub_window(void* u, u32 s, u32 x, u32 y, u32 w, u32 h)
{
    (void)u;
    n_win++;
    win_src = s; win_x = x; win_y = y; win_w = w; win_h = h;
    return win_last = stub_handle();
}

#define SRC   0x40000u   /* the 256x256 RGBA8 surface (pitch 1024) the windows read */
#define OTHER 0x90000u   /* the target the sampling draws write */

static void up(int with_hook)
{
    be = g_stub_backend;
    be.color_window = with_hook ? stub_window : NULL;
    engine_up_with(&be);
    n_win = 0; win_last = 0;
    m(M_SURFACE_FORMAT, 0x148u);          /* A8R8G8B8 colour, Z24S8, linear */
    m(M_COLOR_A_PITCH, 1024u);
    m(M_CLEAR_BUFFERS, 0xF0u);            /* a colour write into SRC */
    src_surface = stub.last_created_color;
    m(M_COLOR_A_OFFSET, OTHER);
}

/* unit 0: `fmt` (0xA5 = A8R8G8B8 LN), w x h, pitch, at `offset` in local memory */
static void tex(u32 offset, u32 fmt, u32 w, u32 h, u32 pitch)
{
    bind_texture_unit(RSX_LOCATION_LOCAL, offset);
    m(M_TEX_UNIT + 0x04, 1u | (2u << 4) | (fmt << 8) | (1u << 16));
    m(M_TEX_UNIT + 0x18, (w << 16) | h);
    m(0x1840, pitch);
}

/* a texture that must not take a window: the guest bytes are uploaded */
static void refused(u32 offset, u32 fmt, u32 w, u32 h, u32 pitch, const char* what)
{
    up(1);
    tex(offset, fmt, w, h, pitch);
    draw_triangle();
    T(stub.n_draw == 1 && n_win == 0 && stub.n_texture_create == 1, "%s: guest bytes (draws %d windows %u uploads %d)",
      what, stub.n_draw, n_win, stub.n_texture_create);
    engine_down();
}

int main(void)
{
    vm_base = calloc(1, GUEST_BYTES);
    ppu_vm_size = GUEST_BYTES;
    if (!vm_base) return 2;
    u32 dx, dy;

    /* the pure rule */
    T(rsx_colour_window_fit(0xA5, 0x2000, 1024, 128, 64, 0, 1024, 256, 256, 4u, &dx, &dy) && dx == 0 && dy == 8,
      "row 8 of a pitch-1024 surface");
    T(rsx_colour_window_fit(0xE5, 0x2100, 1024, 128, 64, 0, 1024, 256, 256, 4u, &dx, &dy) && dx == 64 && dy == 8,
      "UN bit ignored, x 64");
    T(!rsx_colour_window_fit(0xA5, 0x0000, 1024, 128, 64, 0, 1024, 256, 256, 4u, &dx, &dy), "base offset: not a window");
    T(rsx_colour_window_fit(0xA5, 0x2000, 1024, 128, 64, 0, 0, 256, 256, 4u, &dx, &dy), "surface pitch 0 = w*4");
    T(!rsx_colour_window_fit(0xA5, 0x2000, 1024, 128, 64, 0, 960, 256, 256, 4u, &dx, &dy), "host row wider than pitch");
    /* 7005's ToD case: a 1280x704 read at row 8 of a 1280x704 surface runs 8 rows past it (7129 refuses it) */
    T(!rsx_colour_window_fit(0xA5, 0xA000, 5120, 1280, 704, 0, 5120, 1280, 704, 4u, &dx, &dy), "ToD row-8 full read");
    T(rsx_colour_window_fit(0xA5, 0xA000, 5120, 1280, 696, 0, 5120, 1280, 704, 4u, &dx, &dy), "ToD row-8, 696 rows fit");

    /* 1. a window: one copy of the rectangle, bound, nothing uploaded */
    up(1);
    tex(SRC + 8u * 1024u, 0xA5, 128, 64, 1024);
    draw_triangle();
    T(stub.n_draw == 1 && n_win == 1, "window copied once (draws %d windows %u)", stub.n_draw, n_win);
    T(win_src == src_surface && win_x == 0 && win_y == 8 && win_w == 128 && win_h == 64,
      "rect of surface %u: %u,%u %ux%u (want %u: 0,8 128x64)", win_src, win_x, win_y, win_w, win_h, src_surface);
    T(stub.bound_tex[0] == win_last && stub.n_texture_create == 0, "the copy is bound, no guest upload");
    const u32 first = win_last;
    /* 2. no write since: the same copy */
    draw_triangle();
    T(n_win == 1 && stub.bound_tex[0] == first, "unchanged surface: cached window");
    /* 3. a clear of the source: copied again, the old copy released */
    m(M_COLOR_A_OFFSET, SRC);
    m(M_CLEAR_BUFFERS, 0xF0u);
    m(M_COLOR_A_OFFSET, OTHER);
    draw_triangle();
    T(n_win == 2 && stub.bound_tex[0] == win_last && !stub.alive[first], "written surface: new copy, old released");
    /* 4. a guest write into the source (NV3089 into a live surface): copied again */
    const u32 second = win_last;
    rsx_draw_engine_guest_wrote(RSX_LOCATION_LOCAL, SRC + 16u * 1024u, 1024u, 4u, 1u);
    draw_triangle();
    T(n_win == 3 && !stub.alive[second], "guest write: new copy (windows %u)", n_win);
    /* 5. x inside the row */
    tex(SRC + 8u * 1024u + 64u * 4u, 0xA5, 128, 64, 1024);
    draw_triangle();
    T(n_win == 4 && win_x == 64 && win_y == 8, "x offset 64 (got %u,%u)", win_x, win_y);
    /* 6. LRU: ten windows of other rows, eight kept; the oldest goes */
    const u32 before = n_win;
    u32 h[10];
    for (u32 i = 0; i < 10; i++) {
        tex(SRC + (20u + i) * 1024u, 0xA5, 64, 16, 1024);
        draw_triangle();
        h[i] = win_last;
    }
    T(n_win == before + 10, "ten new windows copied (%u)", n_win - before);
    T(stub.alive[h[9]] && stub.alive[h[2]] && !stub.alive[h[0]] && !stub.alive[h[1]], "eight kept, LRU released");
    engine_down();
    T(!stub.alive[h[9]] && !stub.alive[h[5]], "shutdown releases the windows");

    /* 7. what keeps the old path (7129's window rules and the format) */
    refused(SRC + 8u * 1024u + 200u * 4u, 0xA5, 128, 64, 1024, "wraps past the pitch");
    refused(SRC + 200u * 1024u, 0xA5, 128, 64, 1024, "runs past the surface");
    refused(SRC + 8u * 1024u, 0xA5, 256, 256, 1024, "full-size read from row 8");
    refused(SRC + 8u * 1024u, 0xA5, 128, 64, 2048, "another pitch");
    refused(SRC + 8u * 1024u, 0x85, 128, 64, 1024, "swizzled");
    refused(SRC + 8u * 1024u + 2u, 0xA5, 128, 64, 1024, "not on a texel");
    refused(SRC + 8u * 1024u, 0xA1, 128, 64, 1024, "B8 is not A8R8G8B8");
    /* 8. a backend without the hook */
    up(0);
    tex(SRC + 8u * 1024u, 0xA5, 128, 64, 1024);
    draw_triangle();
    T(stub.n_draw == 1 && stub.n_texture_create == 1, "no color_window: guest bytes as before");
    engine_down();
    /* 9. at the base offset the surface itself is bound, as before (no window) */
    up(1);
    tex(SRC, 0xA5, 256, 256, 1024);
    draw_triangle();
    T(n_win == 0 && stub.bound_tex[0] == src_surface, "base offset binds the surface");
    engine_down();

    if (fails) { fprintf(stderr, "test_engp_cwin: %d failed\n", fails); return 1; }
    printf("test_engp_cwin: all passed\n");
    return 0;
}
