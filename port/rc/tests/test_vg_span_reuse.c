/* Host test (no GPU): R&C patch 7145's GPU-fetch span reuse (rsx_vg_span_reuse.h). Part 1, the containment rule on a
 * hand-made index: exact start and exact end are contained, one byte before or past is not, a span inside at an
 * offset & 3 maps to the entry's offset plus the same distance, a lap / walker pass / frame slot change and a forget
 * empty the index. Part 2, mode 0 (inline table, nothing reused) writes the same bytes as rsx_vg_write_block for random
 * layouts. Part 3, a simulated vertex ring as live draw lays it out (rsx_live_draw.c ld_vgs_plan/write/commit: slab of
 * tables, fresh spans at the cursor, laps, walker passes, method forgets): random draws over a few shared guest vertex
 * buffers (interleaved and separate arrays, every RSX type, byte offsets & 3), half of them inside a recent draw's
 * range. Every reference of every draw is decoded through its slab table over the ring and through a fresh block of
 * its own (the shared decode compiled as C, RSX_VG_C_REFERENCE) and with the CPU fetch: any float that differs bit for
 * bit fails. The last draws of every lap are decoded again at the lap's end (later writes clobbered nothing). Mode 2's
 * compare catches a changed guest byte under a reused span. Exit 0 = PASS. Build: run_vg_span_reuse_test.sh. */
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
#include "rsx_vg_span_reuse.h"

static unsigned char* mem;
static const u8* gp(void* u, u32 loc, u32 off, u32 n) { (void)u; (void)n; return mem + (loc ? 0x800000u : 0u) + off; }
static unsigned rs = 7145u;
static unsigned rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static int fails;
#define CHECK(c, ...) do { if (!(c)) { if (fails < 30) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } fails++; } } while (0)

typedef struct { int nattr; u32 types[4], sizes[4], strides[4], offs[4], locs[4]; } layout_t;
typedef struct { rsx_vertex_fetch_plan plan; rsx_vg_draw d; rsx_vertex_ref refs[400]; u32 nref; int ok; u32 tab; } draw_t;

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
}

static void decode(const rsx_vg_attr* t, const unsigned char* blk, const draw_t* D, u32 i, float out[4])
{
    g_blk = blk;
    const u32 e = rsx_vg_element(&D->refs[i]);
    for (u32 c = 0; c < 4; c++) out[c] = vg_fetch(t->base, t->stride, t->fmt, t->lim, t->dflt[c], e, c);
}

static unsigned char blk_c[9u << 20];
static u8 cpu[400 * 16 * 16];
static long long compared_floats;

/* Decode every reference of D through the table at ring + tab and through a fresh block; both must equal the CPU
 * fetch bit for bit. */
static void check_draw(const draw_t* D, const u8* ring, const char* tag)
{
    rsx_vg_write_block(&D->d, blk_c);
    if (!rsx_vertex_fetch_many((rsx_vertex_fetch_plan*)&D->plan, D->refs, D->nref, cpu)) { CHECK(0, "cpu fetch %s", tag); return; }
    rsx_vg_attr tab[RSX_DSP_NUM_VERTEX_ATTR]; memcpy(tab, ring + D->tab, sizeof tab);
    for (u32 i = 0; i < D->nref; i++)
        for (u32 s = 0; s < D->plan.layout.count; s++) {
            const u32 a = D->plan.layout.attrs[s];
            float viaR[4], viaF[4];
            decode(&tab[a], ring + D->tab, D, i, viaR);
            decode(&D->d.table[a], blk_c, D, i, viaF);
            const u32 e = rsx_vg_element(&D->refs[i]);
            if (tab[a].fmt) {   /* the address the shader forms stays at or below lim and inside the ring */
                const u32 at = tab[a].base + e * tab[a].stride;
                CHECK(at <= tab[a].lim, "%s address above lim", tag);
            }
            for (u32 c = 0; c < 4; c++) {
                float h; memcpy(&h, cpu + i * D->plan.layout.stride + s * 16 + c * 4, 4);
                compared_floats++;
                CHECK(!memcmp(&viaR[c], &viaF[c], 4) && !memcmp(&viaR[c], &h, 4),
                      "%s ref %u attr %u comp %u: ring %g fresh %g cpu %g", tag, i, a, c, viaR[c], viaF[c], h);
            }
        }
}

static void random_layout(layout_t* L, u32 buf_off, int interleaved)
{
    L->nattr = 1 + rnd() % 4;
    const u32 stride = 4 + (rnd() % 15) * 4;
    const u32 loc = rnd() & 1;
    for (int a = 0; a < L->nattr; a++) {
        L->types[a] = 1 + rnd() % 7;
        L->sizes[a] = L->types[a] == 6 ? 1 : 1 + rnd() % 4;
        L->strides[a] = interleaved ? stride : 4 + (rnd() % 15) * 4;
        L->offs[a] = buf_off + (interleaved ? rnd() % stride : (u32)a * 0x40000u + rnd() % 64);   /* & 3 offsets too */
        L->locs[a] = loc;
    }
}

/* ---- part 1: the containment rule ---- */
static void part1(void)
{
    static rsx_vgs_index x; memset(&x, 0, sizeof x);
    rsx_vgs_check(&x, 1, 1, &x);
    u8* S = mem + 0x1001;   /* & 3 = 1 */
    rsx_vgs_add(&x, S, 100, 5001);
    CHECK(rsx_vgs_find(&x, S, 100) == 5001, "exact span");
    CHECK(rsx_vgs_find(&x, S + 10, 90) == 5011, "exact end");
    CHECK(rsx_vgs_find(&x, S + 99, 1) == 5100, "last byte");
    CHECK(rsx_vgs_find(&x, S + 10, 91) == RSX_VGS_NONE, "one byte past the end");
    CHECK(rsx_vgs_find(&x, S, 101) == RSX_VGS_NONE, "one byte longer");
    CHECK(rsx_vgs_find(&x, S - 1, 10) == RSX_VGS_NONE, "one byte before");
    CHECK(rsx_vgs_find(&x, S + 100, 1) == RSX_VGS_NONE, "first byte after");
    for (u32 k = 0; k < 4; k++) {
        const u32 at = rsx_vgs_find(&x, S + 3 + k, 8);
        CHECK(at == 5004 + k && (at & 3u) == ((uintptr_t)(S + 3 + k) & 3u), "offset & 3 = %u keeps the host alignment", k);
    }
    CHECK(rsx_vgs_check(&x, 1, 1, &x) == 0 && x.n == 1, "same stamp keeps");
    CHECK(rsx_vgs_check(&x, 2, 1, &x) == 1 && rsx_vgs_find(&x, S, 1) == RSX_VGS_NONE, "lap reset forgets");
    rsx_vgs_add(&x, S, 100, 5001);
    CHECK(rsx_vgs_check(&x, 2, 2, &x) == 1 && rsx_vgs_find(&x, S, 1) == RSX_VGS_NONE, "walker pass forgets");
    rsx_vgs_add(&x, S, 100, 5001);
    CHECK(rsx_vgs_check(&x, 2, 2, &fails) == 1 && rsx_vgs_find(&x, S, 1) == RSX_VGS_NONE, "frame slot forgets");
    rsx_vgs_add(&x, S, 100, 5001);
    rsx_vgs_clear(&x);
    CHECK(rsx_vgs_find(&x, S, 1) == RSX_VGS_NONE, "forget by method");
    for (u32 k = 0; k < RSX_VGS_WAYS + 3; k++) rsx_vgs_add(&x, mem + 0x200000 + k * 1000, 500, k * 1000);   /* bounded */
    CHECK(x.n == RSX_VGS_WAYS, "bounded index");
    CHECK(rsx_vgs_find(&x, mem + 0x200000 + (RSX_VGS_WAYS + 2) * 1000 + 499, 1) == (RSX_VGS_WAYS + 2) * 1000 + 499, "newest kept");
    CHECK(rsx_vgs_find(&x, mem + 0x200000, 1) == RSX_VGS_NONE, "oldest dropped");
}

/* ---- part 2: mode 0 = rsx_vg_write_block's bytes ---- */
static unsigned char ring2[9u << 20];
static void part2(void)
{
    static draw_t D;
    int n = 0;
    for (int k = 0; k < 2000; k++) {
        layout_t L; random_layout(&L, 0x10000u + rnd() % 0x8000u, rnd() & 1);
        plan_draw(&L, rnd() % 3000, 1 + rnd() % 2000, 2 + rnd() % 300, rnd() % 4 ? 0 : rnd() % 64, &D);
        if (!D.ok) continue;
        rsx_vgs_layout lay; rsx_vgs_place(&D.d, NULL, NULL, &lay);
        CHECK(lay.n_reused == 0 && RSX_VG_TABLE_BYTES + lay.fresh_bytes == D.d.block_bytes, "inline size");
        memset(ring2, 0xCD, D.d.block_bytes); memset(blk_c, 0xCD, D.d.block_bytes);
        rsx_vgs_write(&D.d, &lay, ring2, 0, RSX_VG_TABLE_BYTES);
        rsx_vg_write_block(&D.d, blk_c);
        CHECK(!memcmp(ring2, blk_c, D.d.block_bytes), "mode 0 bytes differ from rsx_vg_write_block (draw %d)", k);
        n++;
    }
    printf("part 2: %d blocks byte-identical to rsx_vg_write_block\n", n);
}

/* ---- part 3: the simulated ring ---- */
#define RING (48u << 20)
#define SLAB_SLOTS 64u
#define KEEP 24
static unsigned char* ring;
static void part3(void)
{
    static rsx_vgs_index x; memset(&x, 0, sizeof x);
    static draw_t D, kept[KEEP];
    static layout_t fam[12]; static u32 fam_lo[12], fam_span[12];
    for (int f = 0; f < 12; f++) {   /* 4 shared buffers, 3 layouts over each */
        random_layout(&fam[f], 0x10000u + (u32)(f / 3) * 0x100000u + (f % 3) * (rnd() % 16), (f / 3) % 2 == 0);
        fam_lo[f] = 0; fam_span[f] = 2000;
    }
    u32 epoch = 1, pass = 1, vb_used = 0, slab_off = 0, slab_used = 0, slab_epoch = 0; int slab_ok = 0;
    int nkept = 0;
    long long draws = 0, spans = 0, contained = 0, laps = 0, slabs = 0, forgets = 0, bytes_full = 0, bytes_span = 0,
              verify_bad = 0, recheck = 0, verify_caught = 0;
    for (int k = 0; k < 30000; k++) {
        const int f = rnd() % 12;
        u32 lo, span;
        if (rnd() % 2) {   /* inside the family's recent range */
            span = 1 + rnd() % fam_span[f]; lo = fam_lo[f] + rnd() % (fam_span[f] - span + 1);
        } else {
            lo = rnd() % 6000; span = 1 + rnd() % 1500;
            fam_lo[f] = lo; fam_span[f] = span;
        }
        plan_draw(&fam[f], lo, span, 2 + rnd() % 300, 0, &D);
        if (!D.ok) continue;
        if (rnd() % 400 == 0) pass++;                        /* a walker pass boundary */
        if (rnd() % 300 == 0) { if (x.n) forgets++; rsx_vgs_clear(&x); }   /* a guest-visible method */
        const int mode = (k % 5 == 0) ? 2 : 1;
        /* ld_vgs_plan */
        u32 payload = 4u * (1 + rnd() % 300);
        if (rsx_vgs_check(&x, epoch, pass, ring)) forgets++;
        int new_slab = !(slab_ok && slab_epoch == epoch && slab_used < SLAB_SLOTS);
        rsx_vgs_layout lay; rsx_vgs_place(&D.d, new_slab ? NULL : &x, mode == 2 ? ring : NULL, &lay);
        u64 bytes = payload + 256u + (new_slab ? SLAB_SLOTS * RSX_VG_TABLE_BYTES : 0u) + lay.fresh_bytes;
        if (vb_used + bytes > RING) {   /* lap: re-check the last draws, then reset */
            for (int j = 0; j < nkept; j++) { check_draw(&kept[j], ring, "lap-end recheck"); recheck++; }
            nkept = 0;
            vb_used = 0; epoch++; laps++;
            memset(ring, 0xEE, RING);   /* the next lap overwrites the ring: a stale reuse decodes garbage */
            if (rsx_vgs_check(&x, epoch, pass, ring)) forgets++;
            new_slab = 1;
            rsx_vgs_place(&D.d, NULL, mode == 2 ? ring : NULL, &lay);
            bytes = payload + 256u + SLAB_SLOTS * RSX_VG_TABLE_BYTES + lay.fresh_bytes;
        }
        memset(ring + vb_used, 0xAB, payload);
        const u32 at = (vb_used + payload + 255u) & ~255u;
        u32 tab, fresh_off;
        if (new_slab) { tab = at; fresh_off = at + SLAB_SLOTS * RSX_VG_TABLE_BYTES; }
        else { tab = slab_off + slab_used * RSX_VG_TABLE_BYTES; fresh_off = at; }
        CHECK(fresh_off % 16u == 0 && tab % 256u == 0, "ring alignment");
        for (u32 i = 0; i < D.d.n_span; i++)
            CHECK((lay.fresh[i] ? fresh_off + lay.at[i] : lay.at[i]) >= tab + RSX_VG_TABLE_BYTES &&
                  ((lay.fresh[i] ? fresh_off + lay.at[i] : lay.at[i]) & 3u) == ((uintptr_t)D.d.span[i].src & 3u),
                  "span below its table or off the host alignment");
        rsx_vgs_write(&D.d, &lay, ring, tab, fresh_off);
        D.tab = tab;
        /* a dropped draw (no commit) every so often: its bytes are overwritten by the next one */
        if (rnd() % 50 == 0) continue;
        vb_used += (u32)bytes;
        /* ld_vgs_commit */
        if (new_slab) { slab_ok = 1; slab_off = at; slab_used = 0; slab_epoch = epoch; if (x.n) forgets++; rsx_vgs_clear(&x); slabs++; }
        slab_used++;
        rsx_vgs_commit(&x, &D.d, &lay, fresh_off);
        draws++; spans += D.d.n_span; contained += lay.n_reused; verify_bad += lay.verify_bad;
        bytes_full += D.d.block_bytes; bytes_span += RSX_VG_TABLE_BYTES + lay.fresh_bytes;
        check_draw(&D, ring, mode == 2 ? "draw (verify)" : "draw");
        if (nkept < KEEP) kept[nkept++] = D; else kept[rnd() % KEEP] = D;
        /* mode 2: a changed guest byte under a span this draw reused must be caught by the next identical draw */
        if (mode == 2 && lay.n_reused && rnd() % 4 == 0) {
            u32 i = 0; while (lay.fresh[i]) i++;
            /* still indexed after this draw's own spans went in (the round robin may have dropped it) */
            if (rsx_vgs_find(&x, D.d.span[i].src, D.d.span[i].bytes) != RSX_VGS_NONE) {
                u8* p = (u8*)D.d.span[i].src + D.d.span[i].bytes / 2;
                *p ^= 0x5A;
                rsx_vgs_layout l2; rsx_vgs_place(&D.d, &x, ring, &l2);
                CHECK(l2.verify_bad >= 1 && l2.fresh[i], "verify missed a changed guest byte under a reused span");
                *p ^= 0x5A;
                verify_caught++;
            }
        }
    }
    for (int j = 0; j < nkept; j++) { check_draw(&kept[j], ring, "final recheck"); recheck++; }
    printf("part 3: %lld draws, %lld spans, %lld contained (%.1f %%), laps %lld, slabs %lld, forgets %lld, rechecked %lld,"
           " verify-bad %lld, verify caught %lld, bytes %.1f MB as blocks vs %.1f MB with span reuse, %lld floats compared\n",
           draws, spans, contained, spans ? 100.0 * contained / spans : 0.0, laps, slabs, forgets, recheck, verify_bad, verify_caught,
           bytes_full / 1048576.0, bytes_span / 1048576.0, compared_floats);
    CHECK(verify_bad == 0, "verify false alarm (%lld)", verify_bad);
    CHECK(contained > 5000 && laps >= 2 && slabs > 50 && forgets > 20 && verify_caught > 100, "too few cases of one kind");
}

int main(void)
{
    mem = calloc(1, 0x1000000u);
    ring = calloc(1, RING + 64u);
    for (u32 i = 0; i < 0x1000000u; i++) mem[i] = (unsigned char)rnd();
    for (u32 i = 0; i < 0x1000000u; i += 4) { if ((mem[i] & 0x7C) == 0x7C) mem[i] &= 0x83; }   /* fewer HALF NaN/Inf */
    static float lut[RSX_VG_LUT_WORDS]; rsx_vg_lut_build(lut); g_lut = lut;
    part1();
    part2();
    part3();
    printf(fails ? "FAIL (%d)\n" : "PASS\n", fails);
    return fails ? 1 : 0;
}
