/* rc_lightshrubs_native.h - native kernel of JobLightShrubs's batch lighting, LS 0x48B8-0x4F40 (R&C 2026-12-10).
 *
 * The WWS job module jobmod_24a6b4a806a9_e1390 ("JobLightShrubs", RC1 WWS job image 5, LS image base 0x4000) is
 * byte-identical in RC1, RC2, RC3 (Collection) and Deadlocked HD, and so is its lift (the RE notes s.46). Its batch loop
 * 0x5180-0x5378 (lifted, DMA waits and calls) calls `light_shrub_batch` at 0x48B8 once per batch (brsl at 0x523C,
 * link 0x5240); that function (prologue 0x48B8-0x48E4, per-vertex loop 0x4BA0, epilogue 0x4F40) is where the job's
 * time goes. This header is that function as host C: the same SPU operations on the same lanes in the same order,
 * through the includer's SPU float helpers (spu_fa, spu_fm, spu_fma, spu_fnms, spu_fs, spu_fcgt, spu_frest,
 * spu_frsqest, spu_fi, spu_cuflt, spu_cfltu, spu_csflt), so every float result is the lifted code's bit for bit in
 * whatever MXCSR mode and helper build the lifted TU itself has (IEEE default, KZ3_SPU_FTZ, RC_SPU_XFLOAT, the plain
 * or the -msse4.1 -DSPU_FMA_BASE build). What it drops is the lift's cost: registers live in host registers instead
 * of ctx->gpr[], byte permutes with constant controls (shufb, rotqby, cwd inserts: byte loops in a plain x86-64 TU)
 * become lane moves, and the 13 one-instruction hops of the prologue are gone. No intrinsics: SSE2/SSE4.1 only as
 * far as the helpers use them (the port's baseline).
 *
 * Written from a hand decompilation of jobmod_24a6b4a806a9_e1390 (game-derived, not in the repository)
 * and the lifted code it was checked against; names are ours. Guest effects reproduced exactly (read in code):
 *  - every LS load and store in the lifted order relative to each other where an alias could tell (register saves
 *    before the setup loads, each vertex's loads before its output store, the epilogue reloads after the loop), each
 *    through the includer's LS accessors (the game: spu_ls_read128_l/write128_l, the lift's own gated accessors);
 *  - the output word stored as the lift does (lqd, insert at cwd(out), stqd), so a misaligned output pointer writes
 *    the same 4 bytes;
 *  - the cwd inserts built from the stack pointer use its real word slot ((sp >> 2) & 3), not slot 0: exact for an
 *    unaligned r1 too (the SPU ABI keeps it 16-byte aligned, so in the game the slots are 0, 1, 2, 3);
 *  - on return r1 = its entry value, r80..r87 reloaded from their stack slots (as 0x4F40 does), r0 and r88..r127 not
 *    touched (the lifted path never writes them), pc = r0 (the includer's SPU_RET).
 * Not reproduced: the scratch values the lifted code leaves in the volatile registers r2..r79. The caller never reads
 * them: after the return at 0x5240 the step writes r2..r8 and r79 before any read and reads only r1, r80..r89
 * (lifted 0x5218-0x52E8, read in code); ASSUMPTION for any other caller of 0x48B8: none was found (the only brsl to
 * 0x48B8 is 0x523C; 0x48B4 falls into 0x48B8 as padding).
 *
 * Includer contract (before #include):
 *   u128 (ps3types.h: _u32[4], _f32[4], SPU word order, [0] = preferred slot) and the helper functions named above;
 *   RCN_ENV_DECL / RCN_ENV_ARGS: the parameter list and argument list that carry the LS access state;
 *   RCN_LQ(lsa) -> u128 and RCN_STQ(lsa, v): quadword load / store at an LS address (masked, low 4 bits ignored).
 * Optional: RCN_RAW_RD / RCN_RAW_WR (the raw LS base when reads / writes need no accessor, else NULL), RCN_TRACE(c, clamped) (tests: each
 * vertex's colour before and after the clamps), RCN_MUTANT (tests only: 1..5 inject one known deviation each).
 */
#ifndef RC_LIGHTSHRUBS_NATIVE_H
#define RC_LIGHTSHRUBS_NATIVE_H
#include <stdint.h>
#include <string.h>
#include <emmintrin.h>

#if !defined(RCN_ENV_DECL) || !defined(RCN_ENV_ARGS) || !defined(RCN_LQ) || !defined(RCN_STQ)
#error "rc_lightshrubs_native.h: define RCN_ENV_DECL, RCN_ENV_ARGS, RCN_LQ and RCN_STQ first"
#endif
#ifndef RCN_MUTANT
#define RCN_MUTANT 0
#endif
/* every helper here inlined: a u128 passed by value to an out-of-line call goes through memory */
#define RCN_AI static inline __attribute__((always_inline))

/* SPU constants the job builds with ilhu/iohl (read in code, 0x48B8-0x4B9C) */
enum {
    RCN_ONE = 0x3F800000u,      /* ilhu 0x3F80 */
    RCN_ONE_P = 0x3F800001u,    /* ori(1.0, 1): the Newton steps' 1.0000001 */
    RCN_HALF = 0x3F000000u,     /* ilhu 0x3F00 */
    RCN_F128 = 0x43000000u,     /* ilhu 0x4300 */
    RCN_F255 = 0x437F0000u,     /* ilhu 0x437F */
    RCN_SIGN = 0x80000000u,     /* ilhu 0x8000 */
    RCN_INV255 = 0x3B808080u    /* ilhu 0x3B80 | iohl 0x8080, ~1/255 */
};

/* Lane moves in SSE2 (the x86-64 baseline): a u128 is four 32-bit lanes in SPU word order, element i = _u32[i], so
 * the shuffles below are the SPU's word moves. Whole-register moves only: building a u128 from four scalar lane
 * writes and handing it to a helper that loads it as one __m128 costs a store-forwarding stall per op. */
RCN_AI __m128i rcn_v(u128 a) { __m128i v; memcpy(&v, &a, 16); return v; }
RCN_AI u128 rcn_u(__m128i v) { u128 a; memcpy(&a, &v, 16); return a; }
RCN_AI u128 rcn_splat(uint32_t w) { return rcn_u(_mm_set1_epi32((int)w)); }
/* shufb with a splat control (00010203.. / 04050607.. / 08090A0B..), j a constant after inlining */
RCN_AI u128 rcn_lane(u128 v, int j)
{
    const __m128i x = rcn_v(v);
    switch (j & 3) {
    case 0: return rcn_u(_mm_shuffle_epi32(x, 0x00));
    case 1: return rcn_u(_mm_shuffle_epi32(x, 0x55));
    case 2: return rcn_u(_mm_shuffle_epi32(x, 0xAA));
    default: return rcn_u(_mm_shuffle_epi32(x, 0xFF));
    }
}
/* rotqbyi by 4k bytes: lane i <- lane (i + k) & 3 */
RCN_AI u128 rcn_rotw(u128 v, int k)
{
    const __m128i x = rcn_v(v);
    switch (k & 3) {
    case 0: return v;
    case 1: return rcn_u(_mm_shuffle_epi32(x, 0x39));
    case 2: return rcn_u(_mm_shuffle_epi32(x, 0x4E));
    default: return rcn_u(_mm_shuffle_epi32(x, 0x93));
    }
}
RCN_AI u128 rcn_selb(u128 a, u128 b, u128 m)
{
    const __m128i M = rcn_v(m);
    return rcn_u(_mm_or_si128(_mm_andnot_si128(M, rcn_v(a)), _mm_and_si128(M, rcn_v(b))));
}
/* shufb(a, b, cwd(x)): b with the word at x's slot replaced by w; the slot as an all-ones lane mask */
RCN_AI u128 rcn_insm(u128 b, __m128i slotmask, uint32_t w)
{
    return rcn_u(_mm_or_si128(_mm_andnot_si128(slotmask, rcn_v(b)), _mm_and_si128(slotmask, _mm_set1_epi32((int)w))));
}
RCN_AI __m128i rcn_slotmask(int slot)
{
    const int s = slot & 3;
    return _mm_set_epi32(s == 3 ? -1 : 0, s == 2 ? -1 : 0, s == 1 ? -1 : 0, s == 0 ? -1 : 0);
}
RCN_AI uint32_t rcn_bswap32(uint32_t x) { return __builtin_bswap32(x); }
/* the word at an LS address as the job reads it: lqd + rotqby by the same address (wraps inside the quadword).
 * RCN_RAW_RD: the includer's raw big-endian LS base when its read gate is off (then a word-aligned word is one
 * load: the same 4 bytes), else NULL (the accessor) */
RCN_AI uint32_t rcn_ldw(RCN_ENV_DECL, uint32_t lsa)
{
    const unsigned o = lsa & 15u;
#ifdef RCN_RAW_RD
    {
        const uint8_t* raw = RCN_RAW_RD;
        if (raw && (o & 3u) == 0) { uint32_t w; memcpy(&w, raw + (lsa & 0x3FFFCu), 4); return rcn_bswap32(w); }
    }
#endif
    const u128 q = RCN_LQ(lsa);
    if ((o & 3u) == 0) return q._u32[o >> 2];
    uint32_t w = 0;
    for (unsigned i = 0; i < 4; i++) {
        const unsigned b = (o + i) & 15u;
        w = (w << 8) | ((q._u32[b >> 2] >> (24 - 8 * (b & 3u))) & 0xFFu);
    }
    return w;
}
/* fma / fnms (a * b + c, c - a * b) as the helpers' per-lane path computes them (spu__fmaf: one double rounding of
 * a*b + c, then to float; the plain x86-64 build, and the -msse4.1 build with SPU_FMA_BASE, patch 7127), four lanes in
 * SSE2 double arithmetic: the same IEEE operations under the same MXCSR (conversion, product, sum, conversion), without
 * the helper's four scalar lane stores and the store-forwarding stall of the vector load after them. Taken only when
 * every lane is inside the helper's own fast rule (the double sum not on a float rounding midpoint, inside the normal
 * float range) and no lane is an exponent-255 operand or a result at or beyond FLT_MAX (the helper's spu__xr_mask /
 * spu__xr_mask_r lanes); any other vector is recomputed by the helper itself (spu_fma / spu_fnms), so the result is
 * the helper's in every case. */
RCN_AI __m128 rcn_vf(u128 a) { __m128 v; memcpy(&v, &a, 16); return v; }
RCN_AI u128 rcn_fmx(u128 a, u128 b, u128 c, int negb)
{
    const __m128 A = rcn_vf(a), B = rcn_vf(b), C = rcn_vf(c);
    __m128d bl = _mm_cvtps_pd(B), bh = _mm_cvtps_pd(_mm_movehl_ps(B, B));
    if (negb) {
        const __m128d sg = _mm_castsi128_pd(_mm_set1_epi64x((long long)0x8000000000000000ull));
        bl = _mm_xor_pd(bl, sg); bh = _mm_xor_pd(bh, sg);
    }
    const __m128d sl = _mm_add_pd(_mm_mul_pd(_mm_cvtps_pd(A), bl), _mm_cvtps_pd(C));
    const __m128d sh = _mm_add_pd(_mm_mul_pd(_mm_cvtps_pd(_mm_movehl_ps(A, A)), bh), _mm_cvtps_pd(_mm_movehl_ps(C, C)));
    /* the rule per lane: (u & 0x1FFFFFFF) != 0x10000000 and the biased exponent - 897 < 254 (spu__fmaf) */
    const __m128i ul = _mm_castpd_si128(sl), uh = _mm_castpd_si128(sh);
    const uint64_t u0 = (uint64_t)_mm_cvtsi128_si64(ul), u1 = (uint64_t)_mm_cvtsi128_si64(_mm_unpackhi_epi64(ul, ul));
    const uint64_t u2 = (uint64_t)_mm_cvtsi128_si64(uh), u3 = (uint64_t)_mm_cvtsi128_si64(_mm_unpackhi_epi64(uh, uh));
#define RCN_FMA_OK(u) (((u) & 0x1FFFFFFFull) != 0x10000000ull && (((uint32_t)((u) >> 52) & 0x7FFu) - 897u) < 254u)
    if (__builtin_expect(RCN_FMA_OK(u0) && RCN_FMA_OK(u1) && RCN_FMA_OK(u2) && RCN_FMA_OK(u3), 1)) {
        u128 r;
        const __m128 R = _mm_movelh_ps(_mm_cvtpd_ps(sl), _mm_cvtpd_ps(sh));
        memcpy(&r, &R, 16);
        if (__builtin_expect(!(spu__xr_mask(a) | spu__xr_mask(b) | spu__xr_mask(c) | spu__xr_mask_r(r)), 1))
            return spu__pos0(r);
    }
#undef RCN_FMA_OK
    return negb ? spu_fnms(a, b, c) : spu_fma(a, b, c);
}
/* Only where the helper IS that per-lane path: not with its SSE4.1 vector form (SPU__FMA_VEC, a TU with -msse4.1 and
 * no SPU_FMA_BASE) or a hardware fmaf (-mfma); there the helpers run as they are. Tests: -DRCN_HELPER_FMA. */
#if !defined(RCN_HELPER_FMA) && ((defined(SPU__FMA_VEC) && SPU__FMA_VEC) || (defined(__FMA__) && !defined(SPU_FMA_BASE)))
#define RCN_HELPER_FMA 1
#endif
#ifndef RCN_HELPER_FMA
#define RCN_FMA(a, b, c) rcn_fmx((a), (b), (c), 0)
#define RCN_FNMS(a, b, c) rcn_fmx((a), (b), (c), 1)
#else
#define RCN_FMA(a, b, c) spu_fma((a), (b), (c))
#define RCN_FNMS(a, b, c) spu_fnms((a), (b), (c))
#endif

/* a . b over lanes 0..2: fm(a, b), fma(rot4 b', rot4 a', .), fma(rot8 b', rot8 a', .) with the operands in the order
 * of each call site (a product's operand order does not change its bits; kept anyway) */
RCN_AI u128 rcn_dot(u128 first, u128 second, u128 f4, u128 s4, u128 f8, u128 s8)
{
    return RCN_FMA(f8, s8, RCN_FMA(f4, s4, spu_fm(first, second)));
}
RCN_AI u128 rcn_clamp0(u128 v, u128 zero) { return rcn_selb(v, zero, spu_fcgt(zero, v)); }   /* 0 > v ? 0 : v */

typedef struct {
    u128 m0, m1, m2;            /* position rows (instance +0x00/+0x10/+0x20, xyz inserted at the cwd slots of sp) */
    u128 ms0, ms1, ms2;         /* normal rows: row * splat(row.w3) */
    u128 t;                     /* translation (instance +0x30 xyz) inserted into 1.0 */
    u128 amb;                   /* ambient R G B A (instance +0x40 word 2's bytes as floats) */
    u128 q0, q1, q2, q3;        /* the two light blocks blended: B * (1 - t') + A * t' */
    u128 col0, col1;            /* q0 / q2 with 1.0 at slot 3 */
    u128 wr0, wr1;              /* rot12 of q0 / q2: lane 0 = the wrap factor */
    u128 lcol[4], lpos[4];      /* point lights: colour (word 3 cleared), position + radius */
    u128 LX, LY, LZ;            /* the point lights' positions, light k in lane k */
    u128 INV, ERR;              /* fi(r, frest(r)) and 1.0000001 - r * that, light k in lane k */
    int s[4];                   /* word slot of cwd(sp, 0/4/8/12) */
    __m128i sm[4];              /* the same slots as lane masks */
} rcn_shrub_setup;

/* One vertex (24 bytes at v: position xyz, normal xyz stored negated) -> one RGBA word. @0x4BA0-0x4F3C */
RCN_AI uint32_t rcn_light_vertex(RCN_ENV_DECL, const rcn_shrub_setup* S, uint32_t v, uint32_t alpha)
{
    const u128 zero = rcn_splat(0), one = rcn_splat(RCN_ONE), onep = rcn_splat(RCN_ONE_P), half = rcn_splat(RCN_HALF);
    /* @0x4BA0: six word loads; the normal is negated (xor 0x80000000); xyz inserted at the cwd slots of sp */
    u128 pv = zero, nv = zero;
    pv = rcn_insm(pv, S->sm[0], rcn_ldw(RCN_ENV_ARGS, v));
    pv = rcn_insm(pv, S->sm[1], rcn_ldw(RCN_ENV_ARGS, v + 4));
    pv = rcn_insm(pv, S->sm[2], rcn_ldw(RCN_ENV_ARGS, v + 8));
    nv = rcn_insm(nv, S->sm[0], rcn_ldw(RCN_ENV_ARGS, v + 12) ^ RCN_SIGN);
    nv = rcn_insm(nv, S->sm[1], rcn_ldw(RCN_ENV_ARGS, v + 16) ^ RCN_SIGN);
    nv = rcn_insm(nv, S->sm[2], rcn_ldw(RCN_ENV_ARGS, v + 20) ^ RCN_SIGN);

    /* P = (m2 * p2 + m0 * p0) + (m1 * p1 + t);  N = ms2 * n2 + (ms1 * n1 + ms0 * n0) */
#if RCN_MUTANT == 5
    const u128 P = spu_fa(RCN_FMA(S->m1, rcn_lane(pv, 1), spu_fm(S->m0, rcn_lane(pv, 0))),
                          RCN_FMA(S->m2, rcn_lane(pv, 2), S->t));          /* mutant 5: rows paired differently */
#else
    const u128 P = spu_fa(RCN_FMA(S->m2, rcn_lane(pv, 2), spu_fm(S->m0, rcn_lane(pv, 0))),
                          RCN_FMA(S->m1, rcn_lane(pv, 1), S->t));
#endif
    const u128 N = RCN_FMA(S->ms2, rcn_lane(nv, 2), RCN_FMA(S->ms1, rcn_lane(nv, 1), spu_fm(S->ms0, rcn_lane(nv, 0))));
    const u128 N4 = rcn_rotw(N, 1), N8 = rcn_rotw(N, 2);

    /* four point lights: att = max(0, 1 - |d * (1/r)|^2), ndl = max(0, N . d / |d|).
     * The lift runs each light in its own registers, a vector op per step, of which only lane 0 (or lanes 0..2 of d
     * and l) reach the output. Here the four lights share each op, light k in lane k ("SoA"): lane k of every op
     * below is the same SPU operation on the same operand values as lane 0 (or lane i) of the lift's op for light k,
     * and the helpers compute each lane on its own, so every value is the lift's. Lift order per light (0x4BA0..):
     * d = fs(lpos, P); e0 = fm(d, inv); e = fma(err, e0, e0); |e|^2 = fma(ez, ez, fma(ey, ey, fm(ex, ex)));
     * att = clamp0(fs(1, |e|^2)); x = |d|^2 (same order); y = fi(x, frsqest(x));
     * rs = fma(fnms(y, fm(y, x), 1.0000001), fm(y, 0.5), y); l = fm(d, rs);
     * N.l = fma(Nz, lz, fma(Ny, ly, fm(lx, Nx))); ndl = clamp0(N.l). */
    const u128 PX = rcn_lane(P, 0), PY = rcn_lane(P, 1), PZ = rcn_lane(P, 2);
    const u128 dX = spu_fs(S->LX, PX), dY = spu_fs(S->LY, PY), dZ = spu_fs(S->LZ, PZ);
    const u128 eX0 = spu_fm(dX, S->INV), eY0 = spu_fm(dY, S->INV), eZ0 = spu_fm(dZ, S->INV);
    const u128 eX = RCN_FMA(S->ERR, eX0, eX0), eY = RCN_FMA(S->ERR, eY0, eY0), eZ = RCN_FMA(S->ERR, eZ0, eZ0);
    const u128 e2 = RCN_FMA(eZ, eZ, RCN_FMA(eY, eY, spu_fm(eX, eX)));
#if RCN_MUTANT == 1
    const u128 ATT = spu_fs(one, e2);                                        /* mutant 1: no clamp */
#else
    const u128 ATT = rcn_clamp0(spu_fs(one, e2), zero);
#endif
    const u128 x = RCN_FMA(dZ, dZ, RCN_FMA(dY, dY, spu_fm(dX, dX)));
    const u128 y = spu_fi(x, spu_frsqest(x));
#if RCN_MUTANT == 3
    const u128 rs = y;                                                       /* mutant 3: no Newton step */
#else
    const u128 rs = RCN_FMA(RCN_FNMS(y, spu_fm(y, x), onep), spu_fm(y, half), y);
#endif
    const u128 lX = spu_fm(dX, rs), lY = spu_fm(dY, rs), lZ = spu_fm(dZ, rs);
    const u128 NDL = rcn_clamp0(RCN_FMA(rcn_lane(N, 2), lZ, RCN_FMA(rcn_lane(N, 1), lY, spu_fm(lX, rcn_lane(N, 0)))), zero);
    /* two directional lights with a wrap factor: dj' = max(dj, wrapj * dj) */
    const u128 d1 = rcn_dot(S->q3, N, rcn_rotw(S->q3, 1), N4, rcn_rotw(S->q3, 2), N8);
    const u128 d0 = rcn_dot(S->q1, N, rcn_rotw(S->q1, 1), N4, rcn_rotw(S->q1, 2), N8);
    const u128 d1w = spu_fm(S->wr1, d1), d0w = spu_fm(S->wr0, d0);
    const u128 d1m = rcn_selb(d1, d1w, spu_fcgt(d1w, d1)), d0m = rcn_selb(d0, d0w, spu_fcgt(d0w, d0));
    const u128 dir = RCN_FMA(S->col0, rcn_lane(d0m, 0), spu_fm(S->col1, rcn_lane(d1m, 0)));

    u128 c = RCN_FMA(dir, rcn_splat(RCN_F128), spu_fm(spu_fm(S->lcol[0], rcn_lane(NDL, 0)), rcn_lane(ATT, 0)));
    c = RCN_FMA(spu_fm(S->lcol[1], rcn_lane(NDL, 1)), rcn_lane(ATT, 1), c);
    c = RCN_FMA(spu_fm(S->lcol[2], rcn_lane(NDL, 2)), rcn_lane(ATT, 2), c);
    c = RCN_FMA(spu_fm(S->lcol[3], rcn_lane(NDL, 3)), rcn_lane(ATT, 3), c);
    c = spu_fa(c, S->amb);
#ifdef RCN_TRACE
    const u128 c_pre = c;
#endif
    const u128 hi = rcn_splat(RCN_F255);
    c = rcn_selb(c, hi, spu_fcgt(c, hi));                                    /* min(c, 255) */
    c = rcn_selb(c, zero, spu_fcgt(zero, c));                                /* max(c, 0) */
#ifdef RCN_TRACE
    RCN_TRACE(c_pre, c);   /* tests: the lift leaves the last vertex's c in r8 (before the clamps) and r19 (after) */
#endif
    const u128 ci = spu_cfltu(c, 173);                                       /* lanes independent: R G B in 0, 1, 2 */
#if RCN_MUTANT == 4
    return (ci._u32[2] << 8) | ((alpha >> 1) | ((ci._u32[0] << 24) | (ci._u32[1] << 16)));   /* mutant 4: alpha */
#else
    return (ci._u32[2] << 8) | (alpha | ((ci._u32[0] << 24) | (ci._u32[1] << 16)));
#endif
}

/* light_shrub_batch(job = r3, inst = r4, buf = r5, lights = r6), LS 0x48B8. g = the 128 registers (read: r1, r3..r6,
 * r80..r87; written: r80..r87, as the epilogue 0x4F40 reloads them). The includer returns as SPU_RET (pc = r0). */
static inline void rcn_lightshrubs_48b8(RCN_ENV_DECL, u128* g)
{
    const u128 r1 = g[1];
    const uint32_t sp0 = r1._u32[0];
    const uint32_t job = g[3]._u32[0], inst = g[4]._u32[0], buf = g[5]._u32[0], lights = g[6]._u32[0];
    rcn_shrub_setup S;

    RCN_STQ(sp0 - 0x50, g[84]);                                 /* @0x48BC */
    const u128 i40 = RCN_LQ(inst + 0x40);                       /* @0x48C4 */
    const u128 r8 = RCN_LQ(inst + 0x00);                        /* @0x48CC */
    const u128 r29 = RCN_LQ(inst + 0x10);                       /* @0x48D4 */
    const u128 r30 = RCN_LQ(inst + 0x20);                       /* @0x48DC */
    const u128 r45 = RCN_LQ(inst + 0x30);                       /* @0x48E4 */
    RCN_STQ(sp0 - 0x10, g[80]); RCN_STQ(sp0 - 0x20, g[81]); RCN_STQ(sp0 - 0x30, g[82]); RCN_STQ(sp0 - 0x40, g[83]);
    RCN_STQ(sp0 - 0x60, g[85]); RCN_STQ(sp0 - 0x70, g[86]); RCN_STQ(sp0 - 0x80, g[87]);
    RCN_STQ(sp0 - 0xA0, r1);                                    /* back chain (stqd r1) */
    const uint32_t sp = sp0 - 160;                              /* ai r1, r1, -160 */
    for (int k = 0; k < 4; k++) {   /* cwd(r1, 4k) */
        S.s[k] = (int)(((sp + 4u * (uint32_t)k) >> 2) & 3u);
        S.sm[k] = rcn_slotmask(S.s[k]);
    }

    const u128 zero = rcn_splat(0), one = rcn_splat(RCN_ONE);
    const uint32_t w3 = i40._u32[3], w2 = i40._u32[2];
    /* light blocks: A at lights + 64 * bits 4-7 of w3, B at lights + 64 * bits 0-3; blend t' = byte 2 * ~1/255 */
    const uint32_t blkA = lights + ((((w3 & 0xFFFFu) >> 4) & 15u) << 6);
    const uint32_t blkB = lights + ((w3 & 15u) << 6);
    const u128 tq = spu_fm(spu_csflt(rcn_splat(((w3 & 0xFFFFu) >> 8) & 255u), 155), rcn_splat(RCN_INV255));
    const u128 t = rcn_lane(tq, 0);
    const u128 omt = rcn_lane(spu_fs(one, tq), 0);
#if RCN_MUTANT == 2
    const u128 wa = omt, wb = t;                                /* mutant 2: blend weights swapped */
#else
    const u128 wa = t, wb = omt;
#endif
    S.q0 = RCN_FMA(RCN_LQ(blkB), wb, spu_fm(RCN_LQ(blkA), wa));
    S.q2 = RCN_FMA(RCN_LQ(blkB + 0x20), wb, spu_fm(RCN_LQ(blkA + 0x20), wa));
    S.q3 = RCN_FMA(RCN_LQ(blkB + 0x30), wb, spu_fm(RCN_LQ(blkA + 0x30), wa));
    S.q1 = RCN_FMA(RCN_LQ(blkB + 0x10), wb, spu_fm(RCN_LQ(blkA + 0x10), wa));

    /* ambient: the four bytes of w2 as floats, inserted at cwd slots 0, 4, 8, 12 */
    S.amb = zero;
    S.amb = rcn_insm(S.amb, S.sm[0], spu_cuflt(rcn_splat(w2 >> 24), 155)._u32[0]);
    S.amb = rcn_insm(S.amb, S.sm[1], spu_cuflt(rcn_splat((w2 >> 16) & 255u), 155)._u32[0]);
    S.amb = rcn_insm(S.amb, S.sm[2], spu_cuflt(rcn_splat((w2 >> 8) & 255u), 155)._u32[0]);
    S.amb = rcn_insm(S.amb, S.sm[3], spu_cuflt(rcn_splat(w2 & 255u), 155)._u32[0]);

    const u128 rows[3] = {r8, r29, r30};
    u128 m[3], ms[3];
    for (int k = 0; k < 3; k++) {
        m[k] = rcn_insm(rcn_insm(rcn_insm(zero, S.sm[0], rows[k]._u32[0]), S.sm[1], rows[k]._u32[1]), S.sm[2], rows[k]._u32[2]);
        ms[k] = spu_fm(m[k], rcn_splat(rows[k]._u32[3]));
    }
    S.m0 = m[0]; S.m1 = m[1]; S.m2 = m[2]; S.ms0 = ms[0]; S.ms1 = ms[1]; S.ms2 = ms[2];
    S.t = rcn_insm(rcn_insm(rcn_insm(one, S.sm[0], r45._u32[0]), S.sm[1], r45._u32[1]), S.sm[2], r45._u32[2]);

    /* the batch's vertex and output pointers: job + 28 * buf + 20/28 (source base, offset), + 24/32 (output) */
    const uint32_t ent = job + ((buf << 5) - (buf << 2));
    const uint32_t src = rcn_ldw(RCN_ENV_ARGS, ent + 20) + rcn_ldw(RCN_ENV_ARGS, ent + 28);
    const uint32_t out = rcn_ldw(RCN_ENV_ARGS, ent + 24) + rcn_ldw(RCN_ENV_ARGS, ent + 32);
    for (int k = 0; k < 4; k++) {
        S.lpos[k] = RCN_LQ(lights + 0x410 + 0x20u * (uint32_t)k);
        S.lcol[k] = rcn_selb(RCN_LQ(lights + 0x400 + 0x20u * (uint32_t)k), zero, rcn_u(rcn_slotmask(3)));   /* fsmbi 0x000F */
    }
    const uint32_t packed = r45._u32[3];
    const uint32_t count = packed >> 16;                        /* rotmi -16; 0 = straight to the epilogue */
    if (count != 0) {
        S.col0 = rcn_insm(S.q0, S.sm[3], RCN_ONE);
        S.col1 = rcn_insm(S.q2, S.sm[3], RCN_ONE);
        S.wr0 = rcn_rotw(S.q0, 3);
        S.wr1 = rcn_rotw(S.q2, 3);
        /* the lift splats each radius (lpos.w3) and takes fi(r, frest(r)), 1.0000001 - r * that: the same per lane */
        u128 R;
        for (int k = 0; k < 4; k++) {
            S.LX._u32[k] = S.lpos[k]._u32[0]; S.LY._u32[k] = S.lpos[k]._u32[1]; S.LZ._u32[k] = S.lpos[k]._u32[2];
            R._u32[k] = S.lpos[k]._u32[3];
        }
        S.INV = spu_fi(R, spu_frest(R));
        S.ERR = RCN_FNMS(R, S.INV, rcn_splat(RCN_ONE_P));
        const uint32_t alpha = packed & 255u;
        uint32_t v = src, o = out;
        for (uint32_t i = 0; i < count; i++, v += 24, o += 4) {   /* @0x4BA0 .. brz 0x4F3C */
            const uint32_t w = rcn_light_vertex(RCN_ENV_ARGS, &S, v, alpha);
#ifdef RCN_RAW_WR
            uint8_t* const raw = RCN_RAW_WR;
            if (raw) {                                           /* the same 4 bytes the quadword store changes */
                const uint32_t be = rcn_bswap32(w);
                memcpy(raw + (o & 0x3FFFCu), &be, 4);
                continue;
            }
#endif
            u128 q = RCN_LQ(o);                                  /* lqd, shufb at cwd(o), stqd */
            q._u32[(o >> 2) & 3u] = w;
            RCN_STQ(o, q);
        }
    }
    /* @0x4F40: ai r1, r1, 160 (back to the entry value) and the saved registers reloaded */
    g[80] = RCN_LQ(sp0 - 0x10); g[81] = RCN_LQ(sp0 - 0x20); g[82] = RCN_LQ(sp0 - 0x30); g[83] = RCN_LQ(sp0 - 0x40);
    g[84] = RCN_LQ(sp0 - 0x50); g[85] = RCN_LQ(sp0 - 0x60); g[86] = RCN_LQ(sp0 - 0x70); g[87] = RCN_LQ(sp0 - 0x80);
}
#endif /* RC_LIGHTSHRUBS_NATIVE_H */
