/* Host test for R&C patch 7134 (rsx_tex_gather.h): a linear texture spanning several same-pitch colour surfaces is
 * gathered band by band, newest writer per row, uncovered rows (and rows a newer depth buffer overwrote) from guest
 * memory; single-surface hits and pitch mismatches are left to the old paths; the cache key changes with a source's
 * generation. Numbers of the A4O location 1 case from its draw dumps (2026-11-30). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rsx_tex_gather.h"

static int fails;
#define CHECK(c, msg) do { if (!(c)) { fprintf(stderr, "FAIL: %s (line %d)\n", msg, __LINE__); fails++; } } while (0)

static tg_src colour(uint32_t off, uint32_t pitch, uint32_t w, uint32_t h, uint32_t gen, uint32_t id)
{
    tg_src s = { off, pitch, w, h, gen, TG_COLOUR, id };
    return s;
}
static tg_src depth(uint32_t off, uint32_t pitch, uint32_t w, uint32_t h, uint32_t gen, uint32_t id)
{
    tg_src s = { off, pitch, w, h, gen, TG_OTHER, id };
    return s;
}

/* A4O loc 1: B = surface[30] 0x01B6D180, D 0x01C12180, both 480x352 pitch 1920; C = 0x01BA9180 480x352 pitch 1920. */
#define P 1920u
#define B_OFF 0x01B6D180u
#define C_OFF 0x01BA9180u
#define D_OFF 0x01C12180u
#define Z_OFF 0x01BE8180u

static void test_a4o_two_surfaces(void)
{
    tg_src s[2] = { colour(B_OFF, P, 480, 352, 100, 30), colour(D_OFF, P, 480, 352, 101, 31) };
    tg_band b[8];
    const int nb = tg_plan(C_OFF, P, 480, 352, s, 2, b, 8);
    CHECK(nb == 2, "A4O C: two bands");
    if (nb != 2) return;
    CHECK(b[0].row0 == 0 && b[0].rows == 224 && b[0].src == 0 && b[0].sy == 128 && b[0].sx == 0,
          "C rows 0-223 = B rows 128-351");
    CHECK(b[1].row0 == 224 && b[1].rows == 128 && b[1].src == 1 && b[1].sy == 0 && b[1].sx == 0,
          "C rows 224-351 = D rows 0-127");
    /* order of the source list does not matter */
    tg_src r[2] = { s[1], s[0] };
    tg_band c[8];
    CHECK(tg_plan(C_OFF, P, 480, 352, r, 2, c, 8) == 2 && c[0].src == 1 && c[0].sy == 128 && c[1].src == 0 &&
          c[1].sy == 0, "source order does not change the rows");
}

static void test_a4o_depth(void)
{
    /* The shadow depth (1536x1536 Z16, pitch 3072) starts 0x3F000 bytes into C = 134.4 rows: row 134 is the first
     * texture row it touches. Newer than B and D: rows 134-351 come from guest memory, marked with the depth. */
    tg_src s[3] = { colour(B_OFF, P, 480, 352, 100, 30), colour(D_OFF, P, 480, 352, 101, 31),
                    depth(Z_OFF, 3072, 1536, 1536, 500, 2) };
    tg_band b[8];
    int nb = tg_plan(C_OFF, P, 480, 352, s, 3, b, 8);
    CHECK(nb == 2, "depth newer: two bands");
    if (nb == 2) {
        CHECK(b[0].row0 == 0 && b[0].rows == 134 && b[0].src == 0 && b[0].sy == 128, "rows 0-133 from B");
        CHECK(b[1].row0 == 134 && b[1].rows == 218 && b[1].src == TG_GUEST && b[1].other == 2,
              "rows 134-351 guest, caused by the depth");
    }
    /* Depth older than both (last frame's shadow, then this frame's post chain): the colour wins everywhere. */
    s[2].gen = 50;
    nb = tg_plan(C_OFF, P, 480, 352, s, 3, b, 8);
    CHECK(nb == 2 && b[0].rows == 224 && b[1].src == 1 && b[1].other == -1, "depth older: B and D as without it");
    /* Depth between B and D: B's rows past row 134 lose to it, D's rows win again. */
    s[2].gen = 100; s[0].gen = 99; s[1].gen = 101;
    nb = tg_plan(C_OFF, P, 480, 352, s, 3, b, 8);
    CHECK(nb == 3 && b[0].rows == 134 && b[1].row0 == 134 && b[1].rows == 90 && b[1].src == TG_GUEST &&
          b[2].row0 == 224 && b[2].src == 1, "depth between: B 0-133, guest 134-223, D 224-351");
    /* A depth that never wrote (gen 0) is ignored. */
    s[2].gen = 0;
    nb = tg_plan(C_OFF, P, 480, 352, s, 3, b, 8);
    CHECK(nb == 2 && b[1].other == -1, "unwritten depth ignored");
}

static void test_newest_writer(void)
{
    /* E overlaps B's rows 200-351 (C rows 72-223) and is newer: it wins there; older, B keeps them. */
    const uint32_t E_OFF = B_OFF + 200u * P;
    tg_src s[3] = { colour(B_OFF, P, 480, 352, 100, 30), colour(D_OFF, P, 480, 352, 101, 31),
                    colour(E_OFF, P, 480, 152, 102, 7) };
    tg_band b[8];
    int nb = tg_plan(C_OFF, P, 480, 352, s, 3, b, 8);
    CHECK(nb == 3 && b[0].rows == 72 && b[0].src == 0 && b[1].row0 == 72 && b[1].rows == 152 && b[1].src == 2 &&
          b[1].sy == 0 && b[2].src == 1, "newer E wins rows 72-223");
    s[2].gen = 99;
    nb = tg_plan(C_OFF, P, 480, 352, s, 3, b, 8);
    CHECK(nb == 2 && b[0].src == 0 && b[0].rows == 224, "older E loses: B keeps rows 0-223");
    /* time order, not 'which surface was written this frame': D written last frame (gen 101) still beats an older B */
    s[2].gen = 0;   /* E never written: ignored */
    nb = tg_plan(C_OFF, P, 480, 352, s, 3, b, 8);
    CHECK(nb == 2 && b[0].src == 0 && b[1].src == 1, "unwritten E ignored");
}

static void test_uncovered_rows(void)
{
    /* Only B: C rows 0-223 from B, rows 224-351 from guest memory (7129 refused this window; it now gathers). */
    tg_src s[1] = { colour(B_OFF, P, 480, 352, 100, 30) };
    tg_band b[8];
    int nb = tg_plan(C_OFF, P, 480, 352, s, 1, b, 8);
    CHECK(nb == 2 && b[0].src == 0 && b[0].rows == 224 && b[1].src == TG_GUEST && b[1].row0 == 224 &&
          b[1].rows == 128 && b[1].other == -1, "B + guest tail");
    /* a surface starting after the texture: leading guest rows */
    tg_src d[1] = { colour(D_OFF, P, 480, 352, 101, 31) };
    nb = tg_plan(C_OFF, P, 480, 352, d, 1, b, 8);
    CHECK(nb == 2 && b[0].src == TG_GUEST && b[0].rows == 224 && b[1].src == 0 && b[1].row0 == 224 && b[1].sy == 0,
          "guest head + D (a surface whose base is after the texture's start)");
    /* a gap between two surfaces */
    tg_src g2[2] = { colour(B_OFF, P, 480, 300, 100, 30), colour(D_OFF, P, 480, 352, 101, 31) };
    nb = tg_plan(C_OFF, P, 480, 352, g2, 2, b, 8);
    CHECK(nb == 3 && b[0].rows == 172 && b[1].src == TG_GUEST && b[1].row0 == 172 && b[1].rows == 52 &&
          b[2].row0 == 224, "gap rows 172-223 from guest");
    /* nothing covers: not a gather (the guest path serves it, as before) */
    tg_src far[1] = { colour(0x00100000u, P, 480, 352, 5, 1) };
    CHECK(tg_plan(C_OFF, P, 480, 352, far, 1, b, 8) == -1, "no colour row: -1");
    CHECK(tg_plan(C_OFF, P, 480, 352, far, 0, b, 8) == -1, "no source: -1");
}

static void test_single_surface_unchanged(void)
{
    /* inside B (7005 window) and at B's base (base-offset alias): one source serves all rows -> -1, old paths */
    tg_src s[2] = { colour(B_OFF, P, 480, 352, 100, 30), colour(D_OFF, P, 480, 352, 101, 31) };
    tg_band b[8];
    CHECK(tg_plan(B_OFF + 16u * P, P, 480, 300, s, 2, b, 8) == -1, "window inside B: -1");
    CHECK(tg_plan(B_OFF, P, 480, 352, s, 2, b, 8) == -1, "exact B: -1");
    CHECK(tg_plan(B_OFF + 64u, P, 240, 352, s, 1, b, 8) == -1, "column window inside B: -1");
    /* a column window: x offset carried into the band */
    int nb = tg_plan(C_OFF + 64u, P, 240, 352, s, 2, b, 8);
    CHECK(nb == 2 && b[0].sx == 16 && b[1].sx == 16, "x = 64 bytes / 4 = texel 16 in both bands");
}

static void test_pitch_mismatch(void)
{
    /* the 2016x2016 pitch-4032 surface of location 4 covering the range is never a source (7129) */
    tg_src s[1] = { colour(0x01AC8180u, 4032, 1008, 2016, 900, 21) };
    tg_band b[8];
    CHECK(tg_plan(C_OFF, P, 480, 352, s, 1, b, 8) == -1, "pitch 4032 surface: rejected");
    /* host row wider than the guest pitch (7129's s->w * 4 > pitch) */
    tg_src wide[2] = { colour(B_OFF, P, 960, 352, 100, 30), colour(D_OFF, P, 480, 352, 101, 31) };
    int nb = tg_plan(C_OFF, P, 480, 352, wide, 2, b, 8);
    CHECK(nb == 2 && b[0].src == TG_GUEST && b[1].src == 1, "too-wide B refused, its rows from guest");
    /* window past the surface's columns, misaligned byte offset */
    tg_src narrow[2] = { colour(B_OFF, P, 240, 352, 100, 30), colour(D_OFF, P, 480, 352, 101, 31) };
    nb = tg_plan(C_OFF, P, 480, 352, narrow, 2, b, 8);
    CHECK(nb == 2 && b[0].src == TG_GUEST, "narrow B refused");
    tg_src mis[2] = { colour(B_OFF + 2u, P, 480, 352, 100, 30), colour(D_OFF, P, 480, 352, 101, 31) };
    nb = tg_plan(C_OFF, P, 480, 352, mis, 2, b, 8);
    CHECK(nb == 2 && b[0].src == TG_GUEST, "misaligned B refused");
    /* a texture wider than its pitch is never planned */
    CHECK(tg_plan(C_OFF, 1000, 480, 352, mis, 2, b, 8) == -1, "w*4 > pitch: -1");
}

static void test_key(void)
{
    tg_src s[2] = { colour(B_OFF, P, 480, 352, 100, 30), colour(D_OFF, P, 480, 352, 101, 31) };
    uint64_t res[2] = { 0x1000, 0x2000 };
    tg_band b[8];
    int nb = tg_plan(C_OFF, P, 480, 352, s, 2, b, 8);
    const uint64_t k0 = tg_key(b, nb, s, res, 0);
    CHECK(tg_key(b, nb, s, res, 0) == k0, "same inputs, same key (no re-gather)");
    s[1].gen = 205;   /* D written again (next frame's post chain) */
    nb = tg_plan(C_OFF, P, 480, 352, s, 2, b, 8);
    const uint64_t k1 = tg_key(b, nb, s, res, 0);
    CHECK(k1 != k0, "D's generation changed: re-gather");
    s[0].gen = 204;
    nb = tg_plan(C_OFF, P, 480, 352, s, 2, b, 8);
    CHECK(tg_key(b, nb, s, res, 0) != k1, "B's generation changed: re-gather");
    const uint64_t k2 = tg_key(b, nb, s, res, 0);
    res[1] = 0x3000;   /* D re-created (new resource) */
    CHECK(tg_key(b, nb, s, res, 0) != k2, "re-created source: re-gather");
    res[1] = 0x2000;
    CHECK(tg_key(b, nb, s, res, 7) != k2, "guest rows changed: re-gather");
    /* a source the plan does not use does not change the key */
    tg_src t[3] = { s[0], s[1], colour(0x00100000u, P, 480, 352, 1, 9) };
    uint64_t r3[3] = { res[0], res[1], 0x9000 };
    int nb3 = tg_plan(C_OFF, P, 480, 352, t, 3, b, 8);
    const uint64_t k3 = tg_key(b, nb3, t, r3, 0);
    t[2].gen = 77;
    nb3 = tg_plan(C_OFF, P, 480, 352, t, 3, b, 8);
    CHECK(tg_key(b, nb3, t, r3, 0) == k3, "unrelated surface written: no re-gather");
}

/* Property test against a byte model of guest memory: colour writers write their rows into memory in generation
 * order (oldest first), the texture then reads its rows; the gathered texture (bands applied to the surfaces' own
 * pixels and the untouched guest bytes) must equal it. Writers have the texture's pitch and are usable (x window
 * inside w), so the per-byte model and the per-row plan describe the same thing. */
static uint32_t rng = 12345u;
static uint32_t rnd(uint32_t n) { rng = rng * 1664525u + 1013904223u; return (rng >> 8) % n; }
static void test_property(void)
{
    enum { PB = 48, TW = 8, MEM = PB * 256, NS = 4 };
    static uint8_t guest[MEM], model[MEM], pix[NS][PB * 64];
    int cases = 0, gathered = 0;
    for (int it = 0; it < 4000; it++) {
        for (int i = 0; i < MEM; i++) guest[i] = (uint8_t)rnd(256);
        memcpy(model, guest, MEM);
        const uint32_t ns = 1 + rnd(NS);
        tg_src s[NS]; uint32_t order[NS];
        for (uint32_t i = 0; i < ns; i++) {
            const uint32_t h = 4 + rnd(40), w = 10 + rnd(3);   /* w*4 <= 48 = pitch */
            s[i] = colour(PB * (40 + rnd(120)), PB, w, h, 1 + rnd(1000), i);   /* x of the texture: 0 or 1, usable */
            for (uint32_t k = 0; k < PB * h; k++) pix[i][k] = (uint8_t)rnd(256);
            order[i] = i;
        }
        for (uint32_t i = 0; i < ns; i++)   /* write order = gen order */
            for (uint32_t j = i + 1; j < ns; j++)
                if (s[order[j]].gen < s[order[i]].gen) { uint32_t q = order[i]; order[i] = order[j]; order[j] = q; }
        for (uint32_t q = 0; q < ns; q++) {
            const tg_src* w = &s[order[q]];
            for (uint32_t y = 0; y < w->h; y++)
                memcpy(model + w->off + y * PB, pix[order[q]] + y * PB, w->w * 4u);
        }
        const uint32_t th = 8 + rnd(60), t_off = PB * (30 + rnd(120)) + 4u * rnd(2);
        tg_band b[64];
        const int nb = tg_plan(t_off, PB, TW, th, s, ns, b, 64);
        cases++;
        if (nb < 0) continue;
        gathered++;
        uint8_t got[PB * 70];
        uint32_t covered = 0;
        for (int i = 0; i < nb; i++) {
            CHECK(b[i].row0 == covered, "bands are contiguous and in row order");
            covered += b[i].rows;
            for (uint32_t r = 0; r < b[i].rows; r++) {
                const uint8_t* from = b[i].src < 0 ? guest + t_off + (b[i].row0 + r) * PB
                                                   : pix[b[i].src] + (b[i].sy + r) * PB + b[i].sx * 4u;
                memcpy(got + (b[i].row0 + r) * TW * 4u, from, TW * 4u);
            }
        }
        CHECK(covered == th, "bands cover every row");
        for (uint32_t r = 0; r < th; r++)
            if (memcmp(got + r * TW * 4u, model + t_off + r * PB, TW * 4u)) {
                fprintf(stderr, "FAIL: property case %d row %u differs from the memory model\n", it, r);
                fails++;
                break;
            }
    }
    printf("property: %d cases, %d gathered, all matched the memory model\n", cases, gathered);
    CHECK(gathered > 500, "enough gathered cases");
}

int main(void)
{
    test_a4o_two_surfaces();
    test_a4o_depth();
    test_newest_writer();
    test_uncovered_rows();
    test_single_surface_unchanged();
    test_pitch_mismatch();
    test_key();
    if (!fails) test_property();
    if (fails) { fprintf(stderr, "%d failure(s)\n", fails); return 1; }
    printf("test_tex_gather: all passed\n");
    return 0;
}
