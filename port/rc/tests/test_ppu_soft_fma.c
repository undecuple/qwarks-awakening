/* Host test of runtime/ppu/ppu_soft_fma.h (R&C patch 7143): exact software fma/fmaf for builds without FMA hardware.
 *
 * Every result is compared bit for bit with an exact reference written here in plain integer arithmetic: the value
 * a*c + b is formed as a big integer N with value N * 2^-2200 (4608 bits, enough for every finite double product and
 * sum), then rounded once to the target format (nearest-even, subnormals, overflow to inf). The reference shares no
 * code with the header. run_ppu_soft_fma_test.sh also checks the reference against Python's exact Fraction
 * arithmetic on a sample (check_soft_fma_ref.py).
 *
 * Modes (argv[1]):
 *   soft N SEED   ppu_soft_fma, ppu_soft_fma_slow, ppu_soft_fmaf, ppu_soft_fmaf_slow vs the reference on N cases of
 *                 each op's hard mix; then five deliberately wrong variants (negative controls) must each mismatch.
 *                 Exit 0 = PASS.
 *   lib N SEED    the C library's fma/fmaf (no -mfma: a software routine) vs the reference, per input kind. Report
 *                 only (exit 0); NaN results compare as "is NaN" (the payload rule is the library's).
 *   dump N SEED   N double and N float cases with the reference result, hex, for the Python cross-check.
 *   bench N       ns per call, single thread: library fma/fmaf (the old code), the old vmx_fmaf (fast path + library
 *                 fmaf), ppu_soft_fma / ppu_soft_fmaf on fast-path and on slow-path inputs.
 * No game data. Built without -mfma (the header refuses nothing with it, but then the callers use hardware fma). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "ppu_soft_fma.h"
#include "ppu_vmx.h"   /* vmaddfp / vnmsubfp through the patched vmx_fmaf */

#ifdef _WIN32
#include <windows.h>
static double now_ns(void)
{
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1e9 / (double)f.QuadPart;
}
#else
#include <time.h>
static double now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e9 + (double)t.tv_nsec;
}
#endif

static uint64_t d2u(double x) { uint64_t u; memcpy(&u, &x, 8); return u; }
static double u2d(uint64_t u) { double x; memcpy(&x, &u, 8); return x; }
static uint32_t f2u(float x) { uint32_t u; memcpy(&u, &x, 4); return u; }
static float u2f(uint32_t u) { float x; memcpy(&x, &u, 4); return x; }

/* ------------------------------------------------------------------ exact reference (integers only) */
#define RW 72        /* words: 4608 bits */
#define RS 2200      /* value = N * 2^-RS */
typedef struct { uint64_t w[RW]; } big;

static void big_place(big *x, uint64_t hi, uint64_t lo, int sh) /* x = (hi:lo) << sh, sh >= 0 */
{
    memset(x, 0, sizeof *x);
    uint64_t v[2] = { lo, hi };
    for (int k = 0; k < 2; k++) {
        if (!v[k]) continue;
        int bit = sh + 64 * k, wi = bit / 64, bo = bit % 64;
        x->w[wi] |= v[k] << bo;
        if (bo) x->w[wi + 1] |= v[k] >> (64 - bo);
    }
}
static int big_cmp(const big *a, const big *b)
{
    for (int i = RW - 1; i >= 0; i--)
        if (a->w[i] != b->w[i]) return a->w[i] < b->w[i] ? -1 : 1;
    return 0;
}
static void big_add(big *a, const big *b)
{
    uint64_t c = 0;
    for (int i = 0; i < RW; i++) {
        uint64_t s = a->w[i] + c, c1 = s < c;
        uint64_t t = s + b->w[i], c2 = t < s;
        a->w[i] = t; c = c1 | c2;
    }
}
static void big_sub(big *a, const big *b) /* a >= b */
{
    uint64_t br = 0;
    for (int i = 0; i < RW; i++) {
        uint64_t s = a->w[i] - b->w[i], b1 = a->w[i] < b->w[i];
        uint64_t t = s - br, b2 = s < br;
        a->w[i] = t; br = b1 | b2;
    }
}
static int big_top(const big *x)
{
    for (int i = RW - 1; i >= 0; i--)
        if (x->w[i]) { int b = 63; while (!((x->w[i] >> b) & 1)) b--; return 64 * i + b; }
    return -1;
}
static int big_bit(const big *x, int i) { return i < 0 ? 0 : (int)((x->w[i / 64] >> (i % 64)) & 1); }
static int big_any_below(const big *x, int i) /* any bit with index < i */
{
    if (i <= 0) return 0;
    const int w = i / 64, b = i % 64;
    for (int k = 0; k < w; k++) if (x->w[k]) return 1;
    return b && (x->w[w] & ((1ULL << b) - 1)) != 0;
}
static uint64_t big_field(const big *x, int lo, int n) /* bits lo .. lo+n-1, n <= 63 */
{
    uint64_t r = 0;
    for (int k = n - 1; k >= 0; k--) r = r << 1 | (uint64_t)big_bit(x, lo + k);
    return r;
}

/* round (neg) N * 2^-RS once: precision p, normal exponents emin..emax; returns sign|exponent|fraction bits */
static uint64_t ref_round(int neg, const big *N, int p, int emin, int emax, int ebits)
{
    const uint64_t sign = neg ? 1ULL << (p - 1 + ebits) : 0;
    const uint64_t inf = ((1ULL << ebits) - 1) << (p - 1);
    int T = big_top(N);
    int E = T - RS;
    if (E > emax) return sign | inf;
    int q = (E >= emin ? E : emin) - (p - 1);   /* exponent of the last kept bit */
    int qi = q + RS;
    int n = T - qi + 1;                          /* kept bits, <= p (or <= 0) */
    uint64_t mant = n > 0 ? big_field(N, qi, n) : 0;
    int rb = big_bit(N, qi - 1), st = big_any_below(N, qi - 1);
    if (rb && (st || (mant & 1))) mant++;
    if (E >= emin) {
        if (mant >> p) { mant >>= 1; E++; }
        if (E > emax) return sign | inf;
        return sign | ((uint64_t)(E + (1 << (ebits - 1)) - 1) << (p - 1)) | (mant & ((1ULL << (p - 1)) - 1));
    }
    return sign | mant;                          /* subnormal; a carry to 2^(p-1) is the smallest normal */
}

/* exact a*c + b for doubles; NaN: first of a, b, c quieted; invalid: +default QNaN */
static uint64_t ref_fma64(uint64_t ua, uint64_t uc, uint64_t ub)
{
    const uint64_t S = 1ULL << 63, EXP = 0x7FFULL << 52, FR = (1ULL << 52) - 1, QB = 1ULL << 51;
    int na = (ua & EXP) == EXP && (ua & FR), nb = (ub & EXP) == EXP && (ub & FR), nc = (uc & EXP) == EXP && (uc & FR);
    if (na) return ua | QB;
    if (nb) return ub | QB;
    if (nc) return uc | QB;
    int ia = (ua & ~S) == EXP, ic = (uc & ~S) == EXP, ib = (ub & ~S) == EXP;
    int za = !(ua & ~S), zc = !(uc & ~S), zb = !(ub & ~S);
    int sp = (int)((ua ^ uc) >> 63), sb = (int)(ub >> 63);
    if (ia || ic) {
        if (za || zc) return 0x7FF8000000000000ULL;
        if (ib && sb != sp) return 0x7FF8000000000000ULL;
        return ((uint64_t)sp << 63) | EXP;
    }
    if (ib) return ub;
    if ((za || zc) && zb) return (uint64_t)(sp & sb) << 63;
    big P, B;
    int pz = za || zc;
    if (!pz) {
        uint64_t ma = (ua & FR) | ((ua & EXP) ? 1ULL << 52 : 0), mc = (uc & FR) | ((uc & EXP) ? 1ULL << 52 : 0);
        int xa = (ua & EXP) ? (int)((ua >> 52) & 0x7FF) - 1075 : -1074;
        int xc = (uc & EXP) ? (int)((uc >> 52) & 0x7FF) - 1075 : -1074;
        unsigned __int128 pr = (unsigned __int128)ma * mc;
        big_place(&P, (uint64_t)(pr >> 64), (uint64_t)pr, xa + xc + RS);
    } else memset(&P, 0, sizeof P);
    if (!zb) {
        uint64_t mb = (ub & FR) | ((ub & EXP) ? 1ULL << 52 : 0);
        int xb = (ub & EXP) ? (int)((ub >> 52) & 0x7FF) - 1075 : -1074;
        big_place(&B, 0, mb, xb + RS);
    } else memset(&B, 0, sizeof B);
    int neg;
    if (sp == sb) { big_add(&P, &B); neg = sp; }
    else {
        int c = big_cmp(&P, &B);
        if (c == 0) return 0;                            /* exact cancellation: +0 */
        if (c > 0) { big_sub(&P, &B); neg = sp; } else { big_sub(&B, &P); P = B; neg = sb; }
    }
    return ref_round(neg, &P, 53, -1022, 1023, 11);
}

/* exact x*z + y for floats; NaN: first of x, y, z quieted; invalid: +default QNaN */
static uint32_t ref_fma32(uint32_t ux, uint32_t uz, uint32_t uy)
{
    const uint32_t S = 1u << 31, EXP = 0xFFu << 23, FR = (1u << 23) - 1, QB = 1u << 22;
    int nx = (ux & EXP) == EXP && (ux & FR), ny = (uy & EXP) == EXP && (uy & FR), nz = (uz & EXP) == EXP && (uz & FR);
    if (nx) return ux | QB;
    if (ny) return uy | QB;
    if (nz) return uz | QB;
    int ix = (ux & ~S) == EXP, iz = (uz & ~S) == EXP, iy = (uy & ~S) == EXP;
    int zx = !(ux & ~S), zz = !(uz & ~S), zy = !(uy & ~S);
    int sp = (int)((ux ^ uz) >> 31), sy = (int)(uy >> 31);
    if (ix || iz) {
        if (zx || zz) return 0x7FC00000u;
        if (iy && sy != sp) return 0x7FC00000u;
        return ((uint32_t)sp << 31) | EXP;
    }
    if (iy) return uy;
    if ((zx || zz) && zy) return (uint32_t)(sp & sy) << 31;
    big P, B;
    if (!(zx || zz)) {
        uint64_t mx = (ux & FR) | ((ux & EXP) ? 1u << 23 : 0), mz = (uz & FR) | ((uz & EXP) ? 1u << 23 : 0);
        int ex = (ux & EXP) ? (int)((ux >> 23) & 0xFF) - 150 : -149;
        int ez = (uz & EXP) ? (int)((uz >> 23) & 0xFF) - 150 : -149;
        big_place(&P, 0, mx * mz, ex + ez + RS);
    } else memset(&P, 0, sizeof P);
    if (!zy) {
        uint64_t my = (uy & FR) | ((uy & EXP) ? 1u << 23 : 0);
        int ey = (uy & EXP) ? (int)((uy >> 23) & 0xFF) - 150 : -149;
        big_place(&B, 0, my, ey + RS);
    } else memset(&B, 0, sizeof B);
    int neg;
    if (sp == sy) { big_add(&P, &B); neg = sp; }
    else {
        int c = big_cmp(&P, &B);
        if (c == 0) return 0;
        if (c > 0) { big_sub(&P, &B); neg = sp; } else { big_sub(&B, &P); P = B; neg = sy; }
    }
    return (uint32_t)ref_round(neg, &P, 24, -126, 127, 8);
}

/* ------------------------------------------------------------------ inputs */
static uint64_t rs;
static uint64_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
static int rint_in(int lo, int hi) { return lo + (int)(rnd() % (uint64_t)(hi - lo + 1)); }
static uint64_t rsign64(void) { return (rnd() & 1) << 63; }
static uint32_t rsign32(void) { return (uint32_t)(rnd() & 1) << 31; }
/* double with unbiased exponent E (normal range) and random fraction */
static uint64_t dE(int E) { return rsign64() | (uint64_t)(E + 1023) << 52 | (rnd() & 0xFFFFFFFFFFFFFULL); }
static uint64_t dbits_finite(void) { uint64_t u; do u = rnd(); while (((u >> 52) & 0x7FF) == 0x7FF); return u; }
static uint32_t fE(int E) { return rsign32() | (uint32_t)(E + 127) << 23 | (uint32_t)(rnd() & 0x7FFFFF); }
static uint32_t fbits_finite(void) { uint32_t u; do u = (uint32_t)rnd(); while (((u >> 23) & 0xFF) == 0xFF); return u; }
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
/* 2^E (mode 0), 2^E (1 + 2^-k) (mode 1, k <= 52), 2^E (1 - 2^-k) (mode 2, k <= 53), positive */
static uint64_t dnear1(int E, int mode, int k)
{
    if (mode == 1 && k <= 52) return (uint64_t)(E + 1023) << 52 | 1ULL << (52 - k);
    if (mode == 2) return (uint64_t)(E + 1022) << 52 | ((1ULL << 52) - (1ULL << (53 - k)));
    return (uint64_t)(E + 1023) << 52;
}
/* one ulp step of a finite double away from (+1) or toward (-1) zero */
static uint64_t dstep(uint64_t u, int k) { return u + (uint64_t)(int64_t)k; }

static const uint64_t DSPEC[] = { 0x7FF0000000000000ULL, 0xFFF0000000000000ULL, 0x7FF8000000000000ULL,
    0xFFF8000000000123ULL, 0x7FF0000000000001ULL /* sNaN */, 0x0000000000000000ULL, 0x8000000000000000ULL,
    0x0000000000000001ULL, 0x000FFFFFFFFFFFFFULL, 0x0010000000000000ULL, 0x7FEFFFFFFFFFFFFFULL, 0x3FF0000000000000ULL };
static const uint32_t FSPEC[] = { 0x7F800000u, 0xFF800000u, 0x7FC00000u, 0xFFC00123u, 0x7F800001u /* sNaN */,
    0x00000000u, 0x80000000u, 0x00000001u, 0x007FFFFFu, 0x00800000u, 0x7F7FFFFFu, 0x3F800000u };

#define DKINDS 13
static const char *DKIND[DKINDS] = { "random-bits", "mid-exp", "near-1", "cancel", "tie/near-tie", "subnormal-result",
    "subnormal-input", "overflow", "exp-gap", "zeros", "inf/nan", "float-valued", "window-edge" };

static void gen64(int kind, uint64_t *a, uint64_t *c, uint64_t *b)
{
    switch (kind) {
    case 0: *a = dbits_finite(); *c = dbits_finite(); *b = dbits_finite(); break;
    case 1: *a = dE(rint_in(-30, 30)); *c = dE(rint_in(-30, 30)); *b = dE(rint_in(-60, 60)); break;
    case 2: *a = dE(rint_in(-1, 0)); *c = dE(rint_in(-1, 0)); *b = rsign64() | 0x3FF0000000000000ULL;
            if (rnd() & 1) *b = dstep(*b, rint_in(-3, 3)) ^ (1ULL << 63); break;
    case 3: { *a = dE(rint_in(-200, 200)); *c = dE(rint_in(-200, 200));
              double p = u2d(*a) * u2d(*c); *b = dstep(d2u(-p), rint_in(-4, 4)); } break;
    case 4: { /* a*c = ulp(b)/2 (1 +- 2^-k1)(1 +- 2^-k2): at or within a tiny distance of b's rounding midpoint */
              int EB = rint_in(-400, 400), Ea = rint_in(-200, 200);
              *b = dE(EB);
              *a = dnear1(Ea, rint_in(0, 2), rint_in(1, 53)) | rsign64();
              *c = dnear1(EB - 53 - Ea, rint_in(0, 2), rint_in(1, 53)) | rsign64(); } break;
    case 5: { int Ep = rint_in(-1130, -990), Ea = rint_in(-560, -430);
              *a = dE(Ea); *c = dE(Ep - Ea);
              int m = rint_in(0, 2);
              if (m == 0) *b = 0x000FFFFFFFFFFFFFULL & rnd();
              else if (m == 1) *b = dstep(d2u(-(u2d(*a) * u2d(*c))), rint_in(-2, 2));
              else *b = dE(rint_in(-1022, -1000));
              *b ^= rsign64(); } break;
    case 6: *a = (rnd() & 1) ? (rnd() & 0x800FFFFFFFFFFFFFULL) : dE(rint_in(-100, 1023));
            *c = (rnd() & 1) ? (rnd() & 0x800FFFFFFFFFFFFFULL) : dE(rint_in(-100, 1023));
            *b = (rnd() & 1) ? (rnd() & 0x800FFFFFFFFFFFFFULL) : dE(rint_in(-1022, -900)); break;
    case 7: { int Ep = rint_in(1015, 1030), Ea = rint_in(500, 530);
              *a = dE(Ea); *c = dE(Ep - Ea);
              int m = rint_in(0, 2);
              if (m == 0) *b = dE(rint_in(1015, 1023));
              else if (m == 1) *b = 0x7FEFFFFFFFFFFFFFULL ^ rsign64();
              else *b = dE(rint_in(900, 1023)); } break;
    case 8: if (rnd() & 1) { /* a tiny product under a big addend */
                int Eb = rint_in(0, 1023), Ep = clampi(Eb - rint_in(54, 2100), -2044, 2046), Ea = clampi(Ep / 2, -1022, 1023);
                *b = dE(Eb); *a = dE(Ea); *c = dE(clampi(Ep - Ea, -1022, 1023));
            } else { *a = dE(rint_in(0, 500)); *c = dE(rint_in(0, 500)); *b = dE(rint_in(-1022, -100)); } break;
    case 9: { int m = rint_in(0, 3);
              if (m == 0) { *a = rsign64(); *c = dbits_finite(); *b = rsign64(); }
              else if (m == 1) { *a = dE(rint_in(-50, 50)); *c = rsign64(); *b = (rnd() & 1) ? rsign64() : dbits_finite(); }
              else { /* short significands: exact product, b = -product exactly */
                  *a = dE(rint_in(-300, 300)) & ~0x3FFFFFFFULL; *c = dE(rint_in(-300, 300)) & ~0x3FFFFFFFULL;
                  *b = d2u(-(u2d(*a) * u2d(*c))); } } break;
    case 10: *a = (rnd() % 3) ? DSPEC[rnd() % 12] : dbits_finite(); *c = (rnd() % 3) ? DSPEC[rnd() % 12] : dbits_finite();
             *b = (rnd() % 3) ? DSPEC[rnd() % 12] : dbits_finite(); break;
    case 11: if (rnd() & 1) {   /* float-valued as lfs loads them */
                 *a = d2u((double)u2f(fE(rint_in(-60, 60)))); *c = d2u((double)u2f(fE(rint_in(-60, 60))));
                 *b = d2u((double)u2f(fE(rint_in(-90, 90))));
             } else {           /* 24-bit significands over the whole exponent range: the exact-product path's edges */
                 static const int sum_edge[] = { -1028, -1029, -1027, 1022, 1023, 1021, -1060, 1040 };
                 int Ea = rint_in(-1022, 1023), Es = (rnd() & 1) ? sum_edge[rnd() % 8] : rint_in(-2044, 2046);
                 *a = dE(Ea) & ~0x1FFFFFFFULL; *c = dE(clampi(Es - Ea, -1022, 1023)) & ~0x1FFFFFFFULL;
                 int m = rint_in(0, 3);
                 if (m == 0) *b = dbits_finite();
                 else if (m == 1) *b = dstep(d2u(-(u2d(*a) * u2d(*c))), rint_in(-2, 2));
                 else if (m == 2) *b = rnd() & 0x800FFFFFFFFFFFFFULL;
                 else *b = DSPEC[rnd() % 12];
             } break;
    default: { /* the fast-path window's edges, one step in and one out */
             static const int ea_edge[] = { 995, 996, 994, -1022, -1021 };
             static const int sum_edge[] = { -918, -919, -917, 1020, 1021, 1019, -970, -1100 };
             static const int eb_edge[] = { -970, -971, -969, 1021, 1022, 1023, -1022 };
             int Ea = ea_edge[rnd() % 5], Es = sum_edge[rnd() % 8];
             if (rnd() & 1) Ea = rint_in(-1022, 995);
             int Ec = clampi(Es - Ea, -1022, 1023);
             *a = dE(Ea); *c = dE(Ec);
             int m = rint_in(0, 2);
             if (m == 0) *b = dE(eb_edge[rnd() % 7]);
             else if (m == 1) *b = dstep(d2u(-(u2d(*a) * u2d(*c))), rint_in(-2, 2));
             else *b = dE(clampi(Ea + Ec - rint_in(0, 60), -1022, 1023));
             if (rnd() & 1) { uint64_t t = *a; *a = *c; *c = t; } }
    }
}

#define FKINDS 12
static const char *FKIND[FKINDS] = { "random-bits", "mid-exp", "near-1", "cancel", "tie/near-tie", "subnormal-result",
    "subnormal-input", "overflow", "exp-gap", "zeros", "inf/nan", "lifted-like" };

static uint32_t fnear1(int E, int mode, int k) /* as dnear1, float: mode 1 k <= 23, mode 2 k <= 24 */
{
    if (mode == 1 && k <= 23) return (uint32_t)(E + 127) << 23 | 1u << (23 - k);
    if (mode == 2) return (uint32_t)(E + 126) << 23 | ((1u << 23) - (1u << (24 - k)));
    return (uint32_t)(E + 127) << 23;
}
static void gen32(int kind, uint32_t *x, uint32_t *z, uint32_t *y)
{
    switch (kind) {
    case 0: *x = fbits_finite(); *z = fbits_finite(); *y = fbits_finite(); break;
    case 1: *x = fE(rint_in(-20, 20)); *z = fE(rint_in(-20, 20)); *y = fE(rint_in(-40, 40)); break;
    case 2: *x = fE(rint_in(-1, 0)); *z = fE(rint_in(-1, 0)); *y = rsign32() | 0x3F800000u;
            if (rnd() & 1) *y = (*y + (uint32_t)rint_in(-3, 3)) ^ 0x80000000u; break;
    case 3: { *x = fE(rint_in(-40, 40)); *z = fE(rint_in(-40, 40));
              float p = (float)((double)u2f(*x) * (double)u2f(*z)); *y = f2u(-p) + (uint32_t)rint_in(-4, 4); } break;
    case 4: { /* x*z = ulp(y)/2 (1 +- 2^-k1)(1 +- 2^-k2): at or within a tiny distance of y's rounding midpoint */
              int EY = rint_in(-60, 60), Ex = rint_in(-30, 30);
              *y = fE(EY);
              if (rnd() & 1) { /* the double-rounding trap: (1 + 2^-k)(1 - 2^-k) = 1 - 2^-2k, 2^-2k below the double's
                                  precision, so x*z + y rounds in double onto the float midpoint (k >= 15) */
                  int k = rint_in(15, 23), sw = (int)(rnd() & 1);
                  *x = fnear1(Ex, sw ? 2 : 1, k) | rsign32();
                  *z = fnear1(EY - 24 - Ex, sw ? 1 : 2, k) | rsign32();
              } else {
                  *x = fnear1(Ex, rint_in(0, 2), rint_in(1, 24)) | rsign32();
                  *z = fnear1(EY - 24 - Ex, rint_in(0, 2), rint_in(1, 24)) | rsign32();
              } } break;
    case 5: { int Ep = rint_in(-170, -120), Ex = rint_in(-90, -60);
              *x = fE(Ex); *z = fE(Ep - Ex);
              int m = rint_in(0, 2);
              if (m == 0) *y = (uint32_t)rnd() & 0x007FFFFFu;
              else if (m == 1) *y = f2u(-(float)((double)u2f(*x) * (double)u2f(*z))) + (uint32_t)rint_in(-2, 2);
              else *y = fE(rint_in(-126, -110));
              *y ^= rsign32(); } break;
    case 6: *x = (rnd() & 1) ? ((uint32_t)rnd() & 0x807FFFFFu) : fE(rint_in(-20, 127));
            *z = (rnd() & 1) ? ((uint32_t)rnd() & 0x807FFFFFu) : fE(rint_in(-20, 127));
            *y = (rnd() & 1) ? ((uint32_t)rnd() & 0x807FFFFFu) : fE(rint_in(-126, -100)); break;
    case 7: { int Ep = rint_in(120, 135), Ex = rint_in(60, 70);
              *x = fE(Ex); *z = fE(Ep - Ex);
              int m = rint_in(0, 2);
              if (m == 0) *y = fE(rint_in(120, 127));
              else if (m == 1) *y = 0x7F7FFFFFu ^ rsign32();
              else *y = fE(rint_in(100, 127)); } break;
    case 8: if (rnd() & 1) { *y = fE(rint_in(0, 127)); *x = fE(rint_in(-126, -40)); *z = fE(rint_in(-126, -40)); }
            else { *x = fE(rint_in(0, 63)); *z = fE(rint_in(0, 63)); *y = fE(rint_in(-126, -30)); } break;
    case 9: { int m = rint_in(0, 2);
              if (m == 0) { *x = rsign32(); *z = fbits_finite(); *y = rsign32(); }
              else if (m == 1) { *x = fE(rint_in(-20, 20)); *z = rsign32(); *y = (rnd() & 1) ? rsign32() : fbits_finite(); }
              else { *x = fE(rint_in(-30, 30)) & ~0xFFFu; *z = fE(rint_in(-30, 30)) & ~0xFFFu;
                     *y = f2u(-(float)((double)u2f(*x) * (double)u2f(*z))); } } break;
    case 10: *x = (rnd() % 3) ? FSPEC[rnd() % 12] : fbits_finite(); *z = (rnd() % 3) ? FSPEC[rnd() % 12] : fbits_finite();
             *y = (rnd() % 3) ? FSPEC[rnd() % 12] : fbits_finite(); break;
    default: /* lifted-like: vector maths around +-1000 with matrix-sized coefficients */
             *x = fE(rint_in(-8, 10)); *z = fE(rint_in(-8, 2)); *y = fE(rint_in(-10, 12)); break;
    }
}

/* ------------------------------------------------------------------ variants under test */
typedef double (*fma64_fn)(double, double, double);
typedef float (*fma32_fn)(float, float, float);

static double t_soft(double a, double c, double b) { return ppu_soft_fma(a, c, b); }
static double t_soft_slow(double a, double c, double b) { return ppu_soft_fma_slow(a, c, b); }
static float t_softf(float x, float z, float y) { return ppu_soft_fmaf(x, z, y); }
static float t_softf_slow(float x, float z, float y) { return ppu_soft_fmaf_slow(x, z, y); }

/* negative controls: each must disagree with the reference somewhere */
static double m_unfused(double a, double c, double b) { volatile double p = a * c; return p + b; }
static double m_no_odd(double a, double c, double b) /* the fast path with plain RN instead of round-to-odd */
{
    if (!isfinite(a) || !isfinite(c) || !isfinite(b) || a == 0 || c == 0) return ppu_soft_fma_slow(a, c, b);
    const double split = 134217729.0, uh = a * c;
    double t = split * a; const double ah = t - (t - a), al = a - ah;
    t = split * c; const double ch = t - (t - c), cl = c - ch;
    const double ul = ((ah * ch - uh) + ah * cl + al * ch) + al * cl;
    const double th = b + uh; double bv = th - b; const double tl = (b - (th - bv)) + (uh - bv);
    return th + (tl + ul);
}
static double m_short_no_range(double a, double c, double b) /* the exact-product path without its exponent range */
{
    if (!((d2u(a) | d2u(c)) & 0x1FFFFFFFULL) && isfinite(a) && isfinite(c)) return a * c + b;
    return ppu_soft_fma(a, c, b);
}
static float m_f_no_mid(float x, float z, float y) /* the fast path without its midpoint test */
{
    const double s = (double)x * (double)z + (double)y;
    uint64_t u; memcpy(&u, &s, 8);
    const uint32_t e = (uint32_t)(u >> 52) & 0x7FFu;
    if (e - (1023u - 126u) < 254u) return (float)s;
    return ppu_soft_fmaf_slow(x, z, y);
}
static float m_f_slow_no_odd(float x, float z, float y) /* the slow path rounding s, not RO(s + e) */
{
    if (!isfinite(x) || !isfinite(z) || !isfinite(y)) return ppu_soft_fmaf_slow(x, z, y);
    return (float)((double)x * (double)z + (double)y);
}

/* library calls through volatile pointers: no constant folding, no inlining */
static double (*volatile lib_fma)(double, double, double) = fma;
static float (*volatile lib_fmaf)(float, float, float) = fmaf;
static double t_lib(double a, double c, double b) { return lib_fma(a, c, b); }
static float t_libf(float x, float z, float y) { return lib_fmaf(x, z, y); }

static int is_nan64(uint64_t u) { return (u & 0x7FF0000000000000ULL) == 0x7FF0000000000000ULL && (u & 0xFFFFFFFFFFFFFULL); }
static int is_nan32(uint32_t u) { return (u & 0x7F800000u) == 0x7F800000u && (u & 0x7FFFFFu); }

/* lax = 1: NaN compares as "is NaN" (library check); zero-sign-only mismatches are counted separately */
static long run64(const char *name, fma64_fn f, long n, uint64_t seed, int lax, int quiet, long *zsign_out)
{
    long bad[DKINDS] = { 0 }, tot = 0, zsign = 0, shown = 0;
    rs = seed;
    for (long i = 0; i < n; i++) {
        int k = (int)(i % DKINDS);
        uint64_t a, c, b;
        gen64(k, &a, &c, &b);
        uint64_t r = ref_fma64(a, c, b), g = d2u(f(u2d(a), u2d(c), u2d(b)));
        if (r == g) continue;
        if (lax && is_nan64(r) && is_nan64(g)) continue;
        if (((r | g) << 1) == 0) { zsign++; continue; }
        bad[k]++; tot++;
        if (!quiet && shown < 4) {
            shown++;
            printf("    %s mismatch [%s]: a=%a c=%a b=%a -> %a, exact %a\n", name, DKIND[k], u2d(a), u2d(c), u2d(b), u2d(g), u2d(r));
        }
    }
    if (!quiet) {
        printf("  %-22s %ld cases: %ld mismatch (%.3f %%)%s", name, n, tot, 100.0 * tot / n, tot ? " by kind:" : "");
        for (int k = 0; k < DKINDS; k++) if (bad[k]) printf(" %s %ld/%ld", DKIND[k], bad[k], n / DKINDS);
        printf("%s\n", zsign ? "" : "");
        if (zsign) printf("  %-22s zero-sign-only mismatches: %ld\n", name, zsign);
    }
    if (zsign_out) *zsign_out = zsign;
    return tot + (lax ? 0 : zsign);
}
static long run32(const char *name, fma32_fn f, long n, uint64_t seed, int lax, int quiet, long *zsign_out)
{
    long bad[FKINDS] = { 0 }, tot = 0, zsign = 0, shown = 0;
    rs = seed;
    for (long i = 0; i < n; i++) {
        int k = (int)(i % FKINDS);
        uint32_t x, z, y;
        gen32(k, &x, &z, &y);
        uint32_t r = ref_fma32(x, z, y), g = f2u(f(u2f(x), u2f(z), u2f(y)));
        if (r == g) continue;
        if (lax && is_nan32(r) && is_nan32(g)) continue;
        if (((r | g) << 1) == 0) { zsign++; continue; }
        bad[k]++; tot++;
        if (!quiet && shown < 4) {
            shown++;
            printf("    %s mismatch [%s]: x=%a z=%a y=%a -> %a, exact %a\n", name, FKIND[k], (double)u2f(x), (double)u2f(z),
                   (double)u2f(y), (double)u2f(g), (double)u2f(r));
        }
    }
    if (!quiet) {
        printf("  %-22s %ld cases: %ld mismatch (%.3f %%)%s", name, n, tot, 100.0 * tot / n, tot ? " by kind:" : "");
        for (int k = 0; k < FKINDS; k++) if (bad[k]) printf(" %s %ld/%ld", FKIND[k], bad[k], n / FKINDS);
        printf("\n");
        if (zsign) printf("  %-22s zero-sign-only mismatches: %ld\n", name, zsign);
    }
    if (zsign_out) *zsign_out = zsign;
    return tot + (lax ? 0 : zsign);
}

/* reference self-checks on hand-made cases (exact by construction) */
static int ref_selftest(void)
{
    int bad = 0;
#define CK64(a, c, b, want) do { uint64_t r_ = ref_fma64(d2u(a), d2u(c), d2u(b)); if (r_ != d2u(want)) { bad++; \
    printf("  FAIL: ref fma(%a, %a, %a) = %a, want %a\n", (double)(a), (double)(c), (double)(b), u2d(r_), (double)(want)); } } while (0)
    CK64(2.0, 3.0, 1.0, 7.0);
    CK64(1.0 + 0x1p-52, 1.0 - 0x1p-52, -1.0, -0x1p-104);          /* fused residual */
    CK64(0x1p-1074, 0.5, 0.0, 0.0);                                /* half of the smallest subnormal: tie to even 0 */
    CK64(0x1.8p-1074, 0.5, 0.0, 0x1p-1074);                        /* 0.75 ulp: up */
    CK64(0x3p-1074, 0.5, 0.0, 0x2p-1074);                          /* 1.5 ulp: tie to even 2 */
    CK64(0x1.fffffffffffffp1023, 2.0, -0x1.fffffffffffffp1023, 0x1.fffffffffffffp1023); /* overflowing product, finite */
    CK64(0x1.fffffffffffffp1023, 1.0, 0x1p970, INFINITY);           /* max + half ulp: tie to even -> inf */
    CK64(0x1.fffffffffffffp1023, 1.0, 0x1.fffffffffffffp969, 0x1.fffffffffffffp1023);
    CK64(-0.0, 1.0, -0.0, -0.0);
    CK64(-0.0, 1.0, 0.0, 0.0);
    CK64(1.0, 1.0, -1.0, 0.0);
    CK64(1.0, 0x1p-53, 1.0, 1.0);                                  /* exact tie to even */
    CK64(1.0 + 0x1p-52, 0x1p-53, 1.0, 1.0 + 0x1p-52);               /* just above the tie */
    CK64(1.0 - 0x1p-53, 0x1p-53, 1.0, 1.0);                          /* just below the tie */
#define CK32(x, z, y, want) do { uint32_t r_ = ref_fma32(f2u(x), f2u(z), f2u(y)); if (r_ != f2u(want)) { bad++; \
    printf("  FAIL: ref fmaf(%a, %a, %a) = %a, want %a\n", (double)(x), (double)(z), (double)(y), (double)u2f(r_), (double)(want)); } } while (0)
    CK32(2.0f, 3.0f, 1.0f, 7.0f);
    CK32(1.0f, 0x1p-24f, 1.0f, 1.0f);
    CK32(1.0f + 0x1p-23f, 0x1p-24f, 1.0f, 1.0f + 0x1p-23f);        /* just above the tie: up */
    CK32(0x1p-149f, 0.5f, 0.0f, 0.0f);
    CK32(0x1.fffffep127f, 2.0f, -0x1.fffffep127f, 0x1.fffffep127f);
    CK32(0x1.fffffep127f, 1.0f, 0x1p103f, INFINITY);
    CK32(-0.0f, 1.0f, -0.0f, -0.0f);
    CK32(1.0f - 0x1p-24f, 0x1p-24f, 1.0f, 1.0f);
    return bad;
}

static void dump(long n, uint64_t seed)
{
    rs = seed;
    for (long i = 0; i < n; i++) {
        uint64_t a, c, b; gen64((int)(i % DKINDS), &a, &c, &b);
        printf("d %016llx %016llx %016llx %016llx\n", (unsigned long long)a, (unsigned long long)c, (unsigned long long)b,
               (unsigned long long)ref_fma64(a, c, b));
    }
    for (long i = 0; i < n; i++) {
        uint32_t x, z, y; gen32((int)(i % FKINDS), &x, &z, &y);
        printf("f %08x %08x %08x %08x\n", x, z, y, ref_fma32(x, z, y));
    }
}

/* the old vmx_fmaf (upstream, before 7143): fast path + library fmaf */
static inline float old_vmx_fmaf(float x, float z, float y)
{
    const double s = (double)x * (double)z + (double)y;
    uint64_t u; memcpy(&u, &s, sizeof u);
    const uint32_t e = (uint32_t)(u >> 52) & 0x7FFu;
    if ((u & 0x1FFFFFFFull) != 0x10000000ull && e - (1023u - 126u) < 254u) return (float)s;
    return lib_fmaf(x, z, y);
}
static float t_oldvmx(float x, float z, float y) { return old_vmx_fmaf(x, z, y); }

#define BENCH64(label, expr) do { double t0 = now_ns(); double acc = 0; \
    for (int rep = 0; rep < reps; rep++) for (int i = 0; i < M; i++) { const double a = A[i], c = C[i], b = B[i]; acc += (expr); } \
    double t1 = now_ns(); sink += acc; printf("  %-44s %7.2f ns/call\n", label, (t1 - t0) / ((double)M * reps)); } while (0)
#define BENCH32(label, expr) do { double t0 = now_ns(); float acc = 0; \
    for (int rep = 0; rep < reps; rep++) for (int i = 0; i < M; i++) { const float x = X[i], z = Z[i], y = Y[i]; acc += (expr); } \
    double t1 = now_ns(); sink += acc; printf("  %-44s %7.2f ns/call\n", label, (t1 - t0) / ((double)M * reps)); } while (0)

static volatile double sink;
static void bench(long n)
{
    enum { M = 4096 };
    static double A[M], C[M], B[M];
    static float X[M], Z[M], Y[M];
    int reps = (int)(n / M); if (reps < 1) reps = 1;
    printf("bench: %d calls per row, single thread\n", M * reps);
    /* fast-path doubles: mid exponents, full significands */
    rs = 99;
    for (int i = 0; i < M; i++) { A[i] = u2d(dE(rint_in(-30, 30))); C[i] = u2d(dE(rint_in(-30, 30))); B[i] = u2d(dE(rint_in(-60, 60))); }
    BENCH64("fma  fast-path inputs: library fma (old)", lib_fma(a, c, b));
    BENCH64("fma  fast-path inputs: ppu_soft_fma (new)", ppu_soft_fma(a, c, b));
    /* float-valued doubles (the fmadds family's usual operands): the exact-product path */
    for (int i = 0; i < M; i++) { A[i] = u2f(fE(rint_in(-8, 10))); C[i] = u2f(fE(rint_in(-8, 2))); B[i] = u2f(fE(rint_in(-10, 12))); }
    BENCH64("fma  float-valued inputs: library fma (old)", lib_fma(a, c, b));
    BENCH64("fma  float-valued inputs: ppu_soft_fma (new)", ppu_soft_fma(a, c, b));
    /* slow-path doubles: subnormal results, gaps, overflow */
    for (int i = 0; i < M; i++) { uint64_t a, c, b; gen64((i & 1) ? 5 : 7, &a, &c, &b); A[i] = u2d(a); C[i] = u2d(c); B[i] = u2d(b); }
    BENCH64("fma  slow-path inputs: library fma (old)", lib_fma(a, c, b));
    BENCH64("fma  slow-path inputs: ppu_soft_fma (new)", ppu_soft_fma(a, c, b));
    /* fast-path floats */
    for (int i = 0; i < M; i++) { X[i] = u2f(fE(rint_in(-8, 10))); Z[i] = u2f(fE(rint_in(-8, 2))); Y[i] = u2f(fE(rint_in(-10, 12))); }
    BENCH32("fmaf fast-path inputs: library fmaf", lib_fmaf(x, z, y));
    BENCH32("fmaf fast-path inputs: old vmx_fmaf", old_vmx_fmaf(x, z, y));
    BENCH32("fmaf fast-path inputs: ppu_soft_fmaf (new)", ppu_soft_fmaf(x, z, y));
    /* slow-path floats: every input leaves the fast path (subnormal results, exact midpoints, overflow) */
    for (int i = 0; i < M; i++) {
        uint32_t x, z, y;
        do { gen32((i % 3) == 0 ? 5 : ((i % 3) == 1 ? 4 : 7), &x, &z, &y);
             double s = (double)u2f(x) * (double)u2f(z) + (double)u2f(y); uint64_t u = d2u(s); uint32_t e = (uint32_t)(u >> 52) & 0x7FF;
             if (!((u & 0x1FFFFFFFull) != 0x10000000ull && e - (1023u - 126u) < 254u)) break; } while (1);
        X[i] = u2f(x); Z[i] = u2f(z); Y[i] = u2f(y);
    }
    BENCH32("fmaf slow-path inputs: old vmx_fmaf (libm)", old_vmx_fmaf(x, z, y));
    BENCH32("fmaf slow-path inputs: ppu_soft_fmaf (new)", ppu_soft_fmaf(x, z, y));
}

/* vmx_vmaddfp (A*C + B) and vmx_vnmsubfp (-(A*C - B)) per lane against the reference; VSCR 0 (no NJ flush); any
 * NaN result is the default QNaN after vmx_fix */
static long run_vmx(long n, uint64_t seed)
{
    long bad = 0, shown = 0;
    rs = seed;
    for (long i = 0; i < n; i += 4) {
        uint8_t A[16], B[16], C[16], D[16], E[16];
        uint32_t xs[4], zs[4], ys[4];
        for (int l = 0; l < 4; l++) {
            gen32((int)((i + l) % FKINDS), &xs[l], &zs[l], &ys[l]);
            vmx_sw(A, l, xs[l]); vmx_sw(B, l, ys[l]); vmx_sw(C, l, zs[l]);
        }
        vmx_vmaddfp(D, A, B, C, 0);
        vmx_vnmsubfp(E, A, B, C, 0);
        for (int l = 0; l < 4; l++) {
            uint32_t r1 = ref_fma32(xs[l], zs[l], ys[l]), r2 = ref_fma32(xs[l], zs[l], ys[l] ^ 0x80000000u) ^ 0x80000000u;
            if (is_nan32(r1)) r1 = 0x7FC00000u;
            if (is_nan32(r2)) r2 = 0x7FC00000u;
            if (vmx_w(D, l) != r1 || vmx_w(E, l) != r2) {
                bad++;
                if (shown++ < 4)
                    printf("    vmx mismatch: a=%a c=%a b=%a -> vmaddfp %08x (exact %08x), vnmsubfp %08x (exact %08x)\n",
                           (double)u2f(xs[l]), (double)u2f(zs[l]), (double)u2f(ys[l]), vmx_w(D, l), r1, vmx_w(E, l), r2);
            }
        }
    }
    printf("  %-22s %ld lanes: %ld mismatch\n", "vmaddfp+vnmsubfp", n, bad);
    return bad;
}

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "soft";
    long n = argc > 2 ? atol(argv[2]) : 1300000;
    uint64_t seed = argc > 3 ? strtoull(argv[3], 0, 0) : 0x9E3779B97F4A7C15ULL;
    if (!seed) seed = 1;
#ifdef PPU_HW_FMA
    printf("note: built with FMA hardware (PPU_HW_FMA); the callers would not use the software path\n");
#endif
    if (!strcmp(mode, "dump")) { dump(n, seed); return 0; }
    if (!strcmp(mode, "bench")) { bench(n); return 0; }
    if (!strcmp(mode, "lib")) {
        printf("library fma/fmaf vs exact reference (NaN as is-NaN; zero sign counted apart), seed %#llx\n", (unsigned long long)seed);
        run64("fma (library)", t_lib, n, seed, 1, 0, 0);
        run32("fmaf (library)", t_libf, n, seed ^ 0x5555, 1, 0, 0);
        run32("old vmx_fmaf", t_oldvmx, n, seed ^ 0x5555, 1, 0, 0);   /* what vmaddfp computed before 7143 */
        return 0;
    }
    int fails = ref_selftest();
    printf("reference self-test: %s\n", fails ? "FAIL" : "ok");
    long e1 = run64("ppu_soft_fma", t_soft, n, seed, 0, 0, 0);
    long e2 = run64("ppu_soft_fma_slow", t_soft_slow, n, seed, 0, 0, 0);
    long e3 = run32("ppu_soft_fmaf", t_softf, n, seed ^ 0x5555, 0, 0, 0);
    long e4 = run32("ppu_soft_fmaf_slow", t_softf_slow, n, seed ^ 0x5555, 0, 0, 0);
    long e5 = run_vmx(n, seed ^ 0xAAAA);
    /* negative controls, on a smaller run each */
    long nm = n < 260000 ? n : 260000;
    long m1 = run64("mutant unfused", m_unfused, nm, seed, 0, 1, 0);
    long m2 = run64("mutant no-round-odd", m_no_odd, nm, seed, 0, 1, 0);
    long m3 = run32("mutantf no-midpoint", m_f_no_mid, nm, seed ^ 0x5555, 0, 1, 0);
    long m4 = run32("mutantf slow-no-odd", m_f_slow_no_odd, nm, seed ^ 0x5555, 0, 1, 0);
    long m5 = run64("mutant short-no-range", m_short_no_range, nm, seed, 0, 1, 0);
    printf("negative controls (mismatches, each must be > 0): unfused %ld, no-round-odd %ld, fmaf no-midpoint %ld, "
           "fmaf slow no-odd %ld, exact-product no-range %ld\n", m1, m2, m3, m4, m5);
    int caught = m1 > 0 && m2 > 0 && m3 > 0 && m4 > 0 && m5 > 0;
    long total = e1 + e2 + e3 + e4 + e5;
    printf("summary: %ld double + %ld float cases per path, mismatches %ld, negative controls %s\n", n, n, total,
           caught ? "caught" : "NOT caught");
    if (fails || total || !caught) { printf("FAIL\n"); return 1; }
    printf("PASS\n");
    return 0;
}
