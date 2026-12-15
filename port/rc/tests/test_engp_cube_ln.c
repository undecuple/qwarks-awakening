/* Host test for R&C patch 8055 (rsx_texture_layout.c rsx_texture_cube_face_stride, the draw engine's cube face step
 * and span): a swizzled cube's faces start on 128-byte boundaries, a pitch-linear (LN) cube's are not padded (7036,
 * RPCS3 get_subresources_layout_impl). Compiles the layout source itself. */
#include <stdint.h>
#include <stdio.h>
#include "rsx_texture_layout.c"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)

static uint32_t chain(uint32_t fmt, uint32_t w, uint32_t h, uint32_t levels)
{
    rsx_tex_level lv[RSX_MAX_TEXTURE_LEVELS];
    const uint32_t n = rsx_texture_mip_chain(fmt, w, h, levels, 0, lv);
    return n ? lv[n - 1].offset + lv[n - 1].tl.face_bytes : 0;
}

int main(void)
{
    const uint32_t LN = 0x20u;
    /* ToD's environment cube (7036): A8R8G8B8 swizzled 32x32, 6 mips: chain 5460, faces 5504 apart */
    CHECK(chain(0x85u, 32, 32, 6) == 5460u, "ToD chain 5460, got %u", chain(0x85u, 32, 32, 6));
    CHECK(rsx_texture_cube_face_stride(0x85u, 32, 32, 6, 0) == 5504u, "swizzled ToD cube 5504");
    CHECK(rsx_texture_cube_face_stride(0x85u | LN, 32, 32, 6, 0) == 5460u, "the same cube LN is unpadded");
    /* the host harness's --cube: 4x4 A8R8G8B8, one level, 64 bytes a face: 128 swizzled, 64 linear */
    CHECK(rsx_texture_cube_face_stride(0x85u, 4, 4, 1, 0) == 128u, "4x4 swizzled 128");
    CHECK(rsx_texture_cube_face_stride(0x85u | LN, 4, 4, 1, 0) == 64u, "4x4 linear 64");
    /* every format byte and small square size: swizzled = chain rounded up to 128, linear = chain */
    for (uint32_t f = 0x81u; f <= 0x9Fu; f++)
        for (uint32_t d = 1; d <= 64; d *= 2)
            for (uint32_t m = 1; m <= 7; m++) {
                const uint32_t sw = rsx_texture_cube_face_stride(f, d, d, m, 0);
                const uint32_t ln = rsx_texture_cube_face_stride(f | LN, d, d, m, 0);
                const uint32_t cs = chain(f, d, d, m), cl = chain(f | LN, d, d, m);
                CHECK(sw == ((cs + 127u) & ~127u), "fmt %02X %ux%u %u levels swizzled %u chain %u", f, d, d, m, sw, cs);
                CHECK(ln == cl, "fmt %02X %ux%u %u levels linear %u chain %u", f | LN, d, d, m, ln, cl);
                if (fails > 8) goto out;
            }
out:
    if (fails) { fprintf(stderr, "test_engp_cube_ln: %d failed\n", fails); return 1; }
    printf("test_engp_cube_ln: all passed\n");
    return 0;
}
