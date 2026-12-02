/* Every public SPU helper of runtime/spu/spu_helpers.h on the same inputs, results written raw (run_spu_isa_diff_test.sh).
 * The script builds this file once per set of SPU compile flags (port/rc/CMakeLists.txt: -O2 alone, the old build;
 * RC_SPU_SSE41 = -msse4.1 -ffp-contract=off; plus RC_SPU_FMA = -mfma) and compares the outputs lane by lane, so the
 * lifted SPU code is shown to compute the same bits whichever flags it is built with.
 * The call table is generated from the header by gen_spu_isa_diff.py.
 *   usage: test_spu_isa_diff CGM NAMES_OUT RESULTS_OUT [MXCSR]
 * MXCSR (hex, optional): the SSE control word every helper runs under (R&C 2026-11-25: 0x1F80 = the host default,
 * 0x9FC0 = FTZ|DAZ, 0xFFC0 = the SPU single-precision mode of RC patch 7107, spu_fpmode.h).
 * After the generated table come the edge rows (R&C patch 7127, run_spu_isa_diff_test.sh): spu_fma/fms/fnms over the
 * whole cube of EDGE^3 (signed zeros, the smallest and largest subnormals, FLT_MIN, 1, FLT_MAX, exponent 255 = +-Inf
 * and NaN patterns, products that land in the subnormal range or overflow), and the byte permutes shufb / shufb1 /
 * the hoisted shufb1 with every control byte 0..255 in every position, rotqby/rotqbyi/shlqbyi/rotqmby/shlqby with
 * every count (and the *bi bit forms). Their names start with "edge_".
 * CGM = g_kz3_spu_slowcg (runtime spu_drain.c: 0 = default, the fma fast paths with the patch-1040 flush to zero;
 * 2 = the same fast paths without the flush, KZ3_SPU_FASTCG=1038; 1 = the old per-lane paths). */
#include "spu_context.h"
#include "spu_helpers.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xmmintrin.h>

/* The runtime's globals the helpers read, at the runtime defaults (spu_drain.c). */
int g_kz3_spu_xr = 1;      /* patch 1071: SPU extended-range single lanes on */
int g_kz3_spu_xrq = 1;     /* patch 1089 */
int g_kz3_spu_slowcg;      /* set from argv[1] */
int g_kz3_fma_stats;
int g_kz3_xr_stats;
void kz3_spu_xr_note(int op, unsigned m, const uint32_t* a, const uint32_t* b, const uint32_t* c, const uint32_t* r,
                     const void* ra) { (void)op; (void)m; (void)a; (void)b; (void)c; (void)r; (void)ra; }
void kz3_spu_fma_note(const double s[4], int ftz) { (void)s; (void)ftz; }

#define NV 4096
#define NI 64
#define NCALL 6000
static u128 V[NV];
static int IM[NI];
#include "spu_isa_diff.inc"

/* R&C patch 7127: edge rows. Row n, lane l uses triple t = 4n + l of the EDGE^3 cube (wrapping). */
static const uint32_t EDGE[] = {
    0x00000000u, 0x80000000u,             /* +0, -0 */
    0x00000001u, 0x80000001u,             /* smallest subnormals */
    0x007FFFFFu, 0x807FFFFFu,             /* largest subnormals */
    0x00800000u, 0x80800000u,             /* FLT_MIN */
    0x00800001u, 0x1F800000u,             /* FLT_MIN + ulp, 2^-64 (products of two land below FLT_MIN) */
    0x3F800000u, 0xBF800000u,             /* +-1 */
    0x3F800001u, 0x3F7FFFFFu,             /* 1 + ulp, 1 - ulp/2 (rounding midpoints in products) */
    0x3FC00000u, 0x5F800000u,             /* 1.5, 2^64 (products of two overflow) */
    0x7F7FFFFFu, 0xFF7FFFFFu,             /* +-FLT_MAX */
    0x7F800000u, 0xFF800000u,             /* exponent 255, mantissa 0 (+-Inf on the host, finite on the SPU) */
    0x7FC00000u, 0x7F800001u,             /* quiet NaN, signalling NaN pattern */
    0xFFFFFFFFu, 0x34000000u,             /* all ones, 2^-23 */
    0xB3800000u, 0x4B000001u              /* -2^-24, 2^23 + 1 */
};
enum { NE = (int)(sizeof EDGE / sizeof EDGE[0]), NE3 = NE * NE * NE };
static void edge3(int n, u128* a, u128* b, u128* c)
{
    for (int l = 0; l < 4; l++) {
        const int t = (4 * n + l) % NE3;
        a->_u32[l] = EDGE[t % NE]; b->_u32[l] = EDGE[(t / NE) % NE]; c->_u32[l] = EDGE[t / (NE * NE)];
    }
}
static u128 edge_fma(int n)  { u128 a, b, c; edge3(n, &a, &b, &c); return spu_fma(a, b, c); }
static u128 edge_fms(int n)  { u128 a, b, c; edge3(n, &a, &b, &c); return spu_fms(a, b, c); }
static u128 edge_fnms(int n) { u128 a, b, c; edge3(n, &a, &b, &c); return spu_fnms(a, b, c); }
/* every control byte value in every byte position: byte j of row n = (n + 16 j) & 0xFF (rows 0..255 cover all) */
static u128 ctl_all(int n) { u128 c; for (int j = 0; j < 16; j++) c._u8[j] = (uint8_t)(n + 16 * j); return c; }
static u128 edge_shufb(int n)  { return spu_shufb(V[n % NV], V[(n + 7) % NV], ctl_all(n)); }
static u128 edge_shufb1(int n) { return spu_shufb1(V[n % NV], ctl_all(n)); }
static u128 edge_shufb1_h(int n)
{
    static spu_context ctxv; spu_context* ctx = &ctxv;   /* SPU_SHUFB1_DEC reads ctx->gpr[n] (static: the LS is 256 KB) */
    ctx->gpr[9] = ctl_all(n);
    SPU_SHUFB1_DEC(9)
    (void)ctx;
    return spu_shufb1_h(V[n % NV], spu__sd9, ctx->gpr[9]);
}
/* counts -64..95 in the preferred word (the other words must not matter); the bit forms (*bi) take them as bits << 3 */
static u128 cnt(int n) { u128 c; for (int l = 0; l < 4; l++) c._u32[l] = (uint32_t)(n - 64 + l * 0x40); return c; }
static u128 cntb(int n) { u128 c = cnt(n); c._u32[0] = (uint32_t)((n - 64) * 8 + (n & 7)); return c; }
static u128 edge_rotqby(int n)  { return spu_rotqby(V[n % NV], cnt(n % 160)); }
static u128 edge_shlqby(int n)  { return spu_shlqby(V[n % NV], cnt(n % 160)); }
static u128 edge_rotqmby(int n) { return spu_rotqmby(V[n % NV], cnt(n % 160)); }
static u128 edge_rotqbyi(int n) { return spu_rotqbyi(V[n % NV], (n % 160) - 64); }
static u128 edge_shlqbyi(int n) { return spu_shlqbyi(V[n % NV], (n % 160) - 64); }
static u128 edge_rotqmbyi(int n) { return spu_rotqmbyi(V[n % NV], (n % 160) - 64); }
static u128 edge_rotqbybi(int n) { return spu_rotqbybi(V[n % NV], cntb(n % 160)); }
static u128 edge_shlqbybi(int n) { return spu_shlqbybi(V[n % NV], cntb(n % 160)); }
static u128 edge_rotqmbybi(int n) { return spu_rotqmbybi(V[n % NV], cntb(n % 160)); }
static const struct { const char* name; u128 (*fn)(int); } EDGES[] = {
    { "edge_spu_fma", edge_fma }, { "edge_spu_fms", edge_fms }, { "edge_spu_fnms", edge_fnms },
    { "edge_spu_shufb", edge_shufb }, { "edge_spu_shufb1", edge_shufb1 }, { "edge_spu_shufb1_h", edge_shufb1_h },
    { "edge_spu_rotqby", edge_rotqby }, { "edge_spu_shlqby", edge_shlqby }, { "edge_spu_rotqmby", edge_rotqmby },
    { "edge_spu_rotqbyi", edge_rotqbyi }, { "edge_spu_shlqbyi", edge_shlqbyi }, { "edge_spu_rotqmbyi", edge_rotqmbyi },
    { "edge_spu_rotqbybi", edge_rotqbybi }, { "edge_spu_shlqbybi", edge_shlqbybi },
    { "edge_spu_rotqmbybi", edge_rotqmbybi },
};

static uint64_t rs = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)(rs >> 16); }

int main(int argc, char** argv)
{
    if (argc != 4 && argc != 5) { fprintf(stderr, "usage: %s CGM NAMES_OUT RESULTS_OUT [MXCSR]\n", argv[0]); return 2; }
    g_kz3_spu_slowcg = atoi(argv[1]);
    const unsigned mxcsr = argc == 5 ? (unsigned)strtoul(argv[4], 0, 16) : 0x1F80u;
    /* Inputs: random bits, small and unit-range floats, float specials (zeros, subnormals, FLT_MIN, FLT_MAX, the
     * exponent-255 values the SPU treats as finite, NaN patterns), tiny floats whose products land in the subnormal
     * range (the flush-to-zero cases of fma/fms/fnms), and shuffle-control style bytes. */
    static const uint32_t special[] = { 0, 0x80000000u, 0x3F800000u, 0xBF800000u, 0x00000001u, 0x807FFFFFu, 0x007FFFFFu,
                                        0x00800000u, 0x80800000u, 0x7F7FFFFFu, 0x7F800000u, 0xFF800000u, 0x7FC00000u,
                                        0x7FFFFFFFu, 0xFFFFFFFFu, 0x4F000000u, 0xCF000000u, 0x3F000000u, 0x0000FFFFu,
                                        0xFFFF0000u, 0x00010203u, 0x80C0E0F0u, 0x1F1E1D1Cu, 0x4B000000u, 0x5F000000u };
    for (int i = 0; i < NV; i++) {
        uint32_t w[4];
        for (int j = 0; j < 4; j++) {
            const uint32_t k = rnd() % 10;
            if (k < 3) w[j] = rnd() ^ (rnd() << 16);
            else if (k < 6) { float f = ((float)(int)(rnd() % 20001) - 10000.0f) / 997.0f; memcpy(&w[j], &f, 4); }
            else if (k < 7) { float f = ((float)(rnd() % 1000) + 1.0f) / 1001.0f; memcpy(&w[j], &f, 4); }
            else if (k < 8) { float f = ((float)(int)(rnd() % 2001) - 1000.0f) * 0x1p-70f; memcpy(&w[j], &f, 4); }
            else w[j] = special[rnd() % (sizeof special / sizeof special[0])];
        }
        memcpy(&V[i], w, 16);
    }
    for (int i = 0; i < NI; i++) IM[i] = (i < 40) ? i - 8 : (int)(rnd() % 1024) - 512;
    FILE* fn = fopen(argv[2], "w");
    FILE* fr = fopen(argv[3], "wb");
    if (!fn || !fr) { perror("open"); return 1; }
    const int nc = (int)(sizeof CALLS / sizeof CALLS[0]);
    fprintf(fn, "%d\n", NCALL);
    const unsigned csr0 = _mm_getcsr();
    _mm_setcsr(mxcsr);
    for (int c = 0; c < nc; c++) {
        fprintf(fn, "%s %d\n", CALLS[c].name, CALLS[c].dbl);
        for (int n = 0; n < NCALL; n++) {
            u128 r = CALLS[c].fn(n);
            if (fwrite(&r, 16, 1, fr) != 1) { perror("write"); return 1; }
        }
    }
    for (int c = 0; c < (int)(sizeof EDGES / sizeof EDGES[0]); c++) {
        fprintf(fn, "%s 0\n", EDGES[c].name);
        for (int n = 0; n < NCALL; n++) {
            u128 r = EDGES[c].fn(n);
            if (fwrite(&r, 16, 1, fr) != 1) { perror("write"); return 1; }
        }
    }
    _mm_setcsr(csr0);
    fclose(fn);
    return fclose(fr) ? 1 : 0;
}
