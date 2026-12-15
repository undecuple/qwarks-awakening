/* Host test (no GPU): R&C patch 7147, the write generations that make 7145's span reuse exact against tracked guest
 * writes (rsx_vg_span_gen.h, rsx_vg_span_reuse.h: rsx_vgs_match / place / track / write_g / commit).
 * A simulated walker indexes fresh spans in a ring and reuses contained ranges; a simulated SPU put marks its pages
 * before its copy (ld_td_mark) and again after it (the 7147 done hook).
 *   part 1: hand-made cases. A small write after the index kills exactly the contained ranges whose 1 KB pages it
 *           touches (page edges both sides), not the other ranges of the same large span (entry vs contained range);
 *           writes before the entry's sequence do not kill; two locations are separate; a put whose bytes land right
 *           after the copy (RSX_VGS_AFTER_COPY) kills; an untracked span is not indexed; gen NULL = the 7145 rule
 *           and rsx_vgs_write_g's bytes = rsx_vgs_write's (mode 0 never reaches this code: live draw).
 *   part 2: random single-thread draws and writes (some landing right after a copy) over arrays in both locations;
 *           every decision is compared with a brute-force reference built from a log of all writes (first indexed
 *           span containing the range whose pages saw no write with w >= its E), and every reused range's ring bytes
 *           must equal the guest bytes.
 *   part 3: a writer thread (pre-mark, copy, done-mark, log) against the walker: a reused range whose ring bytes
 *           differ from the guest must be explained by a write still in flight or logged after the decision began,
 *           and no write logged before the decision with w >= E may touch a reused range's pages.
 *   bench:  ns per rsx_vgg_clean of typical contained ranges and per rsx_vgg_mark of a 256-byte put.
 * Exit 0 = PASS. Build: run_vg_span_gen_test.sh (also builds the mutants, which must fail). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <time.h>
#include "rsx_dispatch.h"
static void after_copy(void);
#define RSX_VGS_AFTER_COPY() after_copy()
#include "rsx_vtx_gpu.h"
#include "rsx_vg_span_reuse.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { if (fails < 30) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } fails++; } } while (0)
static unsigned rs = 7147u;
static unsigned rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }

#define LOC_BYTES (4u << 20)            /* simulated guest: 4 MB per location */
static u8* mem;                         /* loc 0 at mem, loc 1 at mem + LOC_BYTES */
static rsx_vgg G;
static u8* host(u32 loc, u32 off) { return mem + loc * LOC_BYTES + off; }
static int resolve(void* u, const u8* src, u32 bytes, u32* loc, u32* off)
{
    (void)u;
    if (src < mem || src + bytes > mem + 2u * LOC_BYTES) return -1;
    const u32 a = (u32)(src - mem);
    *loc = a / LOC_BYTES; *off = a % LOC_BYTES;
    if (*off + bytes > LOC_BYTES) return -1;   /* crosses the location: untrackable */
    return 0;
}

/* ---- write log (the reference) ---- */
typedef struct { u32 loc, off, size; u64 w; } wlog_t;
#define WLOG_MAX (1u << 20)
static wlog_t* wlog;
static volatile u32 wlog_n;
static void log_write(u32 loc, u32 off, u32 size, u64 w)
{
    const u32 i = __atomic_load_n(&wlog_n, __ATOMIC_RELAXED);
    if (i >= WLOG_MAX) return;
    wlog[i].loc = loc; wlog[i].off = off; wlog[i].size = size; wlog[i].w = w;
    __atomic_store_n(&wlog_n, i + 1u, __ATOMIC_RELEASE);   /* one writer at a time appends */
}
/* An SPU-style put: early mark (ld_td_mark, before the copy), copy, late mark (done hook), log. */
static void put(u32 loc, u32 off, u32 size)
{
    log_write(loc, off, size, rsx_vgg_mark(&G, loc, off, size));
    u8* p = host(loc, off);
    for (u32 i = 0; i < size; i++) p[i] = (u8)rnd();
    const u64 w = rsx_vgg_mark(&G, loc, off, size);
    log_write(loc, off, size, w);
}
/* A put that marks early now and lands right after the walker's next copy (RSX_VGS_AFTER_COPY). */
static struct { int armed; u32 loc, off, size; } late;
static void after_copy(void)
{
    if (!late.armed) return;
    late.armed = 0;
    u8* p = host(late.loc, late.off);
    for (u32 i = 0; i < late.size; i++) p[i] = (u8)rnd();
    const u64 w = rsx_vgg_mark(&G, late.loc, late.off, late.size);
    log_write(late.loc, late.off, late.size, w);
}
static void put_late(u32 loc, u32 off, u32 size)
{
    log_write(loc, off, size, rsx_vgg_mark(&G, loc, off, size));   /* the 2033 note, before the copy */
    late.armed = 1; late.loc = loc; late.off = off; late.size = size;
}

/* ---- the simulated walker ---- */
#define RING_BYTES (32u << 20)
static u8* ring;
static u32 cursor;
static rsx_vgs_index X;
static rsx_vgs_layout L;
static rsx_vg_draw D;
static u32 tab_off;
static unsigned long long n_draw, n_reused, n_killed, n_fresh;
static void mkdraw(const u8* const* src, const u32* bytes, u32 n)
{
    memset(&D, 0, sizeof D);
    u32 c = RSX_VG_TABLE_BYTES;
    for (u32 i = 0; i < n; i++) {
        c = ((c + 15u) & ~15u) + (u32)((uintptr_t)src[i] & 3u);
        D.span[i].src = src[i]; D.span[i].bytes = bytes[i]; D.span[i].dst = c;
        c += bytes[i];
    }
    D.n_span = n; D.block_bytes = (c + 15u) & ~15u;
}
/* decide (place), then track, write (E before the copy), commit. lapped = 1 when the ring lapped (index emptied). */
static int lapped;
static void walk(const rsx_vgg* gen)
{
    X.gen = gen;
    lapped = 0;
    rsx_vgs_place(&D, &X, NULL, &L);
    if ((u64)cursor + RSX_VG_TABLE_BYTES + L.fresh_bytes + 16u > RING_BYTES) {   /* lap: forget, copy everything */
        rsx_vgs_clear(&X); cursor = 0; lapped = 1;
        rsx_vgs_place(&D, NULL, NULL, &L);
    }
    tab_off = cursor;
    const u32 fresh_off = cursor + RSX_VG_TABLE_BYTES;
    rsx_vgs_track(&D, &L, resolve, NULL);
    rsx_vgs_write_g(&D, &L, ring, tab_off, fresh_off, gen);
    rsx_vgs_commit(&X, &D, &L, fresh_off);
    cursor = fresh_off + L.fresh_bytes;
    n_draw++; n_reused += L.n_reused; n_killed += L.n_killed;
    for (u32 i = 0; i < D.n_span; i++) n_fresh += L.fresh[i];
}
/* single-thread: every span's ring bytes (reused or fresh) equal the guest bytes */
static int skip_bytes_once;   /* the draw a late put landed after: its fresh copy holds the bytes before it */
static void check_bytes(const char* tag)
{
    if (skip_bytes_once) { skip_bytes_once = 0; return; }
    const u32 fresh_off = tab_off + RSX_VG_TABLE_BYTES;
    for (u32 i = 0; i < D.n_span; i++) {
        const u32 at = L.fresh[i] ? fresh_off + L.at[i] : L.at[i];
        CHECK(!memcmp(ring + at, D.span[i].src, D.span[i].bytes), "%s: span %u (%s) ring bytes differ from the guest", tag,
              i, L.fresh[i] ? "fresh" : "reused");
    }
}
static int draw1(u32 loc, u32 off, u32 bytes, const char* tag)   /* one span; returns 1 when reused */
{
    const u8* s = host(loc, off);
    mkdraw(&s, &bytes, 1);
    walk(&G);
    check_bytes(tag);
    return !L.fresh[0];
}

/* ---- part 1 ---- */
static void part1(void)
{
    const u32 A = 0x10000u, AB = 112u * 1024u;   /* a 112 KB array at loc 1 + 0x10000 (pages 0x40..0x7B) */
    rsx_vgs_clear(&X); cursor = 0;
    CHECK(!draw1(1, A, AB, "index A"), "first upload is fresh");
    CHECK(draw1(1, A + 0x2000, 0x1000, "contained, no write"), "contained range reused with no write");
    /* a 0x100-byte put into page 0x60 (0x18000..0x183FF) after the index */
    put(1, 0x18000, 0x100);
    CHECK(!draw1(1, 0x18000, 0x40, "overlaps the put"), "range overlapping the put is not reused");
    CHECK(L.n_killed == 1, "killed counted (%u)", L.n_killed);
    CHECK(!draw1(1, 0x17C00, 0x401, "last byte in the put's page"), "range ending in the put's page is killed");
    CHECK(draw1(1, 0x17000, 0x1000, "ends at the page edge below"), "range ending right below the put's page is reused");
    CHECK(L.n_killed == 0, "no kill counted for a reused range");
    CHECK(draw1(1, 0x18400, 0x800, "starts at the page edge above"), "range starting right above the put's page is reused");
    CHECK(!draw1(1, 0x183FF, 0x10, "first byte in the put's page"), "range starting in the put's page's last byte is killed");
    CHECK(draw1(1, A, 0x8000, "other end of the same array"), "a range of the same large span away from the put is reused");
    CHECK(draw1(1, A + AB - 0x100, 0x100, "last bytes of the array"), "the array's last bytes are reused");
    /* the killed ranges were copied fresh after the put: a new entry; an 0x40 range in it is reused now */
    CHECK(draw1(1, 0x18000, 0x40, "after the fresh copy"), "a range copied fresh after the put is reused (put before its E)");
    /* writes before the sequence do not kill: write, index, reuse */
    put(1, 0x40000, 0x200);
    CHECK(!draw1(1, 0x40000, 0x4000, "index B after its write"), "B fresh");
    CHECK(draw1(1, 0x40100, 0x100, "inside B"), "a write before B's E does not kill B's ranges");
    /* two locations: the same offset in location 0 is another page */
    CHECK(!draw1(0, 0x40000, 0x4000, "index C in loc 0"), "C fresh");
    put(1, 0x40000, 0x4000);
    CHECK(draw1(0, 0x40000, 0x1000, "loc 0 after a loc 1 write"), "a location-1 write does not kill a location-0 range");
    put(0, 0x43C00, 0x10);
    CHECK(draw1(0, 0x40000, 0x3C00, "loc 0 below its put"), "loc 0 range below the put's page reused");
    CHECK(!draw1(0, 0x43B00, 0x101, "loc 0 into its put"), "loc 0 range into the put's page killed");
    /* a put whose early mark comes before the copy and whose bytes land right after it */
    CHECK(!draw1(1, 0x80000, 0x8000, "index D"), "D fresh");
    put_late(1, 0x82000, 0x100);
    skip_bytes_once = 1;
    CHECK(!draw1(1, 0x82000, 0x4000, "index E (put lands after its copy)"), "E fresh");
    CHECK(!draw1(1, 0x82000, 0x100, "inside E after the late put"), "the late put kills E's (and D's) range: stale ring bytes otherwise");
    /* untracked: a span crossing the end of location 0 is not indexed */
    CHECK(!draw1(0, LOC_BYTES - 0x100, 0x200, "across locations"), "fresh");
    CHECK(!draw1(0, LOC_BYTES - 0x100, 0x80, "inside the untracked span"), "an untracked span is not indexed");
    CHECK(L.n_untracked == 0 && L.n_killed == 0, "the range itself is trackable, not killed");
    /* gen NULL: the 7145 rule (contained = reused, writes unseen) and write_g's bytes = write's */
    rsx_vgs_clear(&X); cursor = 0;
    {
        const u8* s = host(1, 0x100000); u32 b = 0x2000;
        mkdraw(&s, &b, 1); walk(NULL);
        put(1, 0x100800, 0x10);
        s = host(1, 0x100800); b = 0x100;
        mkdraw(&s, &b, 1); walk(NULL);
        CHECK(!L.fresh[0], "gen NULL keeps the 7145 rule (reuse without a write check)");
        static u8 r2[1u << 16];
        const u8* ss[3] = { host(0, 0x1003), host(1, 0x2001), host(1, 0x9000) }; u32 bb[3] = { 300, 77, 1024 };
        mkdraw(ss, bb, 3);
        rsx_vgs_layout l1, l2;
        rsx_vgs_place(&D, NULL, NULL, &l1); l2 = l1;
        memset(r2, 0xAB, sizeof r2);
        u8* r1 = (u8*)malloc(sizeof r2); memcpy(r1, r2, sizeof r2);
        rsx_vgs_write(&D, &l1, r1, 0, RSX_VG_TABLE_BYTES);
        rsx_vgs_write_g(&D, &l2, r2, 0, RSX_VG_TABLE_BYTES, NULL);
        CHECK(!memcmp(r1, r2, sizeof r2), "rsx_vgs_write_g(gen NULL) bytes = rsx_vgs_write");
        u8* r3 = (u8*)calloc(1, sizeof r2);
        memset(r3, 0xAB, sizeof r2);
        rsx_vg_write_block(&D, r3);
        CHECK(!memcmp(r1, r3, D.block_bytes), "inline table, nothing reused = rsx_vg_write_block");
        free(r1); free(r3);
    }
    printf("part 1: %s\n", fails ? "FAILED" : "ok");
}

/* ---- part 2: random, against the brute-force reference ---- */
static int ref_clean(u32 loc, u32 off, u32 bytes, u64 E)
{
    const u32 p0 = off >> RSX_VGG_PAGE_SHIFT, p1 = (off + bytes - 1u) >> RSX_VGG_PAGE_SHIFT;
    const u32 n = __atomic_load_n(&wlog_n, __ATOMIC_ACQUIRE);
    for (u32 k = 0; k < n; k++) {
        const wlog_t* w = &wlog[k];
        if (w->loc != loc || w->w < E) continue;
        const u32 q0 = w->off >> RSX_VGG_PAGE_SHIFT, q1 = (w->off + w->size - 1u) >> RSX_VGG_PAGE_SHIFT;
        if (q0 <= p1 && q1 >= p0) return 0;
    }
    return 1;
}
/* the way the reference picks: the first entry containing the range whose contained pages saw no write w >= E */
static int ref_way(const u8* src, u32 bytes, int* killed)
{
    const uintptr_t s = (uintptr_t)src;
    *killed = 0;
    for (u32 i = 0; i < X.n; i++) {
        const rsx_vgs_entry* en = &X.e[i];
        if (!(s >= en->src && s + bytes <= en->src + en->bytes)) continue;
        if (!ref_clean(en->loc, en->roff + (u32)(s - en->src), bytes, en->seq)) { *killed = 1; continue; }
        *killed = 0;
        return (int)i;
    }
    return -1;
}
static void part2(void)
{
    rsx_vgs_clear(&X); cursor = 0;
    static const u32 arr_off[6] = { 0x000000, 0x100000, 0x200000, 0x300000, 0x000000, 0x180000 };
    static const u32 arr_loc[6] = { 1, 1, 1, 1, 0, 0 };
    static const u32 arr_len[6] = { 112u << 10, 48u << 10, 256u << 10, 8u << 10, 200u << 10, 64u << 10 };
    unsigned long long decisions = 0, ref_killed = 0, mismatch = 0;
    for (int it = 0; it < 60000; it++) {
        const u32 r = rnd() % 100;
        if (r < 30) {   /* a small put (the RC2 shape: 0xF4..0x110 bytes) or a bigger one */
            const u32 a = rnd() % 6;
            const u32 sz = (rnd() % 4) ? 0xF4u + rnd() % 0x1D : 1u + rnd() % 0x3000u;
            const u32 o = arr_off[a] + rnd() % arr_len[a];
            if (o + sz <= LOC_BYTES) { if (rnd() % 8 == 0) { put_late(arr_loc[a], o, sz); skip_bytes_once = 1; } else put(arr_loc[a], o, sz); }
            continue;
        }
        /* a draw of 1-3 spans, often inside an earlier span */
        const u8* ss[3]; u32 bb[3]; u32 n = 1 + rnd() % 3;
        for (u32 i = 0; i < n; i++) {
            const u32 a = rnd() % 6;
            const u32 len = (rnd() % 3 == 0) ? arr_len[a] : 1u + rnd() % (arr_len[a] / 4u);
            const u32 o = arr_off[a] + (len >= arr_len[a] ? 0u : rnd() % (arr_len[a] - len));
            ss[i] = host(arr_loc[a], o); bb[i] = len;
        }
        mkdraw(ss, bb, n);
        int rk[3], rw[3]; u32 rat[3];
        for (u32 i = 0; i < n; i++) {
            rw[i] = ref_way(ss[i], bb[i], &rk[i]);
            rat[i] = rw[i] < 0 ? 0u : X.e[rw[i]].off + (u32)((uintptr_t)ss[i] - X.e[rw[i]].src);
        }
        walk(&G);
        for (u32 i = 0; i < n && !lapped; i++) {
            decisions++;
            ref_killed += (u32)(rw[i] < 0 && rk[i]);
            const int got = L.fresh[i] ? -1 : 0;
            if ((rw[i] < 0) != (got < 0)) mismatch++;
            CHECK((rw[i] < 0) == (got < 0), "it %d span %u: reference %s, got %s", it, i, rw[i] < 0 ? "fresh" : "reuse",
                  got < 0 ? "fresh" : "reuse");
            if (rw[i] >= 0 && !L.fresh[i])
                CHECK(L.at[i] == rat[i], "it %d span %u: way differs from the reference", it, i);
        }
        check_bytes("part 2");
        if (fails) break;
    }
    printf("part 2: %llu decisions, %llu reused, %llu killed by a write (reference %llu), mismatches %llu, writes %u\n",
           decisions, n_reused, n_killed, ref_killed, mismatch, wlog_n);
}

/* ---- part 3: a writer thread ---- */
static volatile int stop;
static volatile u64 inflight;   /* (loc << 63) | (off << 32) | size of the put in flight, 0 = none */
static void* writer(void* arg)
{
    (void)arg;
    unsigned s = 12345u;
    while (!__atomic_load_n(&stop, __ATOMIC_ACQUIRE)) {
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        const u32 loc = s & 1u, off = (s >> 1) % (512u << 10), size = 0xF4u + (s >> 20) % 0x1D;
        __atomic_store_n(&inflight, ((u64)loc << 63) | ((u64)off << 32) | size, __ATOMIC_SEQ_CST);
        rsx_vgg_mark(&G, loc, off, size);
        u8* p = host(loc, off);
        for (u32 i = 0; i < size; i++) __atomic_store_n(&p[i], (u8)(p[i] + 1u + (s & 7u)), __ATOMIC_RELAXED);
        const u64 w = rsx_vgg_mark(&G, loc, off, size);
        log_write(loc, off, size, w);
        __atomic_store_n(&inflight, 0, __ATOMIC_SEQ_CST);
        for (volatile u32 k = (s >> 8) % 3000u; k; k--) {}   /* a few hundred ns to a few us between puts */
    }
    return NULL;
}
static int overlaps(u32 la, u32 oa, u32 na, u32 lb, u32 ob, u32 nb) { return la == lb && oa < ob + nb && ob < oa + na; }
static void part3(void)
{
    rsx_vgs_clear(&X); cursor = 0;
    __atomic_store_n(&wlog_n, 0, __ATOMIC_RELEASE);
    pthread_t th; pthread_create(&th, NULL, writer, NULL);
    unsigned long long decisions = 0, reused = 0, explained = 0, killed = 0;
    const time_t t0 = time(NULL);
    for (int it = 0; it < 400000 && time(NULL) - t0 < 20; it++) {
        const u32 loc = rnd() & 1u;
        const u32 len = (rnd() % 4 == 0) ? (64u << 10) : 16u + rnd() % 0x2000u;
        const u32 off = rnd() % ((512u << 10) - len);
        const u8* s = host(loc, off);
        mkdraw(&s, &len, 1);
        const u32 H = __atomic_load_n(&wlog_n, __ATOMIC_ACQUIRE);   /* writes logged before the decision */
        walk(&G);
        decisions++; killed += L.n_killed;
        if (L.fresh[0]) continue;
        reused++;
        /* (1) no write logged before the decision with w >= E touched the reused range's pages */
        /* the entry the decision used: the one whose ring offset matches */
        const rsx_vgs_entry* en = NULL;
        for (u32 k = 0; k < X.n; k++)
            if ((uintptr_t)s >= X.e[k].src && (uintptr_t)s + len <= X.e[k].src + X.e[k].bytes &&
                X.e[k].off + (u32)((uintptr_t)s - X.e[k].src) == L.at[0]) { en = &X.e[k]; break; }
        CHECK(en != NULL, "part 3: reused range without its entry");
        if (!en) break;
        const u32 roff = en->roff + (u32)((uintptr_t)s - en->src);
        const u32 p0 = roff >> RSX_VGG_PAGE_SHIFT, p1 = (roff + len - 1u) >> RSX_VGG_PAGE_SHIFT;
        u32 lo = 0, hi = H;   /* the writer's w only grows along the log: the first record with w >= E */
        while (lo < hi) { const u32 m = (lo + hi) / 2u; if (wlog[m].w < en->seq) lo = m + 1u; else hi = m; }
        for (u32 k = lo; k < H; k++) {
            const wlog_t* w = &wlog[k];
            if (w->loc != en->loc || w->w < en->seq) continue;
            const u32 q0 = w->off >> RSX_VGG_PAGE_SHIFT, q1 = (w->off + w->size - 1u) >> RSX_VGG_PAGE_SHIFT;
            CHECK(!(q0 <= p1 && q1 >= p0), "part 3 it %d: write #%u (w %llu >= E %llu) logged before the decision touches"
                  " a reused range", it, k, (unsigned long long)w->w, (unsigned long long)en->seq);
        }
        /* (2) ring bytes = guest bytes, unless a write in flight or logged since the decision explains it */
        if (memcmp(ring + L.at[0], s, len)) {
            const u64 inf = __atomic_load_n(&inflight, __ATOMIC_SEQ_CST);
            const u32 H2 = __atomic_load_n(&wlog_n, __ATOMIC_ACQUIRE);
            int ok = inf && overlaps((u32)(inf >> 63), (u32)(inf >> 32) & 0x7FFFFFFFu, (u32)inf, loc, off, len);
            for (u32 k = H; k < H2 && !ok; k++) ok = overlaps(wlog[k].loc, wlog[k].off, wlog[k].size, loc, off, len);
            CHECK(ok, "part 3 it %d: reused range differs from the guest with no write since the decision", it);
            explained++;
        }
        if (fails) break;
        if (__atomic_load_n(&wlog_n, __ATOMIC_RELAXED) > WLOG_MAX - 4096u) break;
    }
    __atomic_store_n(&stop, 1, __ATOMIC_RELEASE);
    pthread_join(th, NULL);
    printf("part 3: %llu decisions, %llu reused, %llu killed by a write, %llu reused ranges changed after the decision"
           " (explained), %u concurrent writes\n", decisions, reused, killed, explained, wlog_n);
}

static double now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e9 + t.tv_nsec; }
static void bench(void)
{
    volatile int sink = 0;
    const u32 sizes[3] = { 0x400u, 20u << 10, 112u << 10 };
    for (int k = 0; k < 3; k++) {
        const int N = 200000;
        double t = now_ns();
        for (int i = 0; i < N; i++) sink += rsx_vgg_clean(&G, 1, ((u32)i * 4096u) % (2u << 20), sizes[k], ~0ull);
        t = (now_ns() - t) / N;
        printf("bench: rsx_vgg_clean of %u bytes (%u pages): %.1f ns\n", sizes[k], (sizes[k] + 1023u) >> 10, t);
    }
    {
        const int N = 1000000;
        double t = now_ns();
        for (int i = 0; i < N; i++) rsx_vgg_mark(&G, 1, ((u32)i * 0x10Cu) % (2u << 20), 0x100u);
        t = (now_ns() - t) / N;
        printf("bench: rsx_vgg_mark of a 256-byte put (1-2 pages, one thread): %.1f ns\n", t);
    }
    (void)sink;
}

int main(void)
{
    mem = (u8*)calloc(2u, LOC_BYTES);
    ring = (u8*)calloc(1, RING_BYTES);
    wlog = (wlog_t*)calloc(WLOG_MAX, sizeof *wlog);
    if (!mem || !ring || !wlog) { printf("FAIL: alloc\n"); return 1; }
    for (u32 i = 0; i < 2u * LOC_BYTES; i++) mem[i] = (u8)rnd();
    part1();
    if (!fails) part2();
    if (!fails) part3();
    if (!fails) bench();
    printf("%s (%d failures)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
