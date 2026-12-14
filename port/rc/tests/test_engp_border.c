/* Host test for R&C patch 8060 (rsx_border_color.h, used by rsx_draw_engine.c's texture binds and the Vulkan backend's
 * engine samplers): an exact border colour is carried only for class 3 (not transparent black, opaque black or opaque
 * white) with a BORDER wrap (4) on some axis, and converts ARGB8 to RGBA in 0..1 as KZ3 2004's D3D12 sampler does. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include "rsx_border_color.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)

int main(void)
{
    /* a mid-grey half-transparent border on a BORDER-wrapped unit */
    CHECK(rsx_border_custom_argb(3, 0x80808080u, 4, 4, 1) == 0x80808080u, "class 3, BORDER s/t: colour kept");
    CHECK(rsx_border_custom_argb(3, 0x80808080u, 1, 1, 4) == 0x80808080u, "class 3, BORDER r only: colour kept");
    CHECK(rsx_border_custom_argb(3, 0x80808080u, 1, 3, 5) == 0u, "class 3 without a BORDER wrap: no colour");
    /* the three classes Vulkan 1.0 expresses keep the standard colours (no custom sampler) */
    CHECK(rsx_border_custom_argb(0, 0x00000000u, 4, 4, 4) == 0u, "class 0: standard");
    CHECK(rsx_border_custom_argb(1, 0xFF000000u, 4, 4, 4) == 0u, "class 1: standard");
    CHECK(rsx_border_custom_argb(2, 0xFFFFFFFFu, 4, 4, 4) == 0u, "class 2: standard");
    /* only the low 4 bits of a wrap field are the mode */
    CHECK(rsx_border_custom_argb(3, 0x11223344u, 0x14, 0x11, 0x11) == 0x11223344u, "wrap 0x14 is BORDER");
    /* every wrap combination: the colour survives exactly when some axis is BORDER */
    for (uint32_t ws = 0; ws < 16u; ws++)
        for (uint32_t wt = 0; wt < 16u; wt++)
            for (uint32_t wr = 0; wr < 16u; wr++) {
                const uint32_t want = (ws == 4u || wt == 4u || wr == 4u) ? 0x40C08020u : 0u;
                if (rsx_border_custom_argb(3, 0x40C08020u, (uint8_t)ws, (uint8_t)wt, (uint8_t)wr) != want) {
                    fprintf(stderr, "FAIL: wraps %u/%u/%u\n", ws, wt, wr);
                    fails++;
                    goto conv;
                }
            }
conv:;
    float c[4];
    rsx_border_argb_to_rgba(0x40C08020u, c);   /* A 0x40, R 0xC0, G 0x80, B 0x20 */
    CHECK(fabsf(c[0] - 192.0f / 255.0f) < 1e-6f, "R from [23:16]");
    CHECK(fabsf(c[1] - 128.0f / 255.0f) < 1e-6f, "G from [15:8]");
    CHECK(fabsf(c[2] - 32.0f / 255.0f) < 1e-6f, "B from [7:0]");
    CHECK(fabsf(c[3] - 64.0f / 255.0f) < 1e-6f, "A from [31:24]");
    rsx_border_argb_to_rgba(0xFFFFFFFFu, c);
    CHECK(c[0] == 1.0f && c[1] == 1.0f && c[2] == 1.0f && c[3] == 1.0f, "white is exactly 1.0");
    rsx_border_argb_to_rgba(0x00000000u, c);
    CHECK(c[0] == 0.0f && c[1] == 0.0f && c[2] == 0.0f && c[3] == 0.0f, "zero is exactly 0.0");
    if (fails) { fprintf(stderr, "test_engp_border: %d failed\n", fails); return 1; }
    printf("test_engp_border: all passed\n");
    return 0;
}
