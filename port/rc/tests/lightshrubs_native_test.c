/* lightshrubs_native_test.c - the native JobLightShrubs kernel (port/rc/spu_native/rc_lightshrubs_native.h) against the
 * real lifted job on the real patched SPU runtime (R&C 2026-12-10; run_lightshrubs_native_test.sh builds it).
 *
 * This file #includes the lifted job TU (LIFT_C: jobmod_24a6b4a806a9_e1390/spu_recomp.c after tools/spu/native_hooks.py,
 * game-derived, local only) so it can set the TU's switch directly: mode 0 = the lifted code, 1 = the native kernel,
 * 2 = verify. Both run through spu_run_with_halt from LS 0x48B8 with r0 = a stop word, in the same MXCSR, from the same
 * state; compared: all 256 KiB of LS (stack included), r0, r1, r80..r127, the final pc. Volatile r2..r79 are counted,
 * not compared (rc_lightshrubs_native.h: ABI-dead at the caller's link).
 *   lightshrubs_native_test check SEED NSTATES MXCSR(hex) [verify]     -> "check: PASS ..." / "check: FAIL ..."
 *   lightshrubs_native_test bench COUNT REPS MXCSR(hex)                -> ns per vertex, lifted and native
 * State kinds (by state number mod 8): 0-2 plausible batches, 3 edge words (denormals, +-0, FLT_MAX, exponent 255,
 * 1.0000001) in every float, 4 unaligned sp/vertex/output/instance pointers, 5 outputs overlapping the vertices or the
 * stack saves, 6 count 0, 7 a random LS with random pointers of any alignment (vertices and outputs kept below the
 * stack, at most 255 vertices).
 */
#include <stdint.h>
static uint32_t t_c8[4], t_c19[4];   /* the native kernel's last colour before / after the clamps (RCN_TRACE) */
#define RCN_TRACE(a, b) (memcpy(t_c8, &(a), 16), memcpy(t_c19, &(b), 16))
#include LIFT_C
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/mman.h>
#include <xmmintrin.h>

extern int spu_run_with_halt(void(SPU_ABI*)(spu_context*), spu_context*);
extern void spu_begin_image(int);
uint8_t* vm_base;
uint32_t ppu_vm_size;
void spu_thread_publish_ctx(uint32_t tid, void* c) { (void)tid; (void)c; }
void ppu_resv_break_store(uint64_t ea) { (void)ea; }
void ps3_ww_report_inline(uint32_t a, uint64_t v, int w) { (void)a; (void)v; (void)w; }
unsigned long long ps3_ms_now(void) { return 0; }
uint32_t g_ww_lo = 0xFFFFFFFFu, g_ww_hi;
int g_resv_store_active;
uint32_t g_barrier_sync_watch;
uint32_t g_ydkj_real_spurs_ea, g_ydkj_real_taskset_ea, g_ydkj_real_taskid;
void spurs_ef_set_from_spu(uint32_t ea, uint16_t bits) { (void)ea; (void)bits; }
void ydkj_wake_all_event_flags(void) {}
void spurs_pm_build_context(spu_context* c, uint32_t a, uint32_t b, uint32_t d) { (void)c; (void)a; (void)b; (void)d; }
uint32_t g_spu_image_src_ea, g_spu_image_ls_start, g_spu_image_span;

#define FN jobmod_24a6b4a806a9_e1390_spu_func_000048B8
enum { STOP = 0x3FF00, IMG = 5 };
static uint64_t rs;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)(rs >> 16); }
static uint32_t fw(float f) { uint32_t w; memcpy(&w, &f, 4); return w; }
static float rf(float lo, float hi) { return lo + (hi - lo) * (float)(rnd() & 0xFFFFFF) / (float)0xFFFFFF; }
static int g_edge;
static uint32_t fl(float lo, float hi)
{
    if (g_edge && (rnd() & 7) == 0) {
        static const uint32_t e[] = {0x00000001u, 0x007FFFFFu, 0x80400000u, 0x7F7FFFFFu, 0xFF7FFFFFu, 0x00000000u,
                                     0x80000000u, 0x7F800000u, 0xFFC00000u, 0x7FFFFFFFu, 0x00800000u, 0x3F800001u,
                                     0x3F7FFFFFu, 0x0080000Fu, 0x437F0000u, 0x437F0001u, 0x5F800000u, 0x1F800000u};
        return e[rnd() % (sizeof e / sizeof e[0])];
    }
    return fw(rf(lo, hi));
}
static uint8_t ls0[0x40000];
static u128 g0[128];
static void wr(uint32_t a, uint32_t w)
{
    a &= 0x3FFFFu;
    ls0[a] = (uint8_t)(w >> 24); ls0[(a + 1) & 0x3FFFF] = (uint8_t)(w >> 16);
    ls0[(a + 2) & 0x3FFFF] = (uint8_t)(w >> 8); ls0[(a + 3) & 0x3FFFF] = (uint8_t)w;
}
static uint32_t make_state(int kind, uint32_t* nverts)
{
    for (uint32_t a = 0; a < 0x40000; a += 4) wr(a, kind == 7 ? rnd() : (rnd() & 1) ? fl(-50, 50) : rnd());
    for (int r = 0; r < 128; r++) for (int l = 0; l < 4; l++) g0[r]._u32[l] = rnd();
    g_edge = kind == 3;
    uint32_t sp = 0x3E000u + 16u * (rnd() % 64), J = 0x01000u + 16u * (rnd() % 32), I = 0x02000u + 16u * (rnd() % 32);
    uint32_t L = 0x03000u + 16u * (rnd() % 8);
    uint32_t buf = rnd() & 1, count = 1 + rnd() % 64, src = 0x08000u + 16u * (rnd() % 64), out = 0x20000u + 16u * (rnd() % 64);
    uint32_t Ip = I, Lp = L;   /* the pointers passed; the records are written at I, L (lqd ignores the low 4 bits) */
    if (kind == 4) { sp += 4u * (1 + rnd() % 3); src += 1 + rnd() % 15; out += 1 + rnd() % 15; Ip += rnd() % 16; Lp += rnd() % 16; }
    if (kind == 5) {
        if (rnd() & 1) out = src + 24u * (rnd() % 8) + (rnd() % 16);   /* outputs over later vertices */
        else { out = sp - 0xA0u - 64u + (rnd() % 96); count = 1 + rnd() % 40; }   /* over the register saves */
    }
    if (kind == 6) count = 0;
    if (kind != 7) {
        const uint32_t ent = J + 28u * buf;   /* src base/off, out base/off (split at random) */
        const uint32_t sb = src & ~0xFFu, ob = out & ~0x3FFu;
        wr(ent + 20, sb); wr(ent + 28, src - sb); wr(ent + 24, ob); wr(ent + 32, out - ob);
        /* geometry in reach of the point lights: rows ~ +-1, positions and translation +-60, lights +-100 with radius
         * 20..300, so attenuation and N.L are mostly non-zero (a batch out of every light's reach tests little) */
        for (int r = 0; r < 3; r++) {                                      /* rows [x y z s] */
            for (int c = 0; c < 3; c++) wr(I + 16u * r + 4u * c, fl(-1, 1));
            wr(I + 16u * r + 12, fl(0.25f, 4));
        }
        wr(I + 0x30, fl(-60, 60)); wr(I + 0x34, fl(-60, 60)); wr(I + 0x38, fl(-60, 60));
        wr(I + 0x3C, (count << 16) | (rnd() & 0xFFFFu));                  /* count, (bits 8-15 random), alpha */
        wr(I + 0x48, rnd());                                               /* ambient bytes */
        wr(I + 0x4C, rnd());                                               /* t', blocks A/B, the rest random */
        for (uint32_t k = 0; k < 16; k++) {                                /* light blocks: col0 wrap0 dir0 . col1 wrap1 dir1 */
            const uint32_t b = L + 64u * k;
            for (int c = 0; c < 3; c++) { wr(b + 4u * c, fl(0, 2)); wr(b + 32 + 4u * c, fl(0, 2)); }
            wr(b + 12, fl(-1, 1)); wr(b + 44, fl(-1, 1));
            for (int c = 0; c < 4; c++) { wr(b + 16 + 4u * c, fl(-1, 1)); wr(b + 48 + 4u * c, fl(-1, 1)); }
        }
        for (uint32_t k = 0; k < 4; k++) {                                 /* point lights: colour, position + radius */
            const uint32_t b = L + 0x400 + 32u * k;
            for (int c = 0; c < 4; c++) wr(b + 4u * c, fl(0, 300));
            for (int c = 0; c < 3; c++) wr(b + 16 + 4u * c, fl(-100, 100));
            wr(b + 28, (rnd() % 16) == 0 ? fl(-5, 5) : fl(20, 300));
        }
        for (uint32_t v = 0; v < count; v++) {
            for (int c = 0; c < 3; c++) wr(src + 24u * v + 4u * c, fl(-60, 60));
            for (int c = 0; c < 3; c++) wr(src + 24u * v + 12 + 4u * c, fl(-1, 1));
        }
        g0[3]._u32[0] = J; g0[4]._u32[0] = Ip; g0[5]._u32[0] = buf; g0[6]._u32[0] = Lp;
    } else {
        for (int r = 3; r <= 6; r++) g0[r]._u32[0] = rnd() & 0x3FFFFu;   /* random LS pointers, any alignment */
        g0[3]._u32[0] &= ~3u;   /* the job block word-aligned, so the entry words below are the ones the job reads */
        g0[5]._u32[0] = rnd() & 1;
        sp = 0x3F000u + 16u * (rnd() % 64);
        /* random LS and pointers, but the batch's vertices and outputs below the stack (an output over the stop word
         * would run garbage) and at most 255 vertices; everything else as the random LS left it */
        const uint32_t ent = g0[3]._u32[0] + 28u * g0[5]._u32[0];
        wr(ent + 20, rnd() % 0x30000u); wr(ent + 28, rnd() % 0x8000u); wr(ent + 24, rnd() % 0x30000u); wr(ent + 32, rnd() % 0x8000u);
        const uint32_t I7 = g0[4]._u32[0] & 0x3FFF0u;
        wr(I7 + 0x3C, (rnd() % 256u) << 16 | (rnd() & 0xFFFFu));
    }
    g0[1]._u32[0] = sp;
    memset(g0[0]._u32, 0, 16);
    g0[0]._u32[0] = STOP;
    wr(STOP, 0x00003FFEu);                                                 /* stop 0x3FFE */
    /* the vertex count the lifted code will see (kind 7: whatever the LS says) */
    const uint32_t I2 = g0[4]._u32[0] & 0x3FFF0u;
    *nverts = (((uint32_t)ls0[(I2 + 0x3C) & 0x3FFFF] << 8) | ls0[(I2 + 0x3D) & 0x3FFFF]);
    return sp;
}

static spu_context cl, cn;
static void run(spu_context* c, int mode, unsigned csr)
{
    memcpy(c->ls, ls0, 0x40000);
    memcpy(c->gpr, g0, sizeof g0);
    c->pc = 0x48B8; c->status = 0; c->stop_code = 0; c->host_depth = 0; c->image_id = IMG;
    rcn_mode_lightshrubs = mode;
    const unsigned csr0 = _mm_getcsr();
    _mm_setcsr(csr);
    spu_run_with_halt(FN, c);
    _mm_setcsr(csr0);
}
static int compare(const char* what, unsigned long long* vol)
{
    if ((cl.pc & 0x3FFFF) != STOP || (cn.pc & 0x3FFFF) != STOP) { printf("  %s: pc lifted 0x%05X native 0x%05X\n", what, cl.pc & 0x3FFFF, cn.pc & 0x3FFFF); return 1; }
    for (uint32_t a = 0; a < 0x40000; a++)
        if (cl.ls[a] != cn.ls[a]) { printf("  %s: LS 0x%05X lifted %02X native %02X\n", what, a, cl.ls[a], cn.ls[a]); return 1; }
    for (int r = 0; r < 128; r++) {
        const int abi = r == 0 || r == 1 || r >= 80;
        if (memcmp(&cl.gpr[r], &cn.gpr[r], 16)) {
            if (abi) { printf("  %s: r%d lifted %08X native %08X\n", what, r, cl.gpr[r]._u32[0], cn.gpr[r]._u32[0]); return 1; }
            ++*vol;
        }
    }
    return 0;
}

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e9 + t.tv_nsec; }

int main(int argc, char** argv)
{
    if (argc < 5) { fprintf(stderr, "usage: check SEED NSTATES MXCSR [verify] | bench COUNT REPS MXCSR\n"); return 2; }
    ppu_vm_size = 0xFFFFFFFFu;
    vm_base = mmap(0, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (vm_base == MAP_FAILED) return 8;
    spu_begin_image(IMG); jobmod_24a6b4a806a9_e1390_spu_recomp_register(); spu_begin_image(0);
    spu_context_init(&cl, 0); spu_context_init(&cn, 1);
    const unsigned csr = (unsigned)strtoul(argv[4], 0, 16);
    if (!strcmp(argv[1], "check")) {
        const uint64_t seed = strtoull(argv[2], 0, 0);
        const int n = atoi(argv[3]);
        const int verify = argc > 5 && !strcmp(argv[5], "verify");
        int bad = 0;
        unsigned long long verts = 0, vol = 0, kinds[8] = {0}, fchk = 0;
        for (int s = 0; s < n; s++) {
            rs = 0x9E3779B97F4A7C15ull ^ (seed * 0x100000001B3ull) ^ ((uint64_t)(s + 1) << 20);
            const int kind = s % 8;
            uint32_t nv = 0;
            make_state(kind, &nv);
            run(&cl, 0, csr);
            if (verify) {   /* verify mode on the native side's context: the lifted result, and no difference counted */
                const unsigned long long b0 = rcn_ver_bad;
                run(&cn, 2, csr);
                if (rcn_ver_bad != b0) { printf("  state %d kind %d: verify mode counted a difference\n", s, kind); bad++; }
            } else run(&cn, 1, csr);
            char what[64]; snprintf(what, sizeof what, "state %d kind %d count %u", s, kind, nv);
            if (compare(what, &vol)) { if (++bad >= 5) break; continue; }
            /* float-level check of the last vertex: the lift leaves its colour in r8 (before the clamps) and r19 */
            if (nv && !verify) {
                if (memcmp(t_c8, cl.gpr[8]._u32, 16) || memcmp(t_c19, cl.gpr[19]._u32, 16)) {
                    printf("  %s: last colour lifted r8 %08X %08X %08X native %08X %08X %08X\n", what, cl.gpr[8]._u32[0],
                           cl.gpr[8]._u32[1], cl.gpr[8]._u32[2], t_c8[0], t_c8[1], t_c8[2]);
                    if (++bad >= 5) break;
                    continue;
                }
                fchk++;
            }
            verts += nv; kinds[kind]++;
        }
        printf("check: %s seed %llu, %d states (%llu vertices; kinds %llu/%llu/%llu/%llu/%llu/%llu/%llu/%llu), MXCSR %04X%s: "
               "LS 256 KiB + r0 r1 r80-r127 + pc %s, last-vertex colour floats (r8, r19) equal in %llu; volatile registers differing (not compared): %llu%s\n",
               bad ? "FAIL" : "PASS", (unsigned long long)seed, n, verts, kinds[0], kinds[1], kinds[2], kinds[3], kinds[4],
               kinds[5], kinds[6], kinds[7], csr, verify ? " (verify mode)" : "", bad ? "DIFFER" : "equal", fchk, vol,
               verify ? "" : "");
        if (verify) printf("check: verify counters: %llu batches, %llu differ, %llu unfinished\n", rcn_ver_n, rcn_ver_bad, rcn_ver_unf);
        return bad ? 1 : 0;
    }
    if (!strcmp(argv[1], "bench")) {
        const uint32_t count = (uint32_t)atoi(argv[2]);
        const int reps = atoi(argv[3]);
        rs = 12345;
        uint32_t nv;
        do { make_state(0, &nv); } while (0);
        /* set the count by hand (the generator wrote 1..64 vertices; write more) */
        const uint32_t I = g0[4]._u32[0], J = g0[3]._u32[0] + 28u * g0[5]._u32[0];
        const uint32_t src = ((uint32_t)ls0[J + 20] << 24 | (uint32_t)ls0[J + 21] << 16 | (uint32_t)ls0[J + 22] << 8 | ls0[J + 23]) +
                             ((uint32_t)ls0[J + 28] << 24 | (uint32_t)ls0[J + 29] << 16 | (uint32_t)ls0[J + 30] << 8 | ls0[J + 31]);
        for (uint32_t v = 0; v < count; v++) {
            for (int c = 0; c < 3; c++) wr(src + 24u * v + 4u * c, fw(rf(-60, 60)));
            for (int c = 0; c < 3; c++) wr(src + 24u * v + 12 + 4u * c, fw(rf(-1, 1)));
        }
        wr(I + 0x3C, (count << 16) | 0xFF);
        double best[2] = {1e30, 1e30};
        for (int round = 0; round < 5; round++)
            for (int side = 0; side < 2; side++) {
                spu_context* c = side ? &cn : &cl;
                run(c, side, csr);   /* warm, and the state for the timed runs */
                const double t0 = now();
                for (int i = 0; i < reps; i++) {
                    memcpy(c->gpr, g0, sizeof g0);
                    c->pc = 0x48B8; c->status = 0; c->host_depth = 0;
                    const unsigned csr0 = _mm_getcsr(); _mm_setcsr(csr);
                    spu_run_with_halt(FN, c);
                    _mm_setcsr(csr0);
                }
                const double ns = (now() - t0) / ((double)reps * count);
                if (ns < best[side]) best[side] = ns;
            }
        unsigned long long vol = 0;
        const int eq = !compare("bench", &vol);
        printf("bench: %u vertices per batch, %d batches x 5 rounds, MXCSR %04X: lifted %.1f ns/vertex, native %.1f ns/vertex, "
               "%.1fx; outputs %s\n", count, reps, csr, best[0], best[1], best[0] / best[1], eq ? "equal" : "DIFFER");
        return eq ? 0 : 1;
    }
    return 2;
}
