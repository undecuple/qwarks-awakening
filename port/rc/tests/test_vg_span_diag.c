/* Host test of R&C patch 7146 (libs/video/rsx_vg_span_diag.h): the tracked-write ring (claims, per-thread extension,
 * the scan since a head with its lapped flag), the byte compare and the mismatch verdict, then a simulated upload /
 * write / reuse sequence analysed the way live draw's ld_vgsd_mismatch does, and a 4-thread record stress. */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rsx_vg_span_diag.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* fake guest memory: location 0 at mem, location 1 at mem + 1 MB (identity offsets) */
#define MEM_BYTES (2u << 20)
static uint8_t* mem;
static const uint8_t* host(void* u, uint32_t loc, uint32_t off)
{
    (void)u;
    if (loc > 1u || off >= (1u << 20)) return NULL;
    return mem + (loc << 20) + off;
}
static rsx_vgsd_ring R;

static void reset(void) { memset(&R, 0, sizeof R); }

static void test_record_extend(void)
{
    reset();
    uint32_t t = 0;
    for (uint32_t i = 0; i < 64; i++) rsx_vgsd_record(&R, &t, 1, 0x1000 + 4 * i, 4, 8, -1, 1, 10 + i);   /* PPU stores */
    CHECK(R.head == 1, "64 adjacent stores of one thread make one record (head %u)", R.head);
    CHECK(R.r[0].size == 256 && R.r[0].n == 64 && R.r[0].draw0 == 10 && R.r[0].draw1 == 73,
          "extended record size %u n %u draws %u..%u", R.r[0].size, R.r[0].n, R.r[0].draw0, R.r[0].draw1);
    rsx_vgsd_record(&R, &t, 1, 0x1100 + RSX_VGSD_GAP + 1, 4, 8, -1, 1, 80);   /* past the gap */
    CHECK(R.head == 2, "a store past the gap takes a new record (head %u)", R.head);
    rsx_vgsd_record(&R, &t, 1, 0x1100 + RSX_VGSD_GAP + 5, 4, 1, -1, 1, 80);   /* other kind */
    CHECK(R.head == 3, "another kind takes a new record (head %u)", R.head);
    rsx_vgsd_record(&R, &t, 0, 0x1100 + RSX_VGSD_GAP + 9, 4, 1, -1, 1, 80);   /* other location */
    CHECK(R.head == 4, "another location takes a new record (head %u)", R.head);
    rsx_vgsd_record(&R, &t, 0, 0x0F00, 4, 1, -1, 1, 80);   /* below the record */
    CHECK(R.head == 5, "a store below the record takes a new record (head %u)", R.head);
    uint32_t t2 = 0;
    rsx_vgsd_record(&R, &t2, 0, 0x0F04, 4, 1, -1, 2, 80);   /* another thread, adjacent */
    CHECK(R.head == 6, "another thread never extends a foreign record (head %u)", R.head);
    rsx_vgsd_record(&R, &t, 0, 0x0F00, 0, 1, -1, 1, 80);
    CHECK(R.head == 6, "a zero-size write records nothing");
    /* a record overtaken by half a ring is not extended */
    uint32_t t3 = 0;
    rsx_vgsd_record(&R, &t3, 1, 0x8000, 16, 1, 3, 3, 90);
    const uint32_t c3 = t3;
    for (uint32_t i = 0; i < RSX_VGSD_RING / 2; i++) { uint32_t tx = 0; rsx_vgsd_record(&R, &tx, 0, 0x40000 + 64 * i, 16, 1, 0, 4, 90); }
    rsx_vgsd_record(&R, &t3, 1, 0x8010, 16, 1, 3, 3, 91);
    CHECK(t3 != c3, "an old record (half a ring back) is not extended");
}

static void test_scan(void)
{
    reset();
    uint32_t ta = 0, tb = 0, tc = 0;
    rsx_vgsd_record(&R, &ta, 1, 0x2000, 16, 8, -1, 1, 5);      /* claim 0: before the upload, extended after */
    rsx_vgsd_record(&R, &tb, 1, 0x3000, 64, 1, 2, 2, 5);       /* claim 1: before, never touched again */
    const uint32_t since = rsx_vgsd_head(&R);                   /* the upload */
    rsx_vgsd_record(&R, &ta, 1, 0x2010, 16, 8, -1, 1, 7);      /* extends claim 0 after the upload */
    rsx_vgsd_record(&R, &tc, 1, 0x5000, 32, 1, 4, 3, 8);       /* claim 2: after, elsewhere */
    rsx_vgsd_record(&R, &tc, 0, 0x3000, 32, 1, 4, 3, 8);       /* claim 3: after, location 0 at the same offset */
    rsx_vgsd_rec out[4]; int lost = 1;
    uint32_t n = rsx_vgsd_scan(&R, since, mem + (1u << 20) + 0x2000, mem + (1u << 20) + 0x2020, host, NULL, out, 4, &lost);
    CHECK(n == 1 && out[0].kind == 8 && out[0].size == 32 && !lost, "extended record found since the upload (n %u lost %d)", n, lost);
    n = rsx_vgsd_scan(&R, since, mem + (1u << 20) + 0x3000, mem + (1u << 20) + 0x3040, host, NULL, out, 4, &lost);
    CHECK(n == 0, "a write before the upload, never extended, is not a suspect (n %u)", n);
    n = rsx_vgsd_scan(&R, 0, mem + (1u << 20) + 0x3000, mem + (1u << 20) + 0x3040, host, NULL, out, 4, &lost);
    CHECK(n == 1 && out[0].spu == 2, "scan from 0 finds it (n %u)", n);
    n = rsx_vgsd_scan(&R, since, mem + (1u << 20) + 0x5020, mem + (1u << 20) + 0x5040, host, NULL, out, 4, &lost);
    CHECK(n == 0, "a range just past a write does not overlap (n %u)", n);
    n = rsx_vgsd_scan(&R, since, mem + (1u << 20) + 0x501F, mem + (1u << 20) + 0x5040, host, NULL, out, 4, &lost);
    CHECK(n == 1, "the last byte of a write overlaps (n %u)", n);
    n = rsx_vgsd_scan(&R, since, mem + 0x3010, mem + 0x3011, host, NULL, out, 4, &lost);
    CHECK(n == 1 && out[0].loc == 0, "location 0 resolves apart from location 1 (n %u)", n);
    /* lap: more than a ring of claims after `since` */
    const uint32_t s2 = rsx_vgsd_head(&R);
    for (uint32_t i = 0; i < RSX_VGSD_RING + 3; i++) { uint32_t tx = 0; rsx_vgsd_record(&R, &tx, 0, 0x80000 + (i & 1023) * 64, 16, 1, 0, 9, 9); }
    n = rsx_vgsd_scan(&R, s2, mem + 0x3010, mem + 0x3011, host, NULL, out, 4, &lost);
    CHECK(lost == 1, "a lapped ring says so (lost %d)", lost);
    const uint32_t s3 = rsx_vgsd_head(&R);
    n = rsx_vgsd_scan(&R, s3, mem, mem + MEM_BYTES, host, NULL, out, 4, &lost);
    CHECK(lost == 0 && n == 0, "nothing since the head: no suspects, not lapped (n %u lost %d)", n, lost);
    /* more hits than out: the count is complete, out holds the newest */
    for (uint32_t i = 0; i < 6; i++) { uint32_t tx = 0; rsx_vgsd_record(&R, &tx, 0, 0x90000 + 4096 * i, 16, 1, 0, 10 + i, 20 + i); }
    n = rsx_vgsd_scan(&R, s3, mem + 0x90000, mem + 0x96000, host, NULL, out, 4, &lost);
    CHECK(n == 6 && out[0].draw0 == 25 && out[3].draw0 == 22, "6 hits counted, newest first (n %u first draw %u)", n, out[0].draw0);
}

static void test_diff_verdict(void)
{
    uint8_t a[64], b[64];
    for (int i = 0; i < 64; i++) a[i] = b[i] = (uint8_t)i;
    uint32_t f = 99, l = 99;
    CHECK(rsx_vgsd_diff(a, b, 64, &f, &l) == 0 && f == 99 && l == 99, "equal bytes");
    b[7] ^= 1; b[40] ^= 0x80; b[41] ^= 2;
    CHECK(rsx_vgsd_diff(a, b, 64, &f, &l) == 3 && f == 7 && l == 41, "3 bytes differ at 7..41 (f %u l %u)", f, l);
    CHECK(rsx_vgsd_verdict(0, 5, 1) == RSX_VGSD_V_RING, "guest unchanged: the ring changed");
    CHECK(rsx_vgsd_verdict(1, 1, 1) == RSX_VGSD_V_TRACKED, "a tracked write wins over a lap");
    CHECK(rsx_vgsd_verdict(1, 0, 0) == RSX_VGSD_V_UNKNOWN, "no write, complete ring: unknown writer");
    CHECK(rsx_vgsd_verdict(1, 0, 1) == RSX_VGSD_V_LOST, "no write, lapped ring");
}

/* upload a span (ring copy + snapshot + head), let writers act, reuse: verify and analyse like ld_vgsd_mismatch */
static int analyse(const uint8_t* guest, const uint8_t* ring, const uint8_t* snap, uint32_t bytes, uint32_t since,
                   uint32_t* kind)
{
    uint32_t f = 0, l = 0, gf = 0, gl = 0;
    if (!rsx_vgsd_diff(ring, guest, bytes, &f, &l)) return -1;   /* verify passes */
    const uint32_t gd = rsx_vgsd_diff(snap, guest, bytes, &gf, &gl);
    if (!gd) { gf = f; gl = l; }
    rsx_vgsd_rec out[4]; int lost = 0;
    const uint32_t nw = rsx_vgsd_scan(&R, since, guest + gf, guest + gl + 1, host, NULL, out, 4, &lost);
    *kind = nw ? out[0].kind : 0xFFu;
    return rsx_vgsd_verdict(gd != 0, nw, lost);
}
static void test_sequence(void)
{
    reset();
    uint8_t* g = mem + (1u << 20) + 0x10000;   /* a vertex array in location 1 at 0x10000 */
    for (uint32_t i = 0; i < 4096; i++) g[i] = (uint8_t)(i * 7);
    static uint8_t ring[4096], snap[4096];
    uint32_t since = rsx_vgsd_head(&R);
    memcpy(ring, g, 4096); memcpy(snap, g, 4096);
    uint32_t kind = 0;
    CHECK(analyse(g + 512, ring + 512, snap + 512, 1024, since, &kind) == -1, "no write: the reuse verifies");
    /* an SPU put of 256 bytes into the span (recorded before its copy, as spu_dma.h's hook) */
    uint32_t ts = 0;
    rsx_vgsd_record(&R, &ts, 1, 0x10000 + 768, 256, 1, 3, 7, 4);
    memset(g + 768, 0xAB, 256);
    int v = analyse(g + 512, ring + 512, snap + 512, 1024, since, &kind);
    CHECK(v == RSX_VGSD_V_TRACKED && kind == 1, "SPU put found (verdict %d kind %u)", v, kind);
    /* PPU byte stores elsewhere in the array, recorded as one extended record */
    since = rsx_vgsd_head(&R); memcpy(ring, g, 4096); memcpy(snap, g, 4096);
    uint32_t tp = 0;
    for (uint32_t i = 0; i < 128; i++) { g[2048 + i] ^= 0x5A; rsx_vgsd_record(&R, &tp, 1, 0x10000 + 2048 + i, 1, 8, -1, 8, 6); }
    v = analyse(g + 2000, ring + 2000, snap + 2000, 512, since, &kind);
    CHECK(v == RSX_VGSD_V_TRACKED && kind == 8 && R.head == since + 1, "PPU stores found as one record (verdict %d kind %u)", v, kind);
    /* an untracked write */
    since = rsx_vgsd_head(&R); memcpy(ring, g, 4096); memcpy(snap, g, 4096);
    g[100] ^= 1;
    v = analyse(g, ring, snap, 512, since, &kind);
    CHECK(v == RSX_VGSD_V_UNKNOWN, "untracked write: unknown writer (verdict %d)", v);
    /* a tracked write elsewhere in the same frame does not get the blame */
    since = rsx_vgsd_head(&R); memcpy(ring, g, 4096); memcpy(snap, g, 4096);
    uint32_t tx = 0;
    rsx_vgsd_record(&R, &tx, 1, 0x10000 + 3000, 16, 1, 1, 9, 9);
    memset(g + 3000, 1, 16);
    g[10] ^= 1;
    v = analyse(g, ring, snap, 512, since, &kind);
    CHECK(v == RSX_VGSD_V_UNKNOWN, "a write outside the changed bytes is no suspect (verdict %d)", v);
    /* the ring changed, the guest did not */
    since = rsx_vgsd_head(&R); memcpy(ring, g, 4096); memcpy(snap, g, 4096);
    ring[50] ^= 4;
    v = analyse(g, ring, snap, 512, since, &kind);
    CHECK(v == RSX_VGSD_V_RING, "ring changed (verdict %d)", v);
}

#define THREADS 4
#define PER 20000
static void* worker(void* p)
{
    const uint32_t id = (uint32_t)(uintptr_t)p;
    uint32_t t = 0;
    for (uint32_t i = 0; i < PER; i++) {
        /* runs of 8 adjacent stores, then a jump */
        const uint32_t off = 0x2000u * id + 0x400u * ((i / 8) & 7) + 4u * (i & 7);
        rsx_vgsd_record(&R, &t, id & 1, off, 4, id % 9, (int)id, id + 1, i);
    }
    return NULL;
}
static void* scanner(void* p)
{
    (void)p;
    rsx_vgsd_rec out[4]; int lost;
    for (int k = 0; k < 2000; k++) rsx_vgsd_scan(&R, rsx_vgsd_head(&R) - 100, mem, mem + MEM_BYTES, host, NULL, out, 4, &lost);
    return NULL;
}
static void test_threads(void)
{
    reset();
    pthread_t th[THREADS + 1];
    for (uintptr_t i = 0; i < THREADS; i++) pthread_create(&th[i], NULL, worker, (void*)i);
    pthread_create(&th[THREADS], NULL, scanner, NULL);
    for (int i = 0; i <= THREADS; i++) pthread_join(th[i], NULL);
    const uint32_t h = R.head;
    CHECK(h == THREADS * PER / 8, "each run of 8 stores is one record per thread (head %u, want %u)", h, THREADS * PER / 8);
    uint32_t bad = 0;
    for (uint32_t k = 1; k <= RSX_VGSD_RING; k++) {
        const rsx_vgsd_rec* e = &R.r[(h - k) & (RSX_VGSD_RING - 1u)];
        if (e->seq != h - k + 1 || e->n != 8 || e->size != 32 || e->tid < 1 || e->tid > THREADS) bad++;
    }
    CHECK(bad == 0, "%u of the last %u records torn or wrong", bad, RSX_VGSD_RING);
}

int main(void)
{
    mem = calloc(1, MEM_BYTES);
    if (!mem) return 2;
    test_record_extend();
    test_scan();
    test_diff_verdict();
    test_sequence();
    test_threads();
    printf("%s (%d failures)\n", fails ? "FAIL" : "PASS", fails);
    free(mem);
    return fails ? 1 : 0;
}
