/* Host test for R&C patch 8056 (rsx_sampler_filter.h, used by rsx_draw_engine.c eng_decode_sampler): every MIN/MAG
 * code of SET_TEXTURE_FILTER against the table KZ3 patch 2004 uses in the D3D12 live draw's decode_sampler
 * (convolution as linear without mipmaps), and the ordinary codes unchanged from the engine's old decode. */
#include <stdint.h>
#include <stdio.h>
#include "rsx_sampler_filter.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)

int main(void)
{
    for (uint32_t minf = 0; minf < 8; minf++)
        for (uint32_t magf = 0; magf < 8; magf++) {
            const rsx_filter_modes m = rsx_filter_decode(minf | 0x10u /* high bits ignored */, magf | 0x18u);
            /* KZ3 2004 decode_sampler */
            const int min_linear = minf == 2 || minf == 4 || minf == 6 || minf == 7;
            const int mag_linear = magf == 2 || magf == 4;
            const int mip_linear = minf == 5 || minf == 6;
            const int mip_present = minf >= 3 && minf <= 6;
            CHECK(m.min_linear == min_linear && m.mag_linear == mag_linear && m.mip_linear == mip_linear &&
                  m.mip_present == mip_present, "min %u mag %u: %u%u%u%u", minf, magf, m.min_linear, m.mag_linear,
                  m.mip_present, m.mip_linear);
            /* the old engine decode, for every code but the convolution ones */
            if (minf != 7u && magf != 4u) {
                CHECK(m.min_linear == (minf == 2 || minf == 4 || minf == 6) && m.mag_linear == (magf == 2) &&
                      m.mip_present == (minf >= 3), "min %u mag %u differs from the old decode", minf, magf);
            }
        }
    const rsx_filter_modes conv = rsx_filter_decode(7u, 4u);
    CHECK(conv.min_linear && conv.mag_linear && !conv.mip_present, "convolution is bilinear without mipmaps");
    if (fails) { fprintf(stderr, "test_engp_filter: %d failed\n", fails); return 1; }
    printf("test_engp_filter: all passed\n");
    return 0;
}
