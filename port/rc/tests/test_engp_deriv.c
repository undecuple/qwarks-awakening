/* Host test for R&C patch 8059 (rsx_draw_engine.c eng_pipeline_get: rsx_fp_set_deriv_scale on the sample grid): a
 * fragment program with DDX/DDY drawn into an antialiased target (held at its sample grid) gets its derivatives scaled
 * by the samples per pixel, after the WPOS grid rewrite, exactly as the engine applies the two; a program without
 * DDX/DDY is left as it is.
 * engp-sources: rsx_fp_decompiler.c */
#include <stdio.h>
#include <string.h>
#include "rsx_fp_decompiler.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)

int main(void)
{
    /* the engine's grids: SET_SURFACE_FORMAT antialias gives aa_sx x aa_sy samples per pixel (A4O/ToD: 2x1) */
    const unsigned grids[4][2] = { { 2, 1 }, { 2, 2 }, { 4, 1 }, { 1, 2 } };
    for (int g = 0; g < 4; g++) {
        char text[1024];
        snprintf(text, sizeof text, "%s\nfloat4 main(float4 position : SV_Position) : SV_Target {"
                 " return float4(ddx(position.x) * _rsx_deriv_scale.x, ddy(position.y) * _rsx_deriv_scale.y, 0, 1); }\n",
                 RSX_FP_DERIV_SCALE_DECL);
        const int r = rsx_fp_set_deriv_scale(text, sizeof text, (float)grids[g][0], (float)grids[g][1]);
        char want[96];
        snprintf(want, sizeof want, "float2(%u.0, %u.0)", grids[g][0], grids[g][1]);
        CHECK(r == 1, "grid %ux%u: rewritten (%d)", grids[g][0], grids[g][1], r);
        CHECK(strstr(text, want) != NULL, "grid %ux%u: scale %s in the text", grids[g][0], grids[g][1], want);
        CHECK(strstr(text, RSX_FP_DERIV_SCALE_DECL) == NULL, "grid %ux%u: the (1, 1) declaration is gone",
              grids[g][0], grids[g][1]);
    }
    char plain[128] = "float4 main() : SV_Target { return 1; }";
    CHECK(rsx_fp_set_deriv_scale(plain, sizeof plain, 2.0f, 1.0f) == 0, "a program without DDX/DDY is untouched");
    char tight[sizeof RSX_FP_DERIV_SCALE_DECL] = RSX_FP_DERIV_SCALE_DECL;
    CHECK(rsx_fp_set_deriv_scale(tight, sizeof tight, 12.0f, 1.0f) < 0, "a rewrite that does not fit fails the program");
    if (fails) { fprintf(stderr, "test_engp_deriv: %d failed\n", fails); return 1; }
    printf("test_engp_deriv: all passed\n");
    return 0;
}
