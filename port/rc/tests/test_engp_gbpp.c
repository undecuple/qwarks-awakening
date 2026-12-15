/* Host test for R&C patch 8081 (the draw engine's side of 7142): engine surfaces keep the guest colour format's bytes
 * per pixel (gbpp), and the lookups that turn guest bytes into host texels use it instead of 4: the colour window
 * (rsx_colour_window_fit through rsx_ld_window_fit: an A8R8G8B8 texture is a window only of a 4-byte surface), the 2D
 * transfer lookup (eng_surface_at: a surface holds a byte in its own bytes per pixel, the closest base is refused, not
 * passed over, when its guest pixels are not its host texels) and the present compose (a B8 surface is not placed).
 * 8054's pitch-strict base match compares pitches only (no divide by 4): nothing to change there.
 * Refuter B1/B2: the write-back helpers fail and keep a surface dirty when the read would be refused, and an
 * A8R8G8B8 texture at the base of a surface of other bytes per pixel reads the guest bytes.
 * The engine runs against the toolkit's stub backend; synthetic addresses (A4O's geometry, offsets scaled down).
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
#define FMT_ARGB8 0x148u   /* A8R8G8B8 colour, Z24S8, linear */
#define FMT_B8    0x149u   /* B8 colour (1 byte per pixel), Z24S8, linear */
#define FMT_565   0x143u   /* R5G6B5 (2 bytes) */
#define SRC  0x100000u
#define OTHER 0x700000u

static rsx_draw_backend be;
static u32 n_win, n_cp;
static u32 stub_window(void* u, u32 s, u32 x, u32 y, u32 w, u32 h)
{ (void)u; (void)s; (void)x; (void)y; (void)w; (void)h; n_win++; return stub_handle(); }
static int stub_copy_rect(void* u, u32 src, u32 sx, u32 sy, u32 dst, u32 dx, u32 dy, u32 w, u32 h)
{ (void)u; (void)src; (void)sx; (void)sy; (void)dst; (void)dx; (void)dy; (void)w; (void)h; n_cp++; return 1; }

static void up(void)
{
    be = g_stub_backend;
    be.color_window = stub_window;
    be.color_copy_rect = stub_copy_rect;
    engine_up_with(&be);
    n_win = 0; n_cp = 0;
    g_rb_n = 0;   /* readbacks of this case only (the stub records 16) */
    m(M_COLOR_TARGET, 1u);
}

/* a colour surface of `fmt` at `offset`, w x h, guest pitch `pitch`, written by a clear */
static u32 surface(u32 fmt, u32 offset, u32 w, u32 h, u32 pitch)
{
    m(M_SURFACE_FORMAT, fmt);
    m(M_COLOR_A_PITCH, pitch);
    m(M_SURFACE_CLIP_H, w << 16);
    m(M_SURFACE_CLIP_V, h << 16);
    m(M_COLOR_A_OFFSET, offset);
    m(M_CLEAR_BUFFERS, 0xF0u);
    return stub.last_created_color;
}

/* unit 0: A8R8G8B8 linear (0xA5), w x h, pitch, at `offset` in local memory; then a draw into OTHER */
static void sample(u32 offset, u32 w, u32 h, u32 pitch)
{
    m(M_SURFACE_FORMAT, FMT_ARGB8);
    m(M_COLOR_A_PITCH, 1024u);
    m(M_SURFACE_CLIP_H, 64u << 16);
    m(M_SURFACE_CLIP_V, 64u << 16);
    m(M_COLOR_A_OFFSET, OTHER);
    bind_texture_unit(RSX_LOCATION_LOCAL, offset);
    m(M_TEX_UNIT + 0x04, 1u | (2u << 4) | (0xA5u << 8) | (1u << 16));
    m(M_TEX_UNIT + 0x18, (w << 16) | h);
    m(0x1840, pitch);
    draw_triangle();
}

static int slot_of(u32 offset)
{
    for (u32 i = 0; i < g.n_surfaces; i++) if (g.surfaces[i].handle && g.surfaces[i].offset == offset) return (int)i;
    return -1;
}

int main(void)
{
    vm_base = calloc(1, GUEST_BYTES);
    ppu_vm_size = GUEST_BYTES;
    if (!vm_base) return 2;
    u32 dx = 0, dy = 0;

    /* the pure rule. A4O location 4: a 240x176 A8R8G8B8 texture at 0x1B00580 (pitch 960) inside the 960x704 B8 target
     * at 0x1AD3180 (pitch 960; 7142's verdict). By bytes it is no window of it; read as 4-byte pixels it was (16,193). */
    T(!rsx_colour_window_fit(0xA5, 0x1B00580u, 960, 240, 176, 0x1AD3180u, 960, 960, 704, 1u, &dx, &dy),
      "A4O loc-4: A8R8G8B8 texture inside the B8 960x704 pitch-960 target is no window");
    T(rsx_colour_window_fit(0xA5, 0x1B00580u, 960, 224, 176, 0x1AD3180u, 960, 240, 704, 4u, &dx, &dy) && dx == 16 &&
      dy == 193, "the same bytes in a 4-byte 240-wide surface: window at (16,193) (got %u,%u)", dx, dy);
    T(!rsx_colour_window_fit(0xA5, 0x100000u + 193u * 960u, 960, 240, 64, 0x100000u, 960, 240, 704, 1u, &dx, &dy),
      "padded B8 (240 px, pitch 960): no window");
    T(rsx_colour_window_fit(0xA5, 0x100000u + 193u * 960u, 960, 240, 64, 0x100000u, 960, 240, 704, 4u, &dx, &dy) &&
      dx == 0 && dy == 193, "4-byte control of the padded case");
    T(!rsx_colour_window_fit(0xA5, 0x100000u + 8u * 960u, 960, 120, 8, 0x100000u, 960, 480, 64, 2u, &dx, &dy),
      "R5G6B5 480 px pitch 960: no window");

    /* 1. engine: a padded B8 target (240 px, pitch 960; the host row 240 * 4 fits the pitch, so the old 4-byte rule
     *    windowed it) read as A8R8G8B8 from row 8: guest bytes, no window */
    up();
    surface(FMT_B8, SRC, 240, 704, 960);
    T(slot_of(SRC) >= 0 && g.surfaces[slot_of(SRC)].gbpp == 1u, "B8 surface keeps 1 byte per pixel");
    sample(SRC + 8u * 960u, 240, 64, 960);
    T(stub.n_draw == 1 && n_win == 0 && stub.n_texture_create == 1, "padded B8: guest bytes (windows %u uploads %d)",
      n_win, stub.n_texture_create);
    engine_down();
    /* control: the same geometry as A8R8G8B8 is a window */
    up();
    surface(FMT_ARGB8, SRC, 240, 704, 960);
    sample(SRC + 8u * 960u, 240, 64, 960);
    T(n_win == 1, "A8R8G8B8 control: window (%u)", n_win);
    engine_down();

    /* 2. engine, A4O loc-4 geometry: 960x704 B8 pitch 960 at SRC, the 240x176 texture 0x2D400 past it */
    up();
    surface(FMT_B8, SRC, 960, 704, 960);
    sample(SRC + 0x2D400u, 240, 176, 960);
    T(n_win == 0 && stub.n_texture_create == 1, "A4O B8 960x704 pitch 960: guest bytes (windows %u)", n_win);
    engine_down();

    /* 3. transfers: a 2D transfer into a B8 target keeps the guest bytes (its pixels are not 4-byte texels) */
    up();
    const u32 b8 = surface(FMT_B8, SRC, 240, 704, 960);
    const int before = g_written.n;
    rsx_draw_engine_guest_wrote(RSX_LOCATION_LOCAL, SRC + 8u * 960u, 960u, 16u, 2u);
    T(g_written.n == before, "transfer into a B8 target: not pushed into its RGBA8 image (%d)", g_written.n - before);
    (void)b8;
    engine_down();
    /* a B8 surface beside an A8R8G8B8 one in the same pitch: the byte at column 400 is the A8R8G8B8 one's (its row is
     * 800 bytes); the B8 surface at column 200 holds only 100 bytes, so it is no candidate even with the closer base */
    up();
    const u32 argb = surface(FMT_ARGB8, SRC, 200, 64, 960);
    surface(FMT_B8, SRC + 200u, 100, 64, 960);
    const int before2 = g_written.n;
    rsx_draw_engine_guest_wrote(RSX_LOCATION_LOCAL, SRC + 10u * 960u + 400u, 960u, 4u, 1u);
    T(g_written.n == before2 + 1 && g_written.surface == argb && g_written.x == 100 && g_written.y == 10,
      "transfer at column 400 lands in the A8R8G8B8 surface at (100,10) (n %d surface %u/%u at %u,%u)",
      g_written.n - before2, g_written.surface, argb, g_written.x, g_written.y);
    engine_down();

    /* 4. the present compose places only 4-byte surfaces: a B8 target declared under y = 8 inside the display buffer
     *    (1280 px, pitch 5120) is not copied in */
    up();
    rsx_draw_engine_set_display_buffer(0, RSX_LOCATION_LOCAL, SRC, 5120, 1280, 720);
    surface(FMT_ARGB8, SRC, 1280, 720, 5120);
    m(M_WINDOW_OFFSET, 8u << 16);
    surface(FMT_B8, SRC, 1280, 704, 5120);
    m(M_WINDOW_OFFSET, 0);
    rsx_draw_engine_present_buffer(0);
    {
        const char* e = getenv("LD_WINOFF");
        const int on = !(e && e[0] == '0');
        T(!on || (slot_of(SRC + 8u * 5120u) >= 0 && n_cp == 0), "B8 inside the buffer: not composed (copies %u)", n_cp);
    }
    engine_down();

    /* 5. the write-back helpers (refuter B1, probe P2): a padded B8 target (240 px, pitch 960) cannot be stored as
     *    4-byte pixels (the read refuses it), so they report failure and the surface stays dirty; A8R8G8B8 control */
    up();
    surface(FMT_B8, SRC, 240, 64, 960);
    {
        const int sl = slot_of(SRC), rb0 = g_rb_n;
        g.surfaces[sl].guest_dirty = 1;
        T(eng_surface_to_guest((u32)sl) == 0 && g_rb_n == rb0 && g.surfaces[sl].guest_dirty,
          "padded B8: eng_surface_to_guest fails, keeps it dirty (readbacks %d dirty %d)", g_rb_n - rb0,
          g.surfaces[sl].guest_dirty);
#ifdef __linux__
        T(eng_surface_writeback((u32)sl) == 0 && g_rb_n == rb0 && g.surfaces[sl].guest_dirty,
          "padded B8: eng_surface_writeback fails, keeps it dirty (readbacks %d dirty %d)", g_rb_n - rb0,
          g.surfaces[sl].guest_dirty);
#endif
    }
    engine_down();
    up();
    surface(FMT_ARGB8, SRC, 240, 64, 960);
    {
        const int sl = slot_of(SRC), rb0 = g_rb_n;
        g.surfaces[sl].guest_dirty = 1;
        T(eng_surface_to_guest((u32)sl) == 1 && g_rb_n == rb0 + 1 && !g.surfaces[sl].guest_dirty,
          "A8R8G8B8 control: stored (readbacks %d)", g_rb_n - rb0);
    }
    engine_down();

    /* 6. refuter B2: an A8R8G8B8 texture at the base of a same-pitch B8 target reads the bytes (one texel = 4 B8
     *    pixels), not the host image's texel (x, y); A8R8G8B8 control binds the surface */
    up();
    const u32 hb8 = surface(FMT_B8, SRC, 960, 64, 960);
    sample(SRC, 240, 64, 960);
    T(stub.n_texture_create == 1 && stub.bound_tex[0] != hb8, "A8R8G8B8 at a B8 base: guest bytes (uploads %d, bound %u,"
      " surface %u)", stub.n_texture_create, stub.bound_tex[0], hb8);
    engine_down();
    up();
    surface(FMT_ARGB8, SRC, 240, 64, 960);
    sample(SRC, 240, 64, 960);
    T(stub.n_texture_create == 0, "A8R8G8B8 control at the base: the surface (uploads %d)", stub.n_texture_create);
    engine_down();

    if (fails) { fprintf(stderr, "test_engp_gbpp: %d failed\n", fails); return 1; }
    printf("test_engp_gbpp: all passed\n");
    return 0;
}
