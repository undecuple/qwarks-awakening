/* Host test for R&C patch 8082 (the draw engine's side of 7134, with 7142's bytes rule): an A8R8G8B8 linear texture
 * whose rows span several same-pitch colour surfaces is assembled per row from the newest writer of each row (colour
 * bands copied through color_copy_rect, guest rows uploaded through color_target_write; a newer zeta over a row leaves
 * it to guest memory), cached until a source is written again. A4O location 1's geometry: a 480x352 texture at pitch
 * 1920 starting at row 128 of a 480x352 surface B, its last 128 rows the first rows of the next surface D. Refuter
 * cases (probes P1/P3): a newer colour surface of another pitch is a writer (its rows from guest memory, stored first;
 * at the texture's base 8054 stores it); guest rows rewritten inside a frame are uploaded again; more writers than
 * TG_MAX_SRC decline the gather instead of dropping one. Refuter 2: a newer surface stored alone is never overwritten by
 * an older dirty one at the gather's store (P4); a range store orders by content serial (a transfer newer than a zeta
 * over the same bytes stays in guest memory); the forced stores are counted. Runs
 * default and PS3RECOMP_ENG_TEX_GATHER=0 (old path: guest bytes). The engine runs against the toolkit's stub backend;
 * synthetic addresses.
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

#define FMT_ARGB8 0x148u
#define FMT_B8    0x149u
#define PITCH 1920u                     /* 480 px */
#define OB    0x100000u                 /* the half-res post surface B, 480x352 */
#define OD    (OB + 352u * PITCH)       /* the next one, D, right after B's rows */
#define OC    (OB + 128u * PITCH)       /* the texture C: B rows 128-351, then D rows 0-127 */
#define OTHER 0x700000u
#define ZETA  (OC + 300u * PITCH)       /* a depth buffer over C's rows 300.. */

static rsx_draw_backend be;
#define NCOPY 32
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

static void up(int hook)
{
    be = g_stub_backend;
    be.color_copy_rect = hook ? stub_copy_rect : NULL;
    engine_up_with(&be);
    n_cp = 0;
    g_rb_n = 0;   /* readbacks of this case only (the stub records 16) */
    m(M_COLOR_TARGET, 1u);
}

static u32 surface(u32 fmt, u32 offset, u32 w, u32 h, u32 pitch)
{
    m(M_SURFACE_FORMAT, fmt);
    m(M_COLOR_A_PITCH, pitch);
    m(M_SURFACE_CLIP_H, w << 16);
    m(M_SURFACE_CLIP_V, h << 16);
    m(M_COLOR_A_OFFSET, offset);
    m(M_CLEAR_BUFFERS, 0xF0u);
    for (u32 i = 0; i < g.n_surfaces; i++) if (g.surfaces[i].offset == offset) return g.surfaces[i].handle;
    return 0;
}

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

int main(void)
{
    vm_base = calloc(1, GUEST_BYTES);
    ppu_vm_size = GUEST_BYTES;
    if (!vm_base) return 2;
    const char* e = getenv("PS3RECOMP_ENG_TEX_GATHER");
    const int on = !(e && e[0] == '0');

    /* 1. A4O location 1: C gathered from B (rows 0-223 = B rows 128-351) and D (rows 224-351 = D rows 0-127) */
    up(1);
    const u32 hb = surface(FMT_ARGB8, OB, 480, 352, PITCH);
    const u32 hd = surface(FMT_ARGB8, OD, 480, 352, PITCH);
    const int tex_before = stub.n_texture_create;
    sample(OC, 480, 352, PITCH);
    if (on) {
        T(n_cp == 2 && cp[0].src == hb && cp[0].sx == 0 && cp[0].sy == 128 && cp[0].dy == 0 && cp[0].h == 224 &&
          cp[0].w == 480 && cp[1].src == hd && cp[1].sy == 0 && cp[1].dy == 224 && cp[1].h == 128 && cp[0].dst == cp[1].dst,
          "two bands: B rows 128.. to 0..223, D rows 0.. to 224..351 (copies %d: %u y%u->%u %u rows; %u y%u->%u %u rows)",
          n_cp, cp[0].src, cp[0].sy, cp[0].dy, cp[0].h, cp[1].src, cp[1].sy, cp[1].dy, cp[1].h);
        T(stub.bound_tex[0] == cp[0].dst && stub.n_texture_create == tex_before, "the gathered target is bound, no upload");
        const u32 gathered = cp[0].dst;
        /* 2. nothing written since: the cached gather */
        sample(OC, 480, 352, PITCH);
        T(n_cp == 2 && stub.bound_tex[0] == gathered, "unchanged sources: cached (copies %d)", n_cp);
        /* 3. D written again: rebuilt into the same target */
        surface(FMT_ARGB8, OD, 480, 352, PITCH);
        sample(OC, 480, 352, PITCH);
        T(n_cp == 4 && cp[2].src == hb && cp[3].src == hd && cp[3].dst == gathered, "D rewritten: gathered again (%d)", n_cp);
        /* 4. a newer depth buffer over rows 300..351 (pitch 1920): those rows come from guest memory */
        m(M_CONTEXT_DMA_ZETA, DMA_LOCAL);
        m(M_ZETA_OFFSET, ZETA);
        m(M_ZETA_PITCH, PITCH);
        m(M_SURFACE_CLIP_H, 480u << 16);
        m(M_SURFACE_CLIP_V, 64u << 16);
        m(M_COLOR_A_OFFSET, OTHER);
        m(M_CLEAR_BUFFERS, 0x03u);
        const int w0 = g_written.n;
        sample(OC, 480, 352, PITCH);
        T(n_cp == 6 && cp[5].src == hd && cp[5].dy == 224 && cp[5].h == 76, "D serves rows 224..299 only (%d: %u rows)",
          n_cp, cp[5].h);
        T(g_written.n == w0 + 1 && g_written.surface == gathered && g_written.y == 300 && g_written.h == 52 &&
          g_written.w == 480, "rows 300..351 uploaded from guest memory (%d writes, y %u h %u)", g_written.n - w0,
          g_written.y, g_written.h);
    } else {
        T(n_cp == 0 && stub.n_texture_create == tex_before + 1, "PS3RECOMP_ENG_TEX_GATHER=0: guest bytes");
    }
    engine_down();

    /* 5. 7142's rule: D is a B8 target (1 byte per pixel): no source, its rows come from guest memory */
    up(1);
    const u32 hb2 = surface(FMT_ARGB8, OB, 480, 352, PITCH);
    surface(FMT_B8, OD, 480, 352, PITCH);
    const int w1 = g_written.n;
    sample(OC, 480, 352, PITCH);
    if (on)
        T(n_cp == 1 && cp[0].src == hb2 && cp[0].h == 224 && g_written.n == w1 + 1 && g_written.y == 224 &&
          g_written.h == 128, "B8 D is no source: B band + guest rows 224.. (copies %d, writes %d)", n_cp,
          g_written.n - w1);
    engine_down();

    /* 6. one surface holds every row (the colour window's case, not a gather) and a backend without the hook */
    up(1);
    surface(FMT_ARGB8, OB, 480, 704, PITCH);
    sample(OC, 480, 352, PITCH);
    T(n_cp == 0, "one source for every row: no gather (%d)", n_cp);
    engine_down();
    up(0);
    surface(FMT_ARGB8, OB, 480, 352, PITCH);
    surface(FMT_ARGB8, OD, 480, 352, PITCH);
    const int t0 = stub.n_texture_create;
    sample(OC, 480, 352, PITCH);
    T(stub.n_texture_create == t0 + 1, "no color_copy_rect: guest bytes");
    engine_down();

    /* 7. refuter C1, probe P3: the newest write is a 1024-wide pitch-4096 surface at C's base (8054's pitch skip),
     *    over every row of C: it is a writer, so no row comes from the older B/D; 8054 stores it, guest bytes, with
     *    the older dirty B and D over its bytes stored first (refuter 2 D1), so it lands last */
    up(1);
    surface(FMT_ARGB8, OB, 480, 352, PITCH);
    surface(FMT_ARGB8, OD, 480, 352, PITCH);
    const u32 hw = surface(FMT_ARGB8, OC, 1024, 352, 4096u);
    {
        const int rb0 = g_rb_n, t7 = stub.n_texture_create;
        sample(OC, 480, 352, PITCH);
        T(n_cp == 0 && g_rb_n == rb0 + 3 && g_rb_order[rb0 + 2] == hw && stub.n_texture_create == t7 + 1,
          "newer pitch-4096 surface at C: no gather, 8054 stores it last after B and D (copies %d readbacks %d, last %u "
          "of %u, uploads %d)", n_cp, g_rb_n - rb0, g_rb_n > rb0 ? g_rb_order[g_rb_n - 1] : 0u, hw,
          stub.n_texture_create - t7);
    }
    engine_down();
    /*    and D's base re-declared as a 960-wide pitch-3840 surface (the engine keeps one surface per offset, so D is
     *    re-created): the newest writer over C's rows 224..351 is no source: B serves rows 0..223, the rest is guest
     *    memory after that surface is stored */
    up(1);
    const u32 hb7 = surface(FMT_ARGB8, OB, 480, 352, PITCH);
    surface(FMT_ARGB8, OD, 480, 352, PITCH);
    const u32 hn7 = surface(FMT_ARGB8, OD, 960, 128, 3840u);
    {
        const int rb0 = g_rb_n, w0 = g_written.n;
        sample(OC, 480, 352, PITCH);
        if (on)
            T(n_cp == 1 && cp[0].src == hb7 && cp[0].h == 224 && g_rb_n >= rb0 + 1 && g_rb_order[g_rb_n - 1] == hn7 &&
              g_written.n == w0 + 1 && g_written.y == 224 && g_written.h == 128,
              "newer pitch-3840 surface over rows 224..: B band, the rest stored then uploaded (copies %d src %u, "
              "readbacks %d last %u/%u, writes %d y %u h %u)", n_cp, n_cp ? cp[0].src : 0u, g_rb_n - rb0,
              g_rb_n ? g_rb_order[g_rb_n - 1] : 0u, hn7, g_written.n - w0, g_written.y, g_written.h);
    }
    engine_down();
    /*    the same with an older source under it: D (pitch 1920) one row down at OD + PITCH, then the newer pitch-3840
     *    surface at OD: rows 224.. are guest memory (stored D first, the newer one last), not D's pixels */
    up(1);
    const u32 hb8 = surface(FMT_ARGB8, OB, 480, 352, PITCH);
    const u32 hd8 = surface(FMT_ARGB8, OD + PITCH, 480, 351, PITCH);
    const u32 hn8 = surface(FMT_ARGB8, OD, 960, 128, 3840u);
    {
        const int rb0 = g_rb_n, w0 = g_written.n;
        const unsigned long long wb0 = s_tgath_wb, wbd0 = s_tgath_wb_depth;
        sample(OC, 480, 352, PITCH);
        if (on)
            T(s_tgath_wb - wb0 == 2u && s_tgath_wb_depth == wbd0, "forced write-backs counted (%llu, depth %llu)",
              s_tgath_wb - wb0, s_tgath_wb_depth - wbd0);
        int d_copied = 0;
        for (int i = 0; i < n_cp && i < NCOPY; i++) d_copied |= cp[i].src == hd8;
        if (on)
            T(n_cp == 1 && cp[0].src == hb8 && !d_copied && g_rb_n == rb0 + 2 && g_rb_order[rb0] == hd8 &&
              g_rb_order[rb0 + 1] == hn8 && g_written.n == w0 + 1 && g_written.y == 224 && g_written.h == 128,
              "older D under a newer pitch-3840 surface: rows 224.. stored (D, then the newer one) and uploaded, not "
              "copied from D (copies %d, D copied %d, readbacks %d, writes %d y %u h %u)", n_cp, d_copied,
              g_rb_n - rb0, g_written.n - w0, g_written.y, g_written.h);
    }
    engine_down();

    /* 8. refuter C2, probe P1: guest rows of a gathered texture rewritten inside one frame and announced through
     *    rsx_draw_engine_guest_changed are uploaded again at the next bind; unchanged, the gather stays cached */
    up(1);
    surface(FMT_ARGB8, OB, 480, 352, PITCH);
    surface(FMT_ARGB8, OD, 480, 352, PITCH);
    m(M_CONTEXT_DMA_ZETA, DMA_LOCAL);
    m(M_ZETA_OFFSET, ZETA);
    m(M_ZETA_PITCH, PITCH);
    m(M_SURFACE_CLIP_H, 480u << 16);
    m(M_SURFACE_CLIP_V, 64u << 16);
    m(M_COLOR_A_OFFSET, OTHER);
    m(M_CLEAR_BUFFERS, 0x03u);
    sample(OC, 480, 352, PITCH);
    {
        const u32 f0 = g.frames;
        const int w0 = g_written.n;
        sample(OC, 480, 352, PITCH);
        const int w1 = g_written.n;
        u8* gp = (u8*)eng_guest_linear(RSX_LOCATION_LOCAL, ZETA, PITCH * 4u);
        if (gp) memset(gp, 0x5A, PITCH * 4u);
        rsx_draw_engine_guest_changed(RSX_LOCATION_LOCAL, ZETA, PITCH * 4u);
        sample(OC, 480, 352, PITCH);
        if (on)
            T(g.frames == f0 && gp && w1 == w0 && g_written.n == w1 + 1 && g_written.y == 300,
              "same frame: cached, then rewritten guest rows uploaded again (writes %d then %d, y %u)", w1 - w0,
              g_written.n - w1, g_written.y);
    }
    engine_down();

    /* 9. refuter C4: B, D and 15 small surfaces inside C = 17 writers, more than TG_MAX_SRC: no gather (guest
     *    bytes), never a gather that dropped a writer */
    up(1);
    surface(FMT_ARGB8, OB, 480, 352, PITCH);
    surface(FMT_ARGB8, OD, 480, 352, PITCH);
    for (u32 r = 1; r <= 15; r++) surface(FMT_ARGB8, OC + r * 8u * PITCH + 1024u, 4, 1, PITCH);
    {
        const int t9 = stub.n_texture_create;
        sample(OC, 480, 352, PITCH);
        T(n_cp == 0 && stub.n_texture_create == t9 + 1, "17 writers: gather declined (copies %d uploads %d)", n_cp,
          stub.n_texture_create - t9);
    }
    engine_down();

    /* 10. refuter 2 D1, probe P4: A (the source at OB) older and dirty; B, a newer 1024x64 surface at pitch 4096 over
     *     C's first rows, stored on its own by an RGBA8-reinterpreting read at its base (Y16_X16); then the gather,
     *     whose guest rows are B's: A is stored before B (with it), never after it over B's bytes */
    up(1);
    const u32 ha10 = surface(FMT_ARGB8, OB, 480, 352, PITCH);
    surface(FMT_ARGB8, OD, 480, 352, PITCH);
    const u32 hb10 = surface(FMT_ARGB8, OC, 1024, 64, 4096u);
    m(M_SURFACE_FORMAT, FMT_ARGB8);
    m(M_COLOR_A_PITCH, 1024u);
    m(M_SURFACE_CLIP_H, 64u << 16);
    m(M_SURFACE_CLIP_V, 64u << 16);
    m(M_COLOR_A_OFFSET, OTHER);
    bind_texture_unit(RSX_LOCATION_LOCAL, OC);
    m(M_TEX_UNIT + 0x04, 1u | (2u << 4) | (0xB5u << 8) | (1u << 16));   /* Y16_X16, linear: reads the guest bytes */
    m(M_TEX_UNIT + 0x18, (1024u << 16) | 64u);
    m(0x1840, 4096u);
    draw_triangle();
    sample(OC, 480, 352, PITCH);
    {
        int last_a = -1, last_b = -1;
        for (int i = 0; i < g_rb_n && i < 16; i++) {
            if (g_rb_order[i] == ha10) last_a = i;
            if (g_rb_order[i] == hb10) last_b = i;
        }
        T(last_b >= 0 && last_a < last_b, "P4: the older A is never stored after the newer B (last A %d, last B %d of %d)",
          last_a, last_b, g_rb_n);
    }
    engine_down();

    /* 11. refuter 2 D3: A drawn (dirty), then a zeta over the same bytes, then a transfer into A (its content is now
     *     the newest): a range store leaves A's bytes in guest memory, not the zeta's (ordered by content serial) */
    up(1);
    surface(FMT_ARGB8, OB, 480, 64, PITCH);
    m(M_CONTEXT_DMA_ZETA, DMA_LOCAL);
    m(M_ZETA_OFFSET, OB);
    m(M_ZETA_PITCH, PITCH);
    m(M_SURFACE_CLIP_H, 480u << 16);
    m(M_SURFACE_CLIP_V, 64u << 16);
    m(M_COLOR_A_OFFSET, OTHER);
    m(M_CLEAR_BUFFERS, 0x03u);
    rsx_draw_engine_guest_wrote(RSX_LOCATION_LOCAL, OB, PITCH, 16u, 2u);
    {
        const int zr0 = stub.n_depth_readback, rb0 = g_rb_n;
        rsx_draw_engine_writeback_range(RSX_LOCATION_LOCAL, OB, PITCH * 64u);
        const u8* gp = (const u8*)eng_guest_linear(RSX_LOCATION_LOCAL, OB, 4u);
        T(stub.n_depth_readback == zr0 + 1 && g_rb_n == rb0 + 1 && gp && !(gp[0] == 0x80 && !gp[1] && !gp[2] && !gp[3]),
          "transfer newer than the zeta: A's bytes last (depth stores %d colour %d, guest %02X%02X%02X%02X)",
          stub.n_depth_readback - zr0, g_rb_n - rb0, gp ? gp[0] : 0, gp ? gp[1] : 0, gp ? gp[2] : 0, gp ? gp[3] : 0);
    }
    engine_down();

    if (fails) { fprintf(stderr, "test_engp_tex_gather: %d failed (gather %s)\n", fails, on ? "on" : "off"); return 1; }
    printf("test_engp_tex_gather: all passed (gather %s)\n", on ? "on" : "off");
    return 0;
}
