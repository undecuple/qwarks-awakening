/* Host test for R&C patch 7141 (NV4097_SET_WINDOW_OFFSET, rsx_window_offset.h + rsx_dsp_get_surface): the colour and
 * zeta addresses move by y * pitch + x * bytes per sample (x doubled on a horizontally antialiased surface, y never
 * scaled), for all four colour targets and the zeta; the guest bytes-per-pixel tables; LD_WINOFF=0 leaves the
 * addresses alone; the present composition places each newer surface inside a display buffer at its row and column,
 * oldest first, and refuses other pitches, formats, bytes per pixel, unaligned starts and surfaces outside the buffer;
 * the raw getter never shifts (D2); only active targets, packed pitch for swizzled targets, zeta only
 * while depth is in use; the present decision keeps 6006's choice for offset-0 titles, a non-placeable newest
 * write and a newest write at the base, and composes the shifted case newest on top (D1, refuter 2026-12-07).
 * Links libs/video/rsx_dispatch.c. Synthetic values only (ToD's y = 8 resolve as the worked example).
 * Run twice by run_winoff_test.sh: once as is, once with LD_WINOFF=0 (expects the old addresses). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rsx_dispatch.h"
#include "rsx_window_offset.h"

static int fails;
#define T(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)

static rsx_dispatch d;   /* static: zeroed, large */

static void set(u32 method, u32 v) { d.regs[method >> 2] = v; }

static void test_tables(void)
{
    static const struct { u32 f, b; } c[] = {
        {0x1, 2}, {0x2, 2}, {0x3, 2}, {0x4, 4}, {0x5, 4}, {0x8, 4}, {0x9, 1}, {0xA, 2}, {0xB, 8}, {0xC, 16},
        {0xD, 4}, {0xE, 4}, {0xF, 4}, {0x10, 4}, {0x0, 0}, {0x6, 0}, {0x7, 0}, {0x11, 0}, {0x1F, 0},
    };
    for (size_t i = 0; i < sizeof c / sizeof c[0]; i++)
        T(rsx_surface_color_bytes(c[i].f) == c[i].b, "colour format 0x%X: %u B/px, want %u", c[i].f,
          rsx_surface_color_bytes(c[i].f), c[i].b);
    T(rsx_surface_color_bytes(0x20u | 0x8u) == 4u, "colour bytes must mask the format to bits 0-4");
    T(rsx_surface_depth_bytes(1) == 2 && rsx_surface_depth_bytes(2) == 4 && rsx_surface_depth_bytes(0) == 0,
      "depth bytes Z16 2, Z24S8 4, unknown 0");
}

static void test_shift(void)
{
    /* ToD: y = 8 rows of the 5120-byte display pitch (the verdict's 0xA000 / 0x442000) */
    T(rsx_window_offset_shift(0x00080000u, 5120, 4, 1) == 0xA000u, "y=8 pitch 5120 -> 0xA000");
    T(0x438000u + rsx_window_offset_shift(0x00080000u, 5120, 4, 1) == 0x442000u, "buffer 2 -> 0x442000");
    /* x: bytes per sample, doubled on a 2x horizontal sample grid; y is not scaled by the grid */
    T(rsx_window_offset_shift(0x00000010u, 5120, 4, 1) == 64u, "x=16 ARGB8 -> 64 bytes");
    T(rsx_window_offset_shift(0x00000010u, 10240, 4, 2) == 128u, "x=16 ARGB8 2x AA -> 128 bytes");
    T(rsx_window_offset_shift(0x00030010u, 10240, 4, 2) == 3u * 10240u + 128u, "y=3 x=16 AA -> 3 rows + 128");
    T(rsx_window_offset_shift(0x00000010u, 960, 1, 1) == 16u, "x=16 B8 -> 16 bytes");
    T(rsx_window_offset_shift(0x00000010u, 2560, 8, 1) == 128u, "x=16 FP16 -> 128 bytes");
    T(rsx_window_offset_shift(0x00000010u, 2560, 0, 1) == 64u, "unknown format -> 4 B/sample (ASSUMPTION)");
    T(rsx_window_offset_shift(0, 5120, 4, 2) == 0u, "zero offset -> no shift");
}

static void base_regs(u32 rt_format, u32 rt_enable)
{
    memset(d.regs, 0, sizeof d.regs);
    set(0x0208, rt_format);
    set(0x0200, 1280u << 16); set(0x0204, 704u << 16);
    set(0x0210, 0x0); set(0x020C, 5120);                /* colour 0 */
    set(0x0218, 0x100000); set(0x021C, 2560);           /* colour 1 */
    set(0x0288, 0x200000); set(0x0280, 10240);          /* colour 2 */
    set(0x028C, 0x300000); set(0x0284, 5120);           /* colour 3 */
    set(0x0214, 0x800000); set(0x022C, 4096);           /* zeta */
    set(0x0220, rt_enable);
    set(0x0A74, 1); set(0x0A70, 1); set(0x0A6C, 0x203); /* depth test on, writes on, LEQUAL: depth in use */
    set(0x02B8, 0x00080003u);                           /* x 3, y 8 */
    set(0x0324, 0x01010101u);                           /* colour writes on (the reset value) */
}

static void test_get_surface(int on)
{
    static const u32 base[4] = { 0x0u, 0x100000u, 0x200000u, 0x300000u };
    static const u32 pitch[4] = { 5120u, 2560u, 10240u, 5120u };
    /* A8R8G8B8 (8), Z24S8 (2 << 5), linear (1 << 8), SQUARE_CENTERED_4 (4 << 12): aa_sx 2; targets A+B+C+D */
    base_regs(0x8u | (2u << 5) | (1u << 8) | (4u << 12), 0x1F);
    rsx_dsp_surface sf;
    rsx_dsp_get_surface_shifted(&d, &sf);
    T(sf.aa_sx == 2, "fixture: aa_sx %u", sf.aa_sx);
    const u32 xs = 3u * 4u * 2u;   /* x = 3 pixels, 4 bytes, 2 samples per pixel */
    for (int i = 0; i < 4; i++) {
        const u32 w = on ? base[i] + 8u * pitch[i] + xs : base[i];
        T(sf.color_offset[i] == w, "%s: colour %d 0x%X, want 0x%X", on ? "on" : "LD_WINOFF=0", i, sf.color_offset[i], w);
    }
    T(sf.zeta_offset == (on ? 0x800000u + 8u * 4096u + xs : 0x800000u), "%s: zeta 0x%X", on ? "on" : "off",
      sf.zeta_offset);
    T(sf.win_offset == 0x00080003u && sf.win_shifted == (on ? 0x1Fu : 0u), "%s: win fields 0x%X/0x%X",
      on ? "on" : "off", sf.win_offset, sf.win_shifted);
    /* D2: the raw getter never moves anything, whatever LD_WINOFF says (the shifted getters wrap it) */
    rsx_dsp_get_surface(&d, &sf);
    for (int i = 0; i < 4; i++) T(sf.color_offset[i] == base[i], "raw: colour %d 0x%X moved", i, sf.color_offset[i]);
    T(sf.zeta_offset == 0x800000u && sf.win_offset == 0 && sf.win_shifted == 0, "raw: zeta / win fields");
    if (!on) return;
    /* only the active targets move (RT_ENABLE 1 = A, 2 = B, 0x13 = A+B, 0 = none) */
    static const struct { u32 sel, mask; } act[] = { {0x1, 0x1}, {0x2, 0x2}, {0x13, 0x3}, {0x17, 0x7}, {0x0, 0x0} };
    for (size_t k = 0; k < sizeof act / sizeof act[0]; k++) {
        base_regs(0x8u | (2u << 5) | (1u << 8), act[k].sel);
        rsx_dsp_get_surface_shifted(&d, &sf);
        for (int i = 0; i < 4; i++) {
            const u32 w = ((act[k].mask >> i) & 1u) ? base[i] + 8u * pitch[i] + 12u : base[i];
            T(sf.color_offset[i] == w, "RT_ENABLE 0x%X: colour %d 0x%X, want 0x%X", act[k].sel, i, sf.color_offset[i], w);
        }
        T((sf.win_shifted & 0xFu) == act[k].mask, "RT_ENABLE 0x%X: shifted mask 0x%X", act[k].sel, sf.win_shifted);
    }
    /* a swizzled target (raster 2) moves by its packed pitch, clip width * bytes, not the pitch register */
    base_regs(0x8u | (2u << 5) | (2u << 8), 0x1);
    set(0x0200, 512u << 16); set(0x0204, 512u << 16);
    rsx_dsp_get_surface_shifted(&d, &sf);
    T(sf.color_offset[0] == 8u * 512u * 4u + 12u, "swizzled: colour 0x%X, want packed 0x%X", sf.color_offset[0],
      8u * 512u * 4u + 12u);
    T(sf.zeta_offset == 0x800000u + 8u * 512u * 4u + 12u, "swizzled: zeta by packed pitch 0x%X", sf.zeta_offset);
    /* the zeta moves only while depth is in use */
    base_regs(0x8u | (1u << 5) | (1u << 8), 0x1);       /* Z16 */
    rsx_dsp_get_surface_shifted(&d, &sf);
    T(sf.zeta_offset == 0x800000u + 8u * 4096u + 6u && (sf.win_shifted & 0x10u), "Z16 in use: 0x%X", sf.zeta_offset);
    set(0x0A74, 0);                                     /* depth test off, no stencil: unused */
    rsx_dsp_get_surface_shifted(&d, &sf);
    T(sf.zeta_offset == 0x800000u && !(sf.win_shifted & 0x10u), "depth test off: zeta not moved (0x%X)", sf.zeta_offset);
    T(sf.color_offset[0] == 8u * 5120u + 12u, "depth test off: colour still moves");
    set(0x0328, 1);                                     /* stencil on (0x0328), Z16 has no stencil: unused */
    rsx_dsp_get_surface_shifted(&d, &sf);
    T(sf.zeta_offset == 0x800000u, "stencil on, Z16: zeta not moved (0x%X)", sf.zeta_offset);
    set(0x0208, 0x8u | (2u << 5) | (1u << 8));          /* Z24S8: the stencil is used */
    rsx_dsp_get_surface_shifted(&d, &sf);
    T(sf.zeta_offset == 0x800000u + 8u * 4096u + 12u, "stencil on, Z24S8: zeta moves (0x%X)", sf.zeta_offset);
    set(0x0328, 0); set(0x0348, 1);                     /* two-sided stencil (0x0348) on, stencil test off */
    rsx_dsp_get_surface_shifted(&d, &sf);
    T(sf.zeta_offset == 0x800000u, "two-sided on, stencil test off: zeta not moved (0x%X)", sf.zeta_offset);
    set(0x0348, 0);
    set(0x0208, 0x8u | (1u << 5) | (1u << 8));
    set(0x0A74, 1); set(0x0A70, 0); set(0x0A6C, 0x207);   /* test on, no writes, ALWAYS: unused */
    rsx_dsp_get_surface_shifted(&d, &sf);
    T(sf.zeta_offset == 0x800000u, "test on, writes off, ALWAYS: zeta not moved");
    /* a clear (depth test off, y = 8) clears the moved zeta and the moved colour target, as later draws bind them */
    base_regs(0x8u | (2u << 5) | (1u << 8), 0x1);
    set(0x02B8, 0x00080000u); set(0x0A74, 0); set(0x0A70, 0);
    rsx_dsp_get_surface_shifted(&d, &sf);
    T(sf.zeta_offset == 0x800000u, "draw, depth test off: zeta not moved (0x%X)", sf.zeta_offset);
    rsx_dsp_get_surface_shifted_ctx(&d, &sf, 1);
    T(sf.zeta_offset == 0x800000u + 8u * 4096u && (sf.win_shifted & 0x10u), "clear, depth test off: zeta 0x%X, want 0x%X",
      sf.zeta_offset, 0x800000u + 8u * 4096u);
    T(sf.color_offset[0] == 8u * 5120u, "clear: colour moves (0x%X)", sf.color_offset[0]);
    set(0x0A74, 1); set(0x0A70, 1);
    rsx_dsp_get_surface_shifted(&d, &sf);
    T(sf.zeta_offset == 0x800000u + 8u * 4096u, "the next depth-tested draw binds the cleared zeta (0x%X)", sf.zeta_offset);
    /* a draw with every colour channel masked off still moves its colour targets (live draw binds one for every
     * draw; deliberate difference from RPCS3), so it lands on the surface the colour passes use, not at the base */
    base_regs(0x8u | (2u << 5) | (1u << 8), 0x13);
    set(0x02B8, 0x00080000u); set(0x0324, 0); set(0x0370, 0);
    rsx_dsp_get_surface_shifted(&d, &sf);
    T(sf.color_offset[0] == 0xA000u && sf.color_offset[1] == 0x100000u + 8u * 2560u && (sf.win_shifted & 0xFu) == 0x3u,
      "colour masked off, y = 8: targets move (0x%X, 0x%X)", sf.color_offset[0], sf.color_offset[1]);
    T(sf.zeta_offset == 0x800000u + 8u * 4096u, "colour masked off: zeta moves (depth in use) (0x%X)", sf.zeta_offset);
    T(rsx_dsp_winoff_seen() == 1, "seen after a moved address");
    /* a zero window offset never moves anything; the clip stays as declared */
    base_regs(0x8u | (2u << 5) | (1u << 8), 0x1F);
    set(0x02B8, 0);
    rsx_dsp_get_surface_shifted(&d, &sf);
    T(sf.color_offset[0] == 0 && sf.zeta_offset == 0x800000u && sf.clip_h == 704u && sf.win_shifted == 0,
      "zero offset: unchanged");
}

static void test_rules(void)
{
    T(rsx_rt_active_mask(0) == 0 && rsx_rt_active_mask(1) == 1 && rsx_rt_active_mask(2) == 2 &&
      rsx_rt_active_mask(0x13) == 3 && rsx_rt_active_mask(0x17) == 7 && rsx_rt_active_mask(0x1F) == 0xF,
      "RT_ENABLE masks");
    T(rsx_window_target_pitch(1, 5120, 1280, 4) == 5120 && rsx_window_target_pitch(2, 5120, 256, 4) == 1024 &&
      rsx_window_target_pitch(2, 0, 256, 2) == 512, "target pitch: linear register, swizzled packed");
    T(rsx_depth_in_use(2, 1, 1, 0x203, 0, 0, 0.0f, 1.0f) == 1, "test + writes: in use");
    T(rsx_depth_in_use(2, 0, 1, 0x203, 0, 0, 0.0f, 1.0f) == 0, "test off: unused");
    T(rsx_depth_in_use(2, 1, 0, 0x207, 0, 0, 0.0f, 1.0f) == 0 && rsx_depth_in_use(2, 1, 0, 0x200, 0, 0, 0.0f, 1.0f) == 0,
      "test on, writes off, ALWAYS/NEVER: unused");
    T(rsx_depth_in_use(2, 1, 0, 0x203, 0, 0, 0.0f, 1.0f) == 1, "test on, writes off, LEQUAL: in use (rejects)");
    T(rsx_depth_in_use(2, 0, 0, 0x203, 1, 0, 0.0f, 1.0f) == 1, "stencil on, Z24S8: in use");
    T(rsx_depth_in_use(1, 0, 0, 0x203, 1, 0, 0.0f, 1.0f) == 0, "stencil on, Z16: unused (no stencil)");
    T(rsx_depth_in_use(2, 0, 0, 0x203, 0, 1, 0.25f, 1.0f) == 1 && rsx_depth_in_use(2, 0, 0, 0x203, 0, 1, 0.0f, 1.0f) == 0,
      "bounds test: in use only with a narrower range");
}

/* D1/D3 behaviour of the present decision (rsx_present_compose_select): display buffer 0x0, pitch 5120, 1280x720 */
static void test_select(void)
{
    rsx_pc_item p[8];
    /* ToD: stale 0x0 1280x704 at the base (gen 5, not shifted), this frame's resolve at row 8 (gen 30, shifted) */
    rsx_pc_surf tod[2] = { { 0x0u, 5120, 1280, 704, 4, 5, 1, 0 }, { 0xA000u, 5120, 1280, 704, 4, 30, 1, 1 } };
    int n = rsx_present_compose_select(0, 5120, 1280, 720, 4, tod, 2, 10, p, 8);
    T(n == 1 && p[0].src == 1 && p[0].dy == 8, "shifted resolve at row 8: composed (n=%d)", n);
    /* newest on top: an older shifted surface lower down and the newest one both placed, oldest first */
    rsx_pc_surf two[3] = { { 0xA000u, 5120, 1280, 704, 4, 30, 1, 1 }, { 100u * 5120u, 5120, 640, 64, 4, 20, 1, 1 },
                           { 0x438000u, 5120, 1280, 704, 4, 99, 1, 1 } };
    n = rsx_present_compose_select(0, 5120, 1280, 720, 4, two, 3, 10, p, 8);
    T(n == 2 && p[0].src == 1 && p[1].src == 0, "newest on top: order %d,%d (n=%d)", n > 0 ? p[0].src : -1,
      n > 1 ? p[1].src : -1, n);
    /* D1: a title with window offset 0 (A4O: 960x704 targets at 0x30000 inside buffer 1, newest, not shifted) keeps
     * 6006's choice */
    rsx_pc_surf a4o[2] = { { 0x0u, 5120, 1280, 720, 4, 5, 1, 0 }, { 0x30000u, 3840, 960, 704, 4, 40, 1, 0 } };
    T(rsx_present_compose_select(0, 5120, 1280, 720, 4, a4o, 2, 0, p, 8) == 0, "offset 0, newest inside: keep 6006");
    a4o[1].pitch = 5120;   /* even when it would be placeable */
    T(rsx_present_compose_select(0, 5120, 1280, 720, 4, a4o, 2, 0, p, 8) == 0, "offset 0, placeable: keep 6006");
    /* D1: a shifted newest write that is not placeable (2x AA rows wider than the pitch) keeps 6006's choice, even
     * when an older surface would be placeable */
    rsx_pc_surf np[2] = { { 0xA000u, 5120, 2560, 704, 4, 30, 1, 1 }, { 100u * 5120u, 5120, 640, 64, 4, 20, 1, 1 } };
    T(rsx_present_compose_select(0, 5120, 1280, 720, 4, np, 2, 10, p, 8) == 0, "newest not placeable: keep 6006");
    /* a surface at the base is the newest write (e.g. a HUD drawn into 0x0 after the inner resolve): 6006 */
    rsx_pc_surf hud[2] = { { 0xA000u, 5120, 1280, 704, 4, 30, 1, 1 }, { 0x0u, 5120, 1280, 704, 4, 31, 1, 1 } };
    T(rsx_present_compose_select(0, 5120, 1280, 720, 4, hud, 2, 10, p, 8) == 0, "base newest: keep 6006");
    /* the display surface itself is newer than everything inside (already composed this frame) */
    T(rsx_present_compose_select(0, 5120, 1280, 720, 4, tod, 2, 31, p, 8) == 0, "display surface newest: keep");
    /* nothing in the buffer */
    rsx_pc_surf out1 = { 0x438000u, 5120, 1280, 704, 4, 30, 1, 1 };
    T(rsx_present_compose_select(0, 5120, 1280, 720, 4, &out1, 1, 0, p, 8) == 0, "nothing inside: keep");
}

static void test_compose(void)
{
    /* display buffer 0x0, pitch 5120, 1280x720 (the dst surface itself is not in the list: the caller skips it) */
    rsx_pc_surf s[8];
    memset(s, 0, sizeof s);
    s[0] = (rsx_pc_surf){ 0xA000u, 5120, 1280, 704, 4, 30, 1, 1 };            /* this frame's resolve, row 8 */
    s[1] = (rsx_pc_surf){ 100u * 5120u, 5120, 640, 100, 4, 20, 1, 1 };        /* older, row 100, written before it */
    s[2] = (rsx_pc_surf){ 0x438000u, 5120, 1280, 704, 4, 40, 1, 1 };         /* the other buffer: outside */
    s[3] = (rsx_pc_surf){ 0x14000u, 2560, 640, 360, 4, 50, 1, 1 };            /* other pitch */
    s[4] = (rsx_pc_surf){ 0x28000u, 5120, 1280, 64, 4, 60, 0, 1 };            /* other host format */
    s[5] = (rsx_pc_surf){ 2u * 5120u + 64u * 4u, 5120, 128, 32, 4, 25, 1, 1 };/* (64, 2) */
    s[6] = (rsx_pc_surf){ 700u * 5120u, 5120, 1280, 704, 4, 26, 1, 1 };      /* row 700: clipped to 20 rows */
    s[7] = (rsx_pc_surf){ 0x30002u, 5120, 64, 64, 4, 27, 1, 1 };              /* not on a pixel */
    rsx_pc_item p[8];
    int n = rsx_present_compose_plan(0, 5120, 1280, 720, 4, s, 8, 10, p, 8);
    T(n == 4, "compose: %d items, want 4", n);
    if (n == 4) {
        T(p[0].src == 1 && p[1].src == 5 && p[2].src == 6 && p[3].src == 0, "compose order %d %d %d %d (oldest first)",
          p[0].src, p[1].src, p[2].src, p[3].src);
        T(p[3].dx == 0 && p[3].dy == 8 && p[3].w == 1280 && p[3].h == 704, "resolve at (0,8) 1280x704");
        T(p[1].dx == 64 && p[1].dy == 2 && p[1].w == 128 && p[1].h == 32, "(64,2) 128x32");
        T(p[2].dy == 700 && p[2].h == 20, "row 700 clipped to 20 rows (got %u)", p[2].h);
        T(p[0].dy == 100 && p[0].w == 640, "row 100 640 wide");
    }
    /* only writes newer than the display surface's own are placed */
    n = rsx_present_compose_plan(0, 5120, 1280, 720, 4, s, 8, 26, p, 8);
    T(n == 1 && p[0].src == 0, "base_gen 26: only the resolve (got %d)", n);
    /* unknown pitch: accepted when w * bytes is the display pitch */
    rsx_pc_surf u = { 0xA000u, 0, 1280, 704, 4, 30, 1, 1 };
    T(rsx_present_compose_plan(0, 5120, 1280, 720, 4, &u, 1, 0, p, 8) == 1, "unknown pitch, packed rows: placed");
    u.w = 640;
    T(rsx_present_compose_plan(0, 5120, 1280, 720, 4, &u, 1, 0, p, 8) == 0, "unknown pitch, other width: refused");
    /* bytes per pixel must be the display's */
    rsx_pc_surf b8 = { 0xA000u, 5120, 1280, 704, 1, 30, 1, 1 };
    T(rsx_present_compose_plan(0, 5120, 1280, 720, 4, &b8, 1, 0, p, 8) == 0, "B8 surface: refused");
    rsx_pc_surf aa = { 0xA000u, 5120, 2560, 704, 4, 30, 1, 1 };
    T(rsx_present_compose_plan(0, 5120, 1280, 720, 4, &aa, 1, 0, p, 8) == 0, "host row wider than the pitch: refused");
    rsx_pc_surf never = { 0xA000u, 5120, 1280, 704, 4, 0, 1, 1 };
    T(rsx_present_compose_plan(0, 5120, 1280, 720, 4, &never, 1, 0, p, 8) == 0, "never written: refused");
    /* equal generations keep the caller's order */
    rsx_pc_surf eq[2] = { { 0xA000u, 5120, 64, 8, 4, 30, 1, 1 }, { 0x14000u, 5120, 64, 8, 4, 30, 1, 1 } };
    T(rsx_present_compose_plan(0, 5120, 1280, 720, 4, eq, 2, 0, p, 8) == 2 && p[0].src == 0 && p[1].src == 1,
      "equal generations: caller's order");
    /* max respected */
    T(rsx_present_compose_plan(0, 5120, 1280, 720, 4, s, 8, 10, p, 2) == 2, "max items respected");
}

int main(void)
{
    const char* e = getenv("LD_WINOFF");
    const int on = !(e && e[0] == '0');
    T(rsx_dsp_winoff_seen() == 0, "seen before any read");
    test_tables();
    test_shift();
    test_get_surface(on);
    test_rules();
    test_compose();
    test_select();
    if (fails) { fprintf(stderr, "test_winoff (%s): %d failure(s)\n", on ? "on" : "off", fails); return 1; }
    printf("test_winoff (%s): PASS\n", on ? "on" : "LD_WINOFF=0");
    return 0;
}
