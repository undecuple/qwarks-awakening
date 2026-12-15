/* rc_spu_native_lifted.h - what a lifted SPU TU includes when tools/spu/native_hooks.py has put a native kernel behind
 * one of its functions (R&C 2026-12-10). The lifted function keeps its code under <name>_lifted; the original name
 * becomes a small switch:
 *   RC_NATIVE_LIGHTSHRUBS unset / 0   the lifted code, as before (one predicted load + branch per batch);
 *   RC_NATIVE_LIGHTSHRUBS=1           the native kernel (rc_lightshrubs_native.h), returning as the lifted epilogue does;
 *   RC_NATIVE_LIGHTSHRUBS=verify      the lifted code runs and stays authoritative; the native kernel runs first on a
 *                                     copy of the LS and the registers, and every batch is compared: the whole 256 KiB
 *                                     LS and r0, r1, r80..r127 (the registers the caller may read). Lines:
 *                                     "[spu-native] lightshrubs verify: N batches, M differ, K unfinished".
 * Read once per process (patch 1127's rule); the first native or verify batch prints one "[spu-native]" line, so a
 * run's log proves the path ran. Default off: a native path becomes the default only at its milestone
 * (shared-docs native-milestone.md: equality test on captured inputs + A/B in play).
 * Included after spu_recomp.h / spu_helpers.h, so u128, spu_context, the float helpers, SPU_LS_LOCALS, SPU_RET and
 * the gated LS accessors are the lifted TU's own.
 */
#ifndef RC_SPU_NATIVE_LIFTED_H
#define RC_SPU_NATIVE_LIFTED_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RCN_ENV_DECL spu_context* ctx, uint8_t* spu__ls, int spu__lsdbg
#define RCN_ENV_ARGS ctx, spu__ls, spu__lsdbg
#define RCN_LQ(a) spu_ls_read128_l(ctx, spu__ls, spu__lsdbg, (uint32_t)(a))
#define RCN_STQ(a, v) spu_ls_write128_l(ctx, spu__ls, spu__lsdbg, (uint32_t)(a), (v))
#define RCN_RAW_RD ((spu__lsdbg & 1) ? (const uint8_t*)0 : (const uint8_t*)spu__ls)   /* patch 1100's read gate */
#define RCN_RAW_WR ((spu__lsdbg & 2) ? (uint8_t*)0 : spu__ls)                         /* and its write gate */
#include "rc_lightshrubs_native.h"

/* 0 = off, 1 = native, 2 = verify; -1 = not read yet (a race only reads the variable twice) */
static int rcn_mode_lightshrubs = -1;
static int rcn_lightshrubs_mode(void)
{
    int m = rcn_mode_lightshrubs;
    if (__builtin_expect(m < 0, 0)) {
        const char* e = getenv("RC_NATIVE_LIGHTSHRUBS");
        m = (e && e[0] == '1' && !e[1]) ? 1 : (e && !strcmp(e, "verify")) ? 2 : 0;
        if (m) {
            printf("[spu-native] RC_NATIVE_LIGHTSHRUBS=%s: JobLightShrubs (jobmod_24a6b4a806a9_e1390) 0x48B8-0x4F40 %s\n",
                   e, m == 1 ? "runs native" : "runs lifted, checked against the native kernel on a copy");
            fflush(stdout);
        }
        rcn_mode_lightshrubs = m;
    }
    return m;
}

static unsigned long long rcn_ver_n, rcn_ver_bad, rcn_ver_unf;
/* verify mode: native on a copy, then the lifted code on the real context; compare what the caller can see */
static void rcn_lightshrubs_verify(spu_context* ctx, void (SPU_ABI* lifted)(spu_context*))
{
    uint8_t* ls2 = (uint8_t*)malloc(0x40000);
    if (!ls2) { lifted(ctx); return; }
    u128 g2[128];
    memcpy(ls2, ctx->ls, 0x40000);
    memcpy(g2, ctx->gpr, sizeof g2);
    rcn_lightshrubs_48b8(ctx, ls2, 0, g2);   /* dbg 0: the fast accessors on ls2, ctx untouched */
    lifted(ctx);
    const unsigned long long n = __atomic_add_fetch(&rcn_ver_n, 1, __ATOMIC_RELAXED);
    if ((ctx->pc & 0x3FFFFu) != (g2[0]._u32[0] & 0x3FFFFu)) {   /* the lift's chain went on as trampolines */
        __atomic_add_fetch(&rcn_ver_unf, 1, __ATOMIC_RELAXED);
    } else {
        int bad = memcmp(ls2, ctx->ls, 0x40000) != 0;
        int reg = -1;
        static const int cmp[] = {0, 1, 80, 81, 82, 83, 84, 85, 86, 87};
        for (unsigned i = 0; i < sizeof cmp / sizeof cmp[0] && reg < 0; i++)
            if (memcmp(&g2[cmp[i]], &ctx->gpr[cmp[i]], 16)) reg = cmp[i];
        for (int r = 88; r < 128 && reg < 0; r++)
            if (memcmp(&g2[r], &ctx->gpr[r], 16)) reg = r;
        if (bad || reg >= 0) {
            const unsigned long long b = __atomic_add_fetch(&rcn_ver_bad, 1, __ATOMIC_RELAXED);
            if (b <= 8) {
                unsigned off = 0;
                if (bad) while (off < 0x40000 && ls2[off] == ctx->ls[off]) off++;
                printf("[spu-native] lightshrubs verify: batch %llu DIFFERS (first LS byte 0x%05X%s, register %d) inst 0x%05X\n",
                       n, bad ? off : 0, bad ? "" : " none", reg, g2[4]._u32[0] & 0x3FFFFu);
                fflush(stdout);
            }
        }
    }
    if (n == 1 || (n & 0x3FFFu) == 0) {
        printf("[spu-native] lightshrubs verify: %llu batches, %llu differ, %llu unfinished\n", n,
               __atomic_load_n(&rcn_ver_bad, __ATOMIC_RELAXED), __atomic_load_n(&rcn_ver_unf, __ATOMIC_RELAXED));
        fflush(stdout);
    }
    free(ls2);
}
#endif /* RC_SPU_NATIVE_LIFTED_H */
