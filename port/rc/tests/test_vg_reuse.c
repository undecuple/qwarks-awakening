/* Host test (no GPU): R&C patch 7144's GPU-fetch block reuse (rsx_vg_reuse.h). For random vertex layouts over every
 * RSX vertex type, size, stride and offset, an "uploaded" draw U is planned over a wide element range, then candidate
 * draws C over the same arrays with random ranges and base indices (inside, partly outside and outside U's range),
 * and variants with a changed stride, offset, type or size. For every C that rsx_vgr_covers accepts, every reference
 * of C is decoded through U's block with U's table and through C's own fresh block, both with the shared decode
 * compiled as C (RSX_VG_C_REFERENCE), and compared with the CPU fetch (rsx_vertex_fetch_many): any float that differs
 * bit for bit fails. rsx_vgr_bytes_same must say "same" for unchanged guest bytes and "changed" after one byte of C's
 * range is flipped. Exit 0 = PASS. Build: run_vg_reuse_test.sh. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rsx_dispatch.h"
#include "rsx_vertex_compact.h"
#include "rsx_vertex_formats.h"
static const unsigned char* g_blk; static const float* g_lut;
static unsigned vg_raw_load(unsigned a) { unsigned w; memcpy(&w, g_blk + a, 4); return w; }   /* little-endian host */
#define VG_RAW(a) vg_raw_load(a)
#define VG_LUT(i) g_lut[i]
#define RSX_VG_C_REFERENCE 1
#include "rsx_vtx_gpu.h"
#include "rsx_vg_reuse.h"

static unsigned char* mem;
static const u8* gp(void* u, u32 loc, u32 off, u32 n) { (void)u; (void)n; return mem + (loc ? 0x800000u : 0u) + off; }
static unsigned rs = 7144u;
static unsigned rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static int fails, covered, rejected, compared_floats, verify_ok, verify_caught;

typedef struct { int nattr; u32 types[4], sizes[4], strides[4], offs[4], locs[4]; } layout_t;
typedef struct { rsx_vertex_fetch_plan plan; rsx_vg_draw d; rsx_vgr_key k; rsx_vertex_ref refs[600]; u32 nref; int ok; } draw_t;

static void plan_draw(const layout_t* L, u32 lo, u32 span, u32 nref, u32 base_index, draw_t* D)
{
    static rsx_dispatch r; memset(&r, 0, sizeof r);
    u32 mask = 0;
    for (int a = 0; a < L->nattr; a++) {
        r.regs[(0x1740 >> 2) + a] = L->types[a] | (L->sizes[a] << 4) | (L->strides[a] << 8);
        r.regs[(0x1680 >> 2) + a] = L->offs[a] | (L->locs[a] << 31);
        mask |= 1u << a;
    }
    rsx_vertex_layout_plan layout; rsx_vertex_layout_plan_init(&layout, mask);
    rsx_vertex_fetch_plan_init(&D->plan, &r, &layout, gp, NULL);
    D->nref = nref;
    for (u32 i = 0; i < nref; i++) { D->refs[i].vertex_id = lo + rnd() % span; D->refs[i].base_index = base_index; }
    D->refs[0].vertex_id = lo; D->refs[nref - 1].vertex_id = lo + span - 1;   /* pin the range ends */
    rsx_vertex_fetch_plan_prepare(&D->plan, D->refs, nref);
    D->ok = rsx_vg_plan(&D->plan, 8u << 20, &D->d) == RSX_VG_OK;
    if (D->ok) rsx_vgr_key_build(&D->plan, &D->d, &D->k);
}

static void decode(const draw_t* tab_of, const unsigned char* blk, const draw_t* D, u32 i, u32 s, float out[4])
{
    g_blk = blk;
    const u32 a = D->plan.layout.attrs[s];
    const rsx_vg_attr* t = &tab_of->d.table[a];
    const u32 e = rsx_vg_element(&D->refs[i]);
    for (u32 c = 0; c < 4; c++) out[c] = vg_fetch(t->base, t->stride, t->fmt, t->lim, t->dflt[c], e, c);
}

static unsigned char blk_u[9u << 20], blk_c[9u << 20];
static u8 cpu[600 * 16 * 16];

static void check_pair(const layout_t* L, const draw_t* U, const draw_t* C, const char* tag)
{
    if (!U->ok || !C->ok) return;
    if (!rsx_vgr_covers(&U->k, &C->k)) { rejected++; return; }
    covered++;
    rsx_vg_write_block(&U->d, blk_u);
    rsx_vg_write_block(&C->d, blk_c);
    if (!rsx_vertex_fetch_many((rsx_vertex_fetch_plan*)&C->plan, C->refs, C->nref, cpu)) { printf("cpu fetch failed %s\n", tag); fails++; return; }
    for (u32 i = 0; i < C->nref; i++)
        for (u32 s = 0; s < C->plan.layout.count; s++) {
            float viaU[4], viaC[4];
            decode(U, blk_u, C, i, s, viaU);
            decode(C, blk_c, C, i, s, viaC);
            for (u32 c = 0; c < 4; c++) {
                float h; memcpy(&h, cpu + i * C->plan.layout.stride + s * 16 + c * 4, 4);
                compared_floats++;
                if (memcmp(&viaU[c], &viaC[c], 4) || memcmp(&viaU[c], &h, 4)) {
                    if (fails < 20) printf("MISMATCH %s ref %u attr slot %u comp %u: reused %g fresh %g cpu %g\n",
                                           tag, i, s, c, viaU[c], viaC[c], h);
                    fails++;
                }
            }
        }
    /* the verify helper: unchanged bytes are "same"; one flipped byte inside C's range of attribute 0 is "changed" */
    if (rsx_vgr_bytes_same(&C->k, &U->d, blk_u)) verify_ok++;
    else { printf("VERIFY false alarm %s\n", tag); fails++; }
    for (u32 a = 0; a < RSX_DSP_NUM_VERTEX_ATTR; a++) {
        const rsx_vgr_attr* c = &C->k.a[a];
        if (!c->fmt) continue;
        u8* p = (u8*)(c->ptr0 + (uintptr_t)(c->first + (c->last - c->first) / 2) * c->stride);
        *p ^= 0x5A;
        const int same = rsx_vgr_bytes_same(&C->k, &U->d, blk_u);
        *p ^= 0x5A;
        if (same) { printf("VERIFY missed a changed byte %s attr %u\n", tag, a); fails++; }
        else verify_caught++;
        break;
    }
    (void)L;
}

static void random_layout(layout_t* L)
{
    L->nattr = 1 + rnd() % 4;
    u32 stride = 4 + (rnd() % 15) * 4;
    for (int a = 0; a < L->nattr; a++) {
        L->types[a] = 1 + rnd() % 7;
        L->sizes[a] = L->types[a] == 6 ? 1 : 1 + rnd() % 4;
        L->strides[a] = (rnd() % 4) ? stride : 4 + (rnd() % 15) * 4;
        L->offs[a] = 0x10000u + (rnd() % 0x8000u);
        L->locs[a] = rnd() & 1;
    }
}

int main(void)
{
    mem = calloc(1, 0x1000000u);
    for (u32 i = 0; i < 0x1000000u; i++) mem[i] = (unsigned char)rnd();
    for (u32 i = 0; i < 0x1000000u; i += 4) { if ((mem[i] & 0x7C) == 0x7C) mem[i] &= 0x83; }   /* fewer HALF NaN/Inf */
    static float lut[RSX_VG_LUT_WORDS]; rsx_vg_lut_build(lut); g_lut = lut;
    static draw_t U, C;
    int false_accept = 0;
    for (int k = 0; k < 3000; k++) {
        layout_t L; random_layout(&L);
        const u32 ulo = rnd() % 3000, uspan = 64 + rnd() % 2000, ubase = rnd() % 4 ? 0 : rnd() % 64;
        plan_draw(&L, ulo, uspan, 1 + rnd() % 500 + 2, ubase, &U);
        for (int j = 0; j < 6; j++) {
            /* same arrays: inside, then random (partly outside) ranges, other base indices */
            const int inside = j < 3;
            const u32 base = (j == 2) ? ubase + rnd() % 8 : ubase;
            u32 lo, span;
            if (inside) { span = 1 + rnd() % uspan; lo = ulo + rnd() % (uspan - span + 1); if (base > ubase) { lo = lo > base - ubase ? lo - (base - ubase) : lo; } }
            else { lo = rnd() % 5000; span = 1 + rnd() % 2500; }
            plan_draw(&L, lo, span, 1 + rnd() % 500 + 2, base, &C);
            check_pair(&L, &U, &C, inside ? "same-arrays" : "random-range");
            /* a changed array: must never be accepted */
            layout_t M = L; const int a = rnd() % M.nattr, what = rnd() % 4;
            if (what == 0) M.offs[a] += 4 * (1 + rnd() % 8);
            else if (what == 1) M.strides[a] += 4;
            else if (what == 2) M.types[a] = M.types[a] % 7 + 1;
            else M.sizes[a] = M.types[a] == 6 ? 1 : M.sizes[a] % 4 + 1;
            if (what == 3 && M.types[a] == 6) M.offs[a] += 4;   /* CMP32 has one size: change the offset instead */
            if (what == 2 && M.types[a] == 6) M.sizes[a] = 1;
            plan_draw(&M, ulo, uspan, 8, ubase, &C);
            if (U.ok && C.ok && rsx_vgr_covers(&U.k, &C.k)) { false_accept++; if (false_accept < 5) printf("ACCEPTED a changed array (what %d)\n", what); }
        }
    }
    if (false_accept) fails += false_accept;
    printf("covered %d (decoded %d floats, verify same %d, verify caught %d), rejected %d, changed arrays accepted %d\n",
           covered, compared_floats, verify_ok, verify_caught, rejected, false_accept);
    if (covered < 1000 || rejected < 1000) { printf("FAIL: too few cases of one kind\n"); fails++; }
    printf(fails ? "FAIL (%d)\n" : "PASS\n", fails);
    return fails ? 1 : 0;
}
