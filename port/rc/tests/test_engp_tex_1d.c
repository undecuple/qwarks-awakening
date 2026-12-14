/* Host test for R&C patch 8053 (rsx_tex_1d.h rsx_tex_1d_shape, used by rsx_draw_engine.c eng_get_texture): a 1D
 * texture unit is width x 1 with V clamped to the edge, every other TEXTURE_ADDRESS bit kept; 2D, 3D and cube units
 * are unchanged. The sampling equivalence of a W x 1 texture with V clamped and a 1D fetch is 7045's test
 * (port/rc/tests/run_tex_1d_test.sh); this one checks the engine's view of the registers. */
#include <stdint.h>
#include <stdio.h>
#include "rsx_tex_1d.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)

int main(void)
{
    /* Nexus lobby post pass (7045): 512x1 A8R8G8B8 tables; also a guest rect with a stale height */
    const uint32_t heights[4] = { 1u, 2u, 512u, 0u };
    uint32_t seed = 0x12345678u;
    for (int i = 0; i < 4096; i++) {
        seed = seed * 1664525u + 1013904223u;
        const uint32_t wrap0 = seed;
        for (uint32_t dim = 0; dim <= 3; dim++)
            for (int h = 0; h < 4; h++) {
                uint32_t height = heights[h], wrap = wrap0;
                rsx_tex_1d_shape(dim, &height, &wrap);
                if (dim == 1u) {
                    CHECK(height == 1u, "1D height %u -> %u", heights[h], height);
                    CHECK(((wrap >> 8) & 0xFu) == 3u, "1D V mode %u", (wrap >> 8) & 0xFu);
                    CHECK((wrap & ~0xF00u) == (wrap0 & ~0xF00u), "1D wrap %08X kept other bits: %08X", wrap0, wrap);
                } else {
                    CHECK(height == heights[h] && wrap == wrap0, "dimension %u changed", dim);
                }
                if (fails > 8) goto out;
            }
    }
out:
    if (fails) { fprintf(stderr, "test_engp_tex_1d: %d failed\n", fails); return 1; }
    printf("test_engp_tex_1d: all passed\n");
    return 0;
}
