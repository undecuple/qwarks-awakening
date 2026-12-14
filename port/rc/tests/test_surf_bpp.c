/* Host test for R&C patch 7142 (live-draw surfaces keep the guest colour format's bytes per pixel; rsx_surface_bpp.h
 * rsx_ld_window_fit, the rule ld_colour_window uses; rsx_ld_blit_pick / rsx_ld_resolve_pick, the blit and resolve source rules). Synthetic values modelled on A4O location 4 (the 960x704 B8
 * target at pitch 960, its 240x176 A8R8G8B8 post target inside the footprint, the 480x480 R5G6B5 shadow pass) and
 * ToD's row-8 read; no game data. */
#include <stdio.h>
#include <stdint.h>
#include "rsx_window_offset.h"
#include "rsx_surface_bpp.h"

static int fails;
#define T(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)

int main(void)
{
    uint32_t x = 99, y = 99;
    /* the table the surfaces take their bytes from */
    T(rsx_surface_color_bytes(0x9) == 1 && rsx_surface_color_bytes(0x3) == 2 && rsx_surface_color_bytes(0x8) == 4 &&
      rsx_surface_color_bytes(0xB) == 8 && rsx_surface_color_bytes(0xC) == 16 && rsx_surface_color_bytes(0xA) == 2 &&
      rsx_surface_color_bytes(0x10) == 4 && rsx_surface_color_bytes(0xD) == 4, "bytes per pixel table");

    /* A4O loc-4: B8 960x704 pitch 960 at 0x1AD3180; A8R8G8B8 240x176 pitch 960 at 0x1B00580 inside its footprint
     * (0x2D400 bytes in = row 193, byte 64). Different bytes per pixel: not a window of the B8 surface. */
    const uint32_t b8 = 0x1AD3180u, tex = 0x1B00580u;
    T(rsx_ld_window_fit(4, tex, 960, 240, 176, b8, 960, 960, 704, 1, 1, &x, &y) == 0,
      "ARGB8 texture inside a B8 surface: not a candidate");
    T(rsx_ld_window_fit(4, tex, 960, 240, 176, b8, 960, 960, 704, 1, 0, &x, &y) == 0,
      "ARGB8 texture inside a B8 surface: not a candidate without 7129's checks either");
    /* the old fixed-4 rule saw the same bytes as a window at (16,193): refused by 7129 only for w * 4 > pitch */
    T(rsx_ld_window_fit(4, tex, 960, 240, 176, b8, 960, 960, 704, 4, 1, &x, &y) == -1, "fixed 4: strict refusal");
    T(rsx_ld_window_fit(4, tex, 960, 240, 176, b8, 960, 960, 704, 4, 0, &x, &y) == 1 && x == 16 && y == 193,
      "fixed 4, not strict: the wrong window (16,193) (got %u,%u)", x, y);
    /* a B8 texture inside the B8 surface: byte 100 of row 10 is pixel (100,10) */
    T(rsx_ld_window_fit(1, b8 + 10u * 960u + 100u, 960, 200, 50, b8, 960, 960, 704, 1, 1, &x, &y) == 1 &&
      x == 100 && y == 10, "B8 in B8: (100,10) (got %u,%u)", x, y);
    T(rsx_ld_window_fit(1, b8 + 10u * 960u + 100u, 960, 900, 50, b8, 960, 960, 704, 1, 1, &x, &y) == -1,
      "B8 in B8: wraps past the pitch: refused");
    /* R5G6B5 480x480 pitch 960 (shadow pass): a 16-bit texture at byte 40 of row 5 is pixel (20,5) */
    const uint32_t sh = 0x1AC8180u;
    T(rsx_ld_window_fit(2, sh + 5u * 960u + 40u, 960, 64, 64, sh, 960, 480, 480, 2, 1, &x, &y) == 1 && x == 20 &&
      y == 5, "R5G6B5: (20,5) (got %u,%u)", x, y);
    T(rsx_ld_window_fit(2, sh + 5u * 960u + 41u, 960, 64, 64, sh, 960, 480, 480, 2, 1, &x, &y) == 0,
      "R5G6B5: odd byte, not on a pixel");
    T(rsx_ld_window_fit(4, sh + 5u * 960u + 40u, 960, 64, 64, sh, 960, 480, 480, 2, 1, &x, &y) == 0,
      "ARGB8 texture in an R5G6B5 surface: not a candidate");
    /* ToD: ARGB8 1280x704 at row 8 of an ARGB8 1280x720 surface, pitch 5120 */
    T(rsx_ld_window_fit(4, 0xA000u, 5120, 1280, 704, 0, 5120, 1280, 720, 4, 1, &x, &y) == 1 && x == 0 && y == 8,
      "ARGB8 row 8: (0,8)");
    T(rsx_ld_window_fit(4, 0xA000u, 5120, 1280, 720, 0, 5120, 1280, 720, 4, 1, &x, &y) == -1,
      "ARGB8 row 8, 720 rows: past the last row: refused");
    T(rsx_ld_window_fit(4, 0xA000u, 5120, 1280, 720, 0, 5120, 1280, 720, 4, 0, &x, &y) == 1,
      "not strict: kept (old behaviour)");
    /* unknown pitch: w * bytes */
    T(rsx_ld_window_fit(1, b8 + 960u, 960, 10, 10, b8, 0, 960, 704, 1, 1, &x, &y) == 1 && y == 1,
      "unknown pitch = w * bytes");
    /* at the base, other pitch, before the base */
    T(rsx_ld_window_fit(1, b8, 960, 10, 10, b8, 960, 960, 704, 1, 1, &x, &y) == 0, "at the base: not a window");
    T(rsx_ld_window_fit(1, b8 + 960u, 1920, 10, 10, b8, 960, 960, 704, 1, 1, &x, &y) == 0, "other pitch");
    T(rsx_ld_window_fit(1, b8 - 1u, 960, 10, 10, b8, 960, 960, 704, 1, 1, &x, &y) == 0, "before the base");
    /* host row wider than the pitch (2x AA sample grid of a 4-byte target at pitch w * 4 / 2) */
    T(rsx_ld_window_fit(4, 0x1000u + 5120u, 5120, 64, 8, 0x1000u, 5120, 2560, 720, 4, 1, &x, &y) == -1,
      "host row wider than the pitch: refused");
    /* zero sizes / unknown bytes */
    T(rsx_ld_window_fit(0, b8 + 960u, 960, 10, 10, b8, 960, 960, 704, 1, 1, &x, &y) == 0, "unknown texel bytes");
    /* (refuter 2026-12-07): a 4-byte blit (NV3089 into live draw) takes only a 4-byte surface */
    { const rsx_ld_bsurf one4 = { 0x0u, 4, 1280, 720, 1 };
      x = y = 99;
      T(rsx_ld_blit_pick(&one4, 1, 8u * 5120u + 64u * 4u, 5120, 64, 8, 4, &x, &y) == 0 && x == 64 && y == 8,
        "4-byte blit in a 4-byte surface: (64,8) (got %u,%u)", x, y);
      T(rsx_ld_blit_pick(&one4, 1, 715u * 5120u, 5120, 64, 8, 4, &x, &y) == -1, "rect past the bottom: refused");
      const rsx_ld_bsurf hi = { 0x1000u, 4, 1280, 720, 1 };
      T(rsx_ld_blit_pick(&hi, 1, 0x800u, 5120, 64, 8, 4, &x, &y) == -1, "below the base: refused");
      const rsx_ld_bsurf b8s = { b8, 1, 960, 704, 1 };
      x = y = 99;
      T(rsx_ld_blit_pick(&b8s, 1, b8 + 10u * 960u + 64u, 960, 16, 16, 4, &x, &y) == -1 && x == 99 && y == 99,
        "4-byte blit over a B8 surface: refused, origin untouched");
      const rsx_ld_bsurf off = { 0x0u, 4, 1280, 720, 0 };
      T(rsx_ld_blit_pick(&off, 1, 0x100u, 5120, 4, 4, 4, &x, &y) == -1, "invalid slot (other location): skipped"); }
    /* (refuter 2026-12-08): the closest base is chosen first, then refused when its bytes differ; an older 4-byte
     * surface lower down is not taken instead */
    { const rsx_ld_bsurf two[2] = { { 0x0u, 4, 1280, 720, 1 },               /* stale 4-byte surface at 0x0 */
                                    { 0xA000u, 8, 640, 352, 1 } };           /* FP16 target at row 8, pitch 5120 */
      T(rsx_ld_blit_pick(two, 2, 0xA000u + 2u * 5120u, 5120, 64, 8, 4, &x, &y) == -1,
        "blit: FP16 at the closest base refused, no fall-through to the 4-byte surface at 0x0");
      T(rsx_ld_resolve_pick(two, 2, 0xA000u + 2u * 5120u, 5120, 4, &x, &y) == -1,
        "resolve: FP16 at the closest base refused, no fall-through");
      /* (refuter 2026-12-08 probe): a 64x8 4-byte blit at x 600, row 10 of the FP16 640x352 target at 0xA000 does
       * not fit it in 4-byte pixels; the FP16 target is still the closest base, so the blit is refused and the stale
       * 4-byte surface at 0x0 is not taken */
      x = y = 99;
      T(rsx_ld_blit_pick(two, 2, 0xA000u + 2u * 5120u + 600u * 4u, 5120, 64, 8, 4, &x, &y) == -1 && x == 99 && y == 99,
        "blit: FP16 at the closest base, rect wider than it in 4-byte pixels: refused, no fall-through (got %u,%u)", x, y);
      /* the closest base holding the start pixel (row and column) is the 64x64 surface at 0xA000 (start column 128 of
       * its 256 bytes); the 64-wide rect does not fit it: refused, not handed to the surface at 0x0 */
      const rsx_ld_bsurf small[2] = { { 0x0u, 4, 1280, 720, 1 }, { 0xA000u, 4, 64, 64, 1 } };
      T(rsx_ld_blit_pick(small, 2, 0xA000u + 2u * 5120u + 32u * 4u, 5120, 64, 8, 4, &x, &y) == -1,
        "blit: rect past the width of the surface holding its start: refused");
      /* a start column past that surface's 256 bytes is not in it: the 1280-wide surface at 0x0 holds it (x 80, row 10) */
      T(rsx_ld_blit_pick(small, 2, 0xA000u + 2u * 5120u + 80u * 4u, 5120, 64, 8, 4, &x, &y) == 0 && x == 80 && y == 10,
        "blit: start right of the small surface: the one at 0x0 (got %u,%u)", x, y);
      /* (refuter 2026-12-08 probe): two 640x720 4-byte tiles side by side in pitch 5120 at 0x0 and 0xA00 */
      const rsx_ld_bsurf sbs[2] = { { 0x0u, 4, 640, 720, 1 }, { 2560u, 4, 640, 720, 1 } };
      x = y = 99;
      T(rsx_ld_blit_pick(sbs, 2, 10u * 5120u, 5120, 64, 8, 4, &x, &y) == 0 && x == 0 && y == 10,
        "blit: left tile (row 10, x 0): the left surface (got %u,%u)", x, y);
      x = y = 99;
      T(rsx_ld_blit_pick(sbs, 2, 10u * 5120u + 2560u + 16u, 5120, 64, 8, 4, &x, &y) == 1 && x == 4 && y == 10,
        "blit: right tile: the right surface (got %u,%u)", x, y);
      const rsx_ld_bsurf ok[2] = { { 0x0u, 4, 1280, 720, 1 }, { 0xA000u, 4, 1280, 704, 1 } };
      T(rsx_ld_blit_pick(ok, 2, 0xA000u + 2u * 5120u + 16u, 5120, 64, 8, 4, &x, &y) == 1 && x == 4 && y == 2,
        "blit: the closest 4-byte base wins over the one at 0x0 (got %u,%u)", x, y);
      T(rsx_ld_resolve_pick(ok, 2, 0xA000u + 2u * 5120u + 16u, 5120, 4, &x, &y) == 1 && x == 4 && y == 2,
        "resolve: the closest base wins (got %u,%u)", x, y);
      const rsx_ld_bsurf tie[2] = { { 0xA000u, 4, 1280, 704, 1 }, { 0xA000u, 4, 1280, 704, 1 } };
      T(rsx_ld_resolve_pick(tie, 2, 0xA000u, 5120, 4, &x, &y) == 1, "resolve: the last on a tie (as before)");
      T(rsx_ld_blit_pick(tie, 2, 0xA000u, 5120, 8, 8, 4, &x, &y) == 0, "blit: the first on a tie (as before)");
      const rsx_ld_bsurf aa = { 0x0u, 4, 640, 360, 1 };                     /* a 2x source: rows up to 2h */
      T(rsx_ld_resolve_pick(&aa, 1, 700u * 5120u, 5120, 4, &x, &y) == 0 && y == 700, "resolve: rows within 2h");
      T(rsx_ld_resolve_pick(&aa, 1, 720u * 5120u, 5120, 4, &x, &y) == -1, "resolve: past 2h refused"); }
    if (fails) { fprintf(stderr, "test_surf_bpp: %d failure(s)\n", fails); return 1; }
    printf("test_surf_bpp: PASS\n");
    return 0;
}
