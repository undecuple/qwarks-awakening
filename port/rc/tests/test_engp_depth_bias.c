/* Host test for R&C patch 8052 (libs/video/rsx_vk_depth_bias.h): the guest polygon offset's units in steps of the
 * Vulkan device's depth format. A guest unit is 2^-16 of the depth range on Z16 and 2^-24 on Z24S8; the host step
 * is 2^-16 on D16_UNORM, 2^-24 on D24_UNORM and, for depths in [0.5, 1), 2^-24 on D32_SFLOAT. The constant factor
 * times the host step must equal the guest units times the guest step, for every pairing. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include "rsx_vk_depth_bias.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)

/* D32_SFLOAT step for a primitive whose largest depth is d (Vulkan: 2^(e - 23), e the exponent of d) */
static double float_step(double d) { int e; frexp(d, &e); return ldexp(1.0, (e - 1) - 23); }

int main(void)
{
    const int hosts[3] = { RSX_VKDB_HOST_D16, RSX_VKDB_HOST_D24, RSX_VKDB_HOST_D32F };
    const double host_step[3] = { ldexp(1.0, -16), ldexp(1.0, -24), float_step(0.75) };
    const uint32_t guests[2] = { 16u, 24u };
    const float units[6] = { 0.0f, 1.0f, -1.0f, 2.0f, 250.5f, -4096.0f };
    CHECK(host_step[2] == ldexp(1.0, -24), "a D32_SFLOAT step over [0.5, 1) is 2^-24");
    for (int h = 0; h < 3; h++)
        for (int g = 0; g < 2; g++)
            for (int u = 0; u < 6; u++) {
                const float c = rsx_vk_depth_bias_constant(units[u], guests[g], hosts[h]);
                const double want = (double)units[u] * ldexp(1.0, -(int)guests[g]);
                const double got = (double)c * host_step[h];
                CHECK(fabs(got - want) <= 1e-12 * (fabs(want) + 1e-30), "host %d guest Z%u units %g: offset %g, want %g",
                      hosts[h], guests[g], units[u], got, want);
            }
    /* the Metal backend's rule on its float target: Z24 units as they are, a Z16 unit is 256 of them */
    CHECK(rsx_vk_depth_bias_constant(3.0f, 24u, RSX_VKDB_HOST_D32F) == 3.0f, "Z24 on D32F unchanged");
    CHECK(rsx_vk_depth_bias_constant(3.0f, 16u, RSX_VKDB_HOST_D32F) == 768.0f, "Z16 on D32F x256");
    CHECK(rsx_vk_depth_bias_constant(512.0f, 24u, RSX_VKDB_HOST_D16) == 2.0f, "Z24 on /256");
    CHECK(rsx_vk_depth_bias_constant(NAN, 24u, RSX_VKDB_HOST_D24) == 0.0f, "NaN units give no offset");
    /* offset off: the engine passes 0, the bias stays enabled in the pipeline and must be exactly no offset */
    for (int h = 0; h < 3; h++)
        CHECK(rsx_vk_depth_bias_constant(0.0f, 24u, hosts[h]) == 0.0f, "off is 0 on host %d", hosts[h]);
    if (fails) { fprintf(stderr, "test_engp_depth_bias: %d failed\n", fails); return 1; }
    printf("test_engp_depth_bias: all passed\n");
    return 0;
}
