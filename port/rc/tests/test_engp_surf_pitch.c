/* Host test for R&C patch 8054 (rsx_surf_pitch.h, used by rsx_draw_engine.c sink_bind_textures): a colour surface at
 * a linear texture's base offset serves the texture only when their guest pitches agree (or either is unknown).
 * Cases from A4O location 4 (7129): the post-fx pool at 0x01AC8180 holds a 2016x2016 surface of pitch 4032 early in
 * the frame and is read as 256x176 R5G6B5 pitch 512 and 480x352 A8R8G8B8 pitch 1920. */
#include <stdint.h>
#include <stdio.h>
#include "rsx_surf_pitch.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)

int main(void)
{
    const uint32_t LN = 0x20u;
    CHECK(rsx_surface_pitch_mismatch(0x84u | LN, 512u, 4032u), "R5G6B5 LN pitch 512 vs surface 4032 is skipped");
    CHECK(rsx_surface_pitch_mismatch(0x85u | LN, 1920u, 4032u), "A8R8G8B8 LN pitch 1920 vs surface 4032 is skipped");
    CHECK(!rsx_surface_pitch_mismatch(0x85u | LN, 1920u, 1920u), "same pitch is served by the surface");
    CHECK(!rsx_surface_pitch_mismatch(0x85u, 1920u, 4032u), "a swizzled texture has no pitch to compare");
    CHECK(!rsx_surface_pitch_mismatch(0x85u | LN, 0u, 4032u), "texture pitch unknown: old match");
    CHECK(!rsx_surface_pitch_mismatch(0x85u | LN, 1920u, 0u), "surface pitch unknown: old match (ASSUMPTION as 7129)");
    /* the rule depends only on the LN bit and the two pitches: every format byte, both LN states */
    for (uint32_t f = 0; f < 256u; f++)
        for (uint32_t tp = 0; tp <= 8192u; tp += 512u)
            for (uint32_t sp = 0; sp <= 8192u; sp += 1024u) {
                const int want = (f & LN) && tp && sp && tp != sp;
                if (rsx_surface_pitch_mismatch(f, tp, sp) != want) {
                    fprintf(stderr, "FAIL: fmt %02X tex pitch %u surface pitch %u\n", f, tp, sp);
                    fails++;
                    goto out;
                }
            }
out:
    if (fails) { fprintf(stderr, "test_engp_surf_pitch: %d failed\n", fails); return 1; }
    printf("test_engp_surf_pitch: all passed\n");
    return 0;
}
