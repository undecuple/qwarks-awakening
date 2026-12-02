/* Host test for R&C patch 2176 (libs/video/rsx_cb_ring.h): the vertex-constant ring waits only for the list that last
 * read a block (LD_CB_RING_NODRAIN) and a draw with unchanged constants binds the last block again (LD_CB_REUSE).
 *
 * A model of rsx_live_draw.c's draw path drives the real helpers: the chunk gate before the draw (LD_SUBMIT_CHUNK),
 * rsx_vertex_constant_ring_plan's wrap, ld_cb_block_ready (the same three answers and the same fallback), the reuse
 * check / copy, the present's frame-slot switch (two slots, the other slot's fence waited). The GPU is LAZY: a
 * submitted list runs only when the walker waits for its fence, and it reads the ring AT THAT TIME. Every draw records
 * the constant value it was meant to see; a list that reads another value is a stale-constant draw. A wait for a fence
 * nobody will signal is a deadlock. Cases:
 *  1. 200 draws, new constants every draw, 8-block ring, chunk 3: no stale draw, the ring wrapped, waits happened,
 *     no drain fallback.
 *  2. chunk 0 (one open list goes round the ring): the open list is submitted first (CBR_SUBMIT_THEN_WAIT), no stale
 *     draw, no deadlock. Submit refused (an open query with LD_OQ_SPLIT=0): the old drain, counted, no stale draw.
 *  3. reuse: one block read by many lists across chunks, then the ring goes round onto it: no stale draw; copies <
 *     draws.
 *  4. reuse: a constant write (const_gen) between two draws with the same transform: the second draw copies.
 *     A transform change with the same constants: copies too.
 *  5. reuse across a present (frame slot switch): the new slot's draw copies into its own ring.
 *  6. random traces (constant writes, transform changes, presents, mid-frame ring rewinds, chunk sizes 0..5, ring 3..9
 *     blocks, NODRAIN on and off): no stale draw and no deadlock with reuse off and on.
 *  7. control: the drain model (LD_CB_RING_NODRAIN off) has no stale draw either and waits at every wrap.
 *  8. LD_CB_REUSE without LD_CB_RING_NODRAIN is off (review fix 2026-11-24): with no block fences a ring rewind keeps
 *     the reuse memo and later copies from block 0 overwrite the reused block under a list that has not run. 8a: the
 *     wrap drain (sim_init(0,1,4,0): 4 copies, a reuse after the wrap, 4 copies); 8b: a mid-frame rewind (the
 *     vertex-ring recycle: ld_flush, cb_used = 0); 8c: the same rewind with NODRAIN on: the reuse stays, its fence
 *     makes the later copy wait, no stale draw.
 * Mutants (run_cb_ring_test.sh builds each and requires a failure): CBR_MUTANT_NO_WAIT (cases 1/3/6 stale),
 * CBR_MUTANT_OPEN_AS_SUBMITTED (case 2 deadlock), CBR_MUTANT_REUSE_NO_FENCE (case 3 stale), CBR_MUTANT_REUSE_NO_GEN
 * (case 4 stale), CBR_MUTANT_REUSE_ANY_SLOT (case 5 stale), CBR_MUTANT_REUSE_UNGATED (this model's draw() reuses
 * without the block-fence gate that sink_end_impl has: cases 6/8 stale). */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "rsx_cb_ring.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

#define MAXB   16u
#define BB     256u          /* block bytes (CB_BLOCK_ALIGNED stand-in) */
#define MAXL   20000u
#define MAXD   64u

typedef struct { uint32_t slot, blk, want; } draw_t;
typedef struct { draw_t d[MAXD * 64]; uint32_t n; uint64_t fence; } list_t;

typedef struct {
    cbr_state s;
    int nodrain, reuse, refuse, chunk;
    uint32_t nb, used, cur, gen, xf[CBR_XF_WORDS], val;
    uint32_t ring[CBR_SLOTS][MAXB];
    list_t lists[64]; uint32_t nl, gpu_next;   /* submitted, not yet run (circular, 64 deep) */
    list_t open;
    uint64_t fence_value, completed, slot_fence[CBR_SLOTS];
    uint64_t stale, deadlock, draws, waits, drains, wraps;
} sim_t;

static sim_t S;   /* one big model; reset per case */

static void sim_init(int nodrain, int reuse, uint32_t nb, int chunk)
{
    cbr_state keep = S.s;
    memset(&S, 0, sizeof S);
    S.s.blk_fence[0] = keep.blk_fence[0]; S.s.blk_fence[1] = keep.blk_fence[1];
    S.nodrain = nodrain; S.reuse = reuse; S.nb = nb; S.chunk = chunk; S.val = 1;
    for (int i = 0; i < CBR_XF_WORDS; i++) S.xf[i] = 0x3F800000u;
    if (nodrain) { if (!cbr_init(&S.s, nb, BB)) { printf("FAIL alloc\n"); fails++; } }
    else { for (int i = 0; i < CBR_SLOTS; i++) { free(S.s.blk_fence[i]); S.s.blk_fence[i] = NULL; } }
}

static void gpu_run_one(void)
{
    list_t* l = &S.lists[S.gpu_next % 64u];
    for (uint32_t i = 0; i < l->n; i++)
        if (S.ring[l->d[i].slot][l->d[i].blk] != l->d[i].want) S.stale++;
    S.completed = l->fence;
    S.gpu_next++;
}
/* ld_wait_fence: the GPU runs lists until v completes; a fence nobody submitted is a deadlock. */
static int wait_fence(uint64_t v)
{
    while (S.completed < v) {
        if (S.gpu_next >= S.nl) { S.deadlock++; return 0; }
        gpu_run_one();
    }
    return 1;
}
/* Close the open list (possibly empty: Signal still runs) and queue it. */
static void push_list(void)
{
    if (S.nl - S.gpu_next >= 63u) gpu_run_one();   /* the model's queue depth */
    list_t* l = &S.lists[S.nl % 64u];
    *l = S.open; l->fence = ++S.fence_value;
    S.nl++; S.open.n = 0;
}
/* ld_submit_nowait: refused when idle or (S.refuse) under an open query. */
static int submit_nowait(void)
{
    if (!S.open.n || S.refuse) return 0;
    push_list();
    return 1;
}
/* ld_flush (not present): submit and wait for everything. */
static void flush_drain(void)
{
    push_list();
    while (S.gpu_next < S.nl) gpu_run_one();
    S.drains++;
}
/* ld_cb_block_ready, line for line in its decisions. */
static int block_ready(uint32_t off)
{
    uint64_t need = 0;
    const uint64_t open = S.fence_value + 1u;
    int st = cbr_block_need(&S.s, S.cur, off, open, S.s.done, &need);
    if (st == CBR_READY) return 1;
    S.s.done = S.completed;
    st = cbr_block_need(&S.s, S.cur, off, open, S.s.done, &need);
    if (st == CBR_READY) return 1;
    if (st == CBR_SUBMIT_THEN_WAIT) {
        submit_nowait();
        if (S.fence_value + 1u == open) { S.s.n_fallback++; flush_drain(); S.s.done = S.fence_value; return 1; }
        S.s.n_submit++;
    }
    S.s.n_wait++; S.waits++;
    if (!wait_fence(need)) return 0;
    if (need > S.s.done) S.s.done = need;
    return 1;
}

/* One draw (sink_end_impl order): chunk gate, ring plan + wrap, block ready, reuse or copy, record. */
static void draw(void)
{
    if (S.deadlock) return;
    if (S.chunk && S.open.n >= (uint32_t)S.chunk) submit_nowait();
    const uint32_t cap = S.nb * BB;
    if (S.used + BB > cap) {
        S.wraps++;
        if (S.s.blk_fence[0]) S.s.n_wrap++;
        else flush_drain();
        S.used = 0;
    }
    if (S.s.blk_fence[0] && !block_ready(S.used)) return;
    uint32_t off = S.used;
    int reused = 0;
#ifdef CBR_MUTANT_REUSE_UNGATED
    const int reuse_on = S.reuse;
#else
    const int reuse_on = S.reuse && S.s.blk_fence[0] != NULL;   /* sink_end_impl: reuse needs the block fences */
#endif
    if (reuse_on && cbr_reuse_check(&S.s, S.cur, S.gen, S.xf)) { off = cbr_reuse_take(&S.s, S.fence_value + 1u); reused = 1; }
    if (!reused) {
        S.ring[S.cur][off / BB] = S.val;   /* the 8 KB copy */
        if (reuse_on) cbr_reuse_note(&S.s, S.cur, off, S.gen, S.xf);
        cbr_note_use(&S.s, S.cur, off, S.fence_value + 1u);
        S.used += BB;
    }
    if (S.open.n < sizeof S.open.d / sizeof S.open.d[0]) {
        S.open.d[S.open.n].slot = S.cur; S.open.d[S.open.n].blk = off / BB; S.open.d[S.open.n].want = S.val;
        S.open.n++;
    }
    S.draws++;
}
/* A transform-constant write: new values, new generation. */
static void const_write(void) { S.val++; S.gen++; }
/* A viewport change: a new transform, so the block content (constants + xf) differs too. */
static void xf_change(void) { S.xf[0]++; S.val++; }
/* LD_FLUSH_PRESENT with two frames in flight: submit, remember the slot's fence, wait for the other slot's. */
static void present(void)
{
    if (S.deadlock) return;
    push_list();
    S.slot_fence[S.cur] = S.fence_value;
    const uint32_t nxt = S.cur ^ 1u;
    wait_fence(S.slot_fence[nxt]);
    S.cur = nxt; S.used = 0;
}
/* A ring rewind that is not a wrap and keeps the frame slot: the vertex-ring recycle in sink_end_impl
 * (ld_flush(LD_FLUSH_VERTEX_RING); g.cb_used = 0), ld_movie_reset_rings, the present with one frame in flight. */
static void rewind_ring(void)
{
    if (S.deadlock) return;
    flush_drain();
    S.used = 0;
}
static void finish(void) { flush_drain(); }

static uint32_t rng = 12345u;
static uint32_t rnd(uint32_t n) { rng = rng * 1103515245u + 12345u; return (rng >> 8) % n; }

int main(void)
{
    /* 1 */
    sim_init(1, 0, 8, 3);
    for (int i = 0; i < 200; i++) { const_write(); draw(); }
    finish();
    CHECK(!S.stale && !S.deadlock, "case 1: stale %llu deadlock %llu", (unsigned long long)S.stale, (unsigned long long)S.deadlock);
    CHECK(S.wraps >= 20 && S.waits > 0 && S.s.n_fallback == 0, "case 1: wraps %llu waits %llu fallback %llu",
          (unsigned long long)S.wraps, (unsigned long long)S.waits, (unsigned long long)S.s.n_fallback);
    CHECK(S.drains == 1, "case 1: no drain on a wrap (drains %llu, 1 = the final flush)", (unsigned long long)S.drains);

    /* 2: one open list round the ring */
    sim_init(1, 0, 8, 0);
    for (int i = 0; i < 40; i++) { const_write(); draw(); }
    finish();
    CHECK(!S.stale && !S.deadlock, "case 2: stale %llu deadlock %llu", (unsigned long long)S.stale, (unsigned long long)S.deadlock);
    CHECK(S.s.n_submit >= 4 && S.s.n_fallback == 0, "case 2: open-list submits %llu fallback %llu",
          (unsigned long long)S.s.n_submit, (unsigned long long)S.s.n_fallback);
    sim_init(1, 0, 8, 0); S.refuse = 1;
    for (int i = 0; i < 40; i++) { const_write(); draw(); }
    S.refuse = 0; finish();
    CHECK(!S.stale && !S.deadlock && S.s.n_fallback >= 4, "case 2b: refused submit -> drain: stale %llu deadlock %llu fallback %llu",
          (unsigned long long)S.stale, (unsigned long long)S.deadlock, (unsigned long long)S.s.n_fallback);

    /* 3: one block read by many lists, then the ring comes round onto it */
    sim_init(1, 1, 8, 3);
    const_write(); draw();                         /* block 0 filled */
    for (int i = 0; i < 20; i++) draw();           /* 20 reuses over 7 lists */
    for (int i = 0; i < 12; i++) { const_write(); draw(); }   /* blocks 1..7, then 0 again */
    finish();
    CHECK(!S.stale && !S.deadlock, "case 3: stale %llu deadlock %llu", (unsigned long long)S.stale, (unsigned long long)S.deadlock);
    CHECK(S.s.n_reuse == 20 && S.s.n_copy == 13, "case 3: reuse %llu copy %llu", (unsigned long long)S.s.n_reuse,
          (unsigned long long)S.s.n_copy);

    /* 4: constants written / transform changed between draws */
    sim_init(1, 1, 8, 3);
    const_write(); draw(); draw();                 /* copy, reuse */
    const_write(); draw();                         /* new constants: must copy */
    xf_change(); draw();                           /* new transform: must copy */
    draw();                                        /* reuse */
    finish();
    CHECK(!S.stale && !S.deadlock, "case 4: stale %llu", (unsigned long long)S.stale);
    CHECK(S.s.n_copy == 3 && S.s.n_reuse == 2, "case 4: copy %llu reuse %llu", (unsigned long long)S.s.n_copy,
          (unsigned long long)S.s.n_reuse);

    /* 5: a present between two draws with the same constants and transform */
    sim_init(1, 1, 8, 3);
    S.val = 100; draw(); present();                /* slot 0 block 0 = 100 */
    S.val = 200; S.gen++; draw(); present();       /* slot 1 block 0 = 200 */
    S.val = 300; S.gen++; draw(); draw();          /* slot 0: copy 300, reuse */
    present();
    draw();                                        /* slot 1, same gen/xf as slot 0's last copy: must copy */
    finish();
    CHECK(!S.stale && !S.deadlock, "case 5: stale %llu", (unsigned long long)S.stale);

    /* 6: random traces */
    for (int t = 0; t < 400; t++) {
        const int reuse = t & 1;
        const int nodrain = (t & 2) ? 0 : 1;
        sim_init(nodrain, reuse, 3u + rnd(7), (int)rnd(6));
        for (int i = 0; i < 300; i++) {
            const uint32_t r = rnd(100);
            if (r < 30) const_write();
            else if (r < 35) xf_change();
            else if (r < 38) present();
            else if (r < 40) rewind_ring();
            draw();
        }
        finish();
        if (S.stale || S.deadlock) { CHECK(0, "case 6: trace %d (nodrain %d reuse %d nb %u chunk %d): stale %llu deadlock %llu",
                                           t, nodrain, reuse, S.nb, S.chunk, (unsigned long long)S.stale,
                                           (unsigned long long)S.deadlock); break; }
    }

    /* 7: the drain model */
    sim_init(0, 0, 8, 3);
    for (int i = 0; i < 200; i++) { const_write(); draw(); }
    finish();
    CHECK(!S.stale && !S.deadlock && S.drains == S.wraps + 1, "case 7: drain model stale %llu drains %llu wraps %llu",
          (unsigned long long)S.stale, (unsigned long long)S.drains, (unsigned long long)S.wraps);

    /* 8a: LD_CB_REUSE alone, the wrap drain: copies fill blocks 0..3, the next draw (same constants) wraps and would
     * rebind block 3 in the open list; the next copies reach block 3 before any drain. */
    sim_init(0, 1, 4, 0);
    for (int i = 0; i < 4; i++) { const_write(); draw(); }
    draw();
    for (int i = 0; i < 4; i++) { const_write(); draw(); }
    finish();
    CHECK(!S.stale && !S.deadlock && S.s.n_reuse == 0, "case 8a: reuse without NODRAIN: stale %llu deadlock %llu reuse %llu",
          (unsigned long long)S.stale, (unsigned long long)S.deadlock, (unsigned long long)S.s.n_reuse);
    /* 8b: LD_CB_REUSE alone, a mid-frame rewind (vertex-ring recycle) instead of a wrap. */
    sim_init(0, 1, 8, 0);
    const_write(); draw(); const_write(); draw();  /* blocks 0, 1; the memo points at 1 */
    rewind_ring();
    draw();                                        /* same constants: would rebind block 1 */
    for (int i = 0; i < 3; i++) { const_write(); draw(); }   /* blocks 0, 1, 2 */
    finish();
    CHECK(!S.stale && !S.deadlock && S.s.n_reuse == 0, "case 8b: reuse without NODRAIN after a rewind: stale %llu deadlock %llu reuse %llu",
          (unsigned long long)S.stale, (unsigned long long)S.deadlock, (unsigned long long)S.s.n_reuse);
    /* 8c: the same rewind with NODRAIN on: the reuse happens and its fence protects the block. */
    sim_init(1, 1, 8, 0);
    const_write(); draw(); const_write(); draw();
    rewind_ring();
    draw();
    for (int i = 0; i < 3; i++) { const_write(); draw(); }
    finish();
    CHECK(!S.stale && !S.deadlock && S.s.n_reuse == 1, "case 8c: reuse with NODRAIN after a rewind: stale %llu deadlock %llu reuse %llu",
          (unsigned long long)S.stale, (unsigned long long)S.deadlock, (unsigned long long)S.s.n_reuse);

    printf("%s\n", fails ? "test_cb_ring: FAIL" : "test_cb_ring: PASS");
    return fails ? 1 : 0;
}
