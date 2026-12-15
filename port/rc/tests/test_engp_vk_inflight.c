/* Host test for R&C patches 8090-8093 (rsx_vk_inflight.h): Vulkan frames and presents in flight.
 * The header's slot protocol is driven against a simulated in-order queue with fences, through random sequences of
 * the backend's operations (draws, flushes, ring-full rotations, destroys, submit-and-waits, idles, polls, presents,
 * failed submissions, GPU progress). The rules checked on every step:
 *  - a slot's rings and pools are reused (recorded into from empty) only after every batch of its previous frame
 *    completed and was retired;
 *  - a slot is retired after its last fence, once per frame, in submission order, never with commands still
 *    recorded into it (its ZPASS fold, frees and pool resets happen there; every submitted batch is folded once);
 *  - a destroyed object is freed only after every batch that may use it completed (deferred while one may);
 *  - present N waits for present N-1 before its objects are recorded again, never for itself;
 *  - with two slots a frame is recorded while the previous one is in flight and presents overlap on a slow GPU;
 *    with one slot never.
 * CPU only, no Vulkan. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rsx_vk_inflight.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { if (fails < 20) { fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); } fails++; } } while (0)

/* ---- the simulated queue ---- */
static u64 q_done;            /* submissions 1..q_done have completed (in order) */
static u64 q_n;               /* submissions made */
static u64 slot_sub[RSX_VKIF_SLOTS_MAX];      /* queue number of the slot's last submission, 0 none */
static u64 slot_batches[RSX_VKIF_SLOTS_MAX];  /* batches submitted from the slot since it was last retired */
static u64 slot_ring[RSX_VKIF_SLOTS_MAX];     /* ring space used since the slot was last recorded into from empty */
static int slot_stale[RSX_VKIF_SLOTS_MAX];    /* retired and not yet recorded into from empty */
#define RING 40u                              /* ring units (= ZPASS queries) a slot holds; a draw takes one */
/* ZPASS segments: each draw opens a counter (serial) with one segment. A segment is folded when its slot retires;
 * the counter ring must hold every serial opened while one is unfolded (RSX_VKIF_LIVE_SEGMENTS_MAX). */
#define SEGMAX 4096
static u64 seg_serial;                        /* serials handed out */
static u64 seg_open[SEGMAX]; static u32 nseg_open;              /* in the batch being recorded */
static u64 seg_sent[RSX_VKIF_SLOTS_MAX][SEGMAX]; static u32 nseg_sent[RSX_VKIF_SLOTS_MAX];
static u64 seg_dist_max;                      /* most serials opened while one segment was unfolded */
static u64 seg_dist_worst;
static int fail_seen;                         /* a submission failed since the last reset */
static void submit_and_wait(void);
static u64 last_retired_q;    /* retires come in queue order */
static u64 batches_submitted, batches_folded;
static int fail_next_submit;
static u64 present_q;         /* queue number of the present in flight, 0 none */

static u64 queue_submit(void) { return ++q_n; }
static void gpu_until(u64 q) { if (q > q_done) q_done = q; }
static unsigned rng = 12345u;
static unsigned rnd(unsigned n) { rng = rng * 1103515245u + 12345u; return (rng >> 8) % n; }

/* ---- objects and their deferred frees ---- */
#define NOBJ 64
static u64 obj_need[NOBJ];    /* queue number of the object's last submitted use, 0 none */
static int obj_pend[NOBJ];    /* used by the batch being recorded */
static int obj_live[NOBJ];
#define JMAX 8192
static struct { u32 obj; u64 need; int pend; } junk[RSX_VKIF_SLOTS_MAX][JMAX];
static u32 njunk[RSX_VKIF_SLOTS_MAX];
static u64 deferred;

static void free_obj(u32 o, u64 need, const char* how)
{
    CHECK(need <= q_done, "%s freed object %u still used by submission %llu (done %llu)", how, o,
          (unsigned long long)need, (unsigned long long)q_done);
}
static void free_junk(u32 slot, const char* how)
{
    for (u32 i = 0; i < njunk[slot]; i++) {
        CHECK(!junk[slot][i].pend, "%s freed object %u of a batch not yet submitted", how, junk[slot][i].obj);
        free_obj(junk[slot][i].obj, junk[slot][i].need, how);
    }
    njunk[slot] = 0;
}

/* ---- rsx_vkif_ops ---- */
static rsx_vkif st;
static u32 pending;           /* commands recorded into the slot being recorded */

static int op_submit(void* u, u32 s)
{
    (void)u;
    CHECK(s == st.cur, "submitted slot %u while recording %u", s, st.cur);
    CHECK(!slot_stale[s], "submitted from slot %u, retired and never recorded into from empty", s);
    if (fail_next_submit) {          /* the backend idles the device and drops the batch */
        fail_next_submit = 0; gpu_until(q_n); fail_seen = 1;
        for (u32 o = 0; o < NOBJ; o++) obj_pend[o] = 0;
        for (u32 i = 0; i < njunk[s]; i++) junk[s][i].pend = 0;
        nseg_open = 0;                         /* the batch's segments are dropped with it */
        if (!slot_batches[s]) slot_ring[s] = 0;   /* nothing of the slot in flight: it starts again from empty */
        return -1;
    }
    for (u32 i = 0; i < nseg_open && nseg_sent[s] < SEGMAX; i++) seg_sent[s][nseg_sent[s]++] = seg_open[i];
    nseg_open = 0;
    slot_sub[s] = queue_submit();
    slot_batches[s]++;
    batches_submitted++;
    for (u32 o = 0; o < NOBJ; o++) if (obj_pend[o]) { obj_pend[o] = 0; obj_need[o] = slot_sub[s]; }
    for (u32 i = 0; i < njunk[s]; i++) if (junk[s][i].pend) { junk[s][i].pend = 0; junk[s][i].need = slot_sub[s]; }
    return 0;
}
static int op_done(void* u, u32 s) { (void)u; return slot_sub[s] <= q_done; }
static void op_wait(void* u, u32 s) { (void)u; gpu_until(slot_sub[s]); }
static void op_retired(void* u, u32 s)
{
    (void)u;
    CHECK(slot_sub[s] && slot_sub[s] <= q_done, "slot %u retired before its last fence", s);
    CHECK(slot_batches[s] > 0, "slot %u retired twice (or with nothing submitted)", s);
    CHECK(!(s == st.cur && pending), "slot %u retired with commands still recorded into it", s);
    CHECK(slot_sub[s] > last_retired_q, "slot %u retired out of order (%llu after %llu)", s,
          (unsigned long long)slot_sub[s], (unsigned long long)last_retired_q);
    last_retired_q = slot_sub[s];
    batches_folded += slot_batches[s];
    slot_batches[s] = 0;
    for (u32 i = 0; i < nseg_sent[s]; i++)
        if (seg_serial - seg_sent[s][i] > seg_dist_max) seg_dist_max = seg_serial - seg_sent[s][i];
    nseg_sent[s] = 0;
    slot_stale[s] = 1;   /* its pools are emptied: recorded into from empty before it is used again */
    free_junk(s, "retire");
}
static void op_record_into(void* u, u32 s)
{
    (void)u;
    CHECK(slot_batches[s] == 0 && slot_sub[s] <= q_done,
          "slot %u recorded into from empty before its previous frame retired", s);
    CHECK(!(s == st.cur && pending), "slot %u emptied with commands recorded into it", s);
    slot_ring[s] = 0;
    slot_stale[s] = 0;
}
static void op_free_idle(void* u, u32 s)
{
    (void)u;
    CHECK(pending == 0, "free_idle with commands recorded");
    free_junk(s, "idle");
}
static const rsx_vkif_ops ops = { NULL, op_submit, op_done, op_wait, op_retired, op_record_into, op_free_idle };

/* ---- the backend's operations ---- */
static void flush_r(int rotate)
{
    if (!pending) return;
    pending = 0;
    rsx_vkif_flush(&st, &ops, rotate);
}
static void flush(void) { flush_r(0); }
static void draw(void)
{
    CHECK(!slot_stale[st.cur], "recording into slot %u, retired and never recorded into from empty", st.cur);
    for (u32 k = 0; k < 3; k++) {
        const u32 o = rnd(NOBJ);
        obj_live[o] = 1;
        obj_pend[o] = 1;   /* needed by this batch once it is submitted */
    }
    /* the rings and the query range: full -> the frame ends before the draw records (vk_eng_end_frame_full) */
    if (slot_ring[st.cur] >= RING && (pending || (st.nslots >= 2u && st.inflight[st.cur]))) {
        if (pending) flush_r(1);
        else rsx_vkif_end_frame(&st, &ops);
    }
    if (slot_ring[st.cur] >= RING) {
        /* the frame could not end (its submission failed): the draw goes on a buffer of its own, waited for */
        CHECK(fail_seen, "slot %u's rings full and the frame not ended", st.cur);
        submit_and_wait();
        return;
    }
    slot_ring[st.cur]++;
    if (nseg_open < SEGMAX) seg_open[nseg_open++] = ++seg_serial;
    if (++pending >= 8) flush();
}
static void destroy_obj(u32 o)
{
    if (!obj_live[o]) return;
    obj_live[o] = 0;
    const u64 need = obj_need[o];
    /* a destroy while frames are in flight never waits for them: it is queued */
    if (st.nslots >= 2 && rsx_vkif_busy(&st))
        CHECK(rsx_vkif_may_defer(&st, pending), "destroy with frames in flight not deferred");
    if (rsx_vkif_may_defer(&st, pending)) {
        const u32 s = st.cur;
        if (njunk[s] < JMAX) { junk[s][njunk[s]].obj = o; junk[s][njunk[s]].need = need; junk[s][njunk[s]].pend = obj_pend[o]; njunk[s]++; }
        deferred++;
    } else {
        /* the backend's direct path: flush what is recorded and wait for everything */
        flush();
        rsx_vkif_idle(&st, &ops);
        CHECK(!obj_pend[o], "direct destroy of object %u used by a batch not submitted", o);
        free_obj(o, obj_need[o], "direct");
    }
    obj_need[o] = 0; obj_pend[o] = 0;
}
static void destroy(void) { destroy_obj(rnd(NOBJ)); }
static void submit_and_wait(void)
{
    flush();                         /* vk_begin flushes first */
    const u64 qq = queue_submit();   /* the one-shot buffer of the slot being recorded */
    gpu_until(qq);
    rsx_vkif_after_queue_wait(&st, &ops, pending);
    /* everything before the wait is retired there: its ZPASS counts are known at the readback */
    CHECK(rsx_vkif_busy(&st) == 0, "frames left in flight after a submit-and-wait");
}
static void idle(void) { flush(); rsx_vkif_idle(&st, &ops); }
static void present(int fif)
{
    /* vk_eng_present: the frame's last batch is submitted and the slot rotates */
    if (pending) flush_r(1);
    else rsx_vkif_end_frame(&st, &ops);
    const int prev_done = present_q && present_q <= q_done;
    if (rsx_vkif_present_begin(&st, prev_done)) {
        gpu_until(present_q);
        rsx_vkif_present_completed(&st);
        present_q = 0;
    }
    CHECK(present_q == 0, "present recorded while the previous one is in flight");
    present_q = queue_submit();
    if (rsx_vkif_present_submitted(&st, fif)) {
        gpu_until(present_q);
        rsx_vkif_present_completed(&st);
        present_q = 0;
    }
}

static void reset(u32 nslots, unsigned seed)
{
    memset(&st, 0, sizeof st);
    rsx_vkif_init(&st, nslots);
    q_done = q_n = 0;
    memset(slot_sub, 0, sizeof slot_sub); memset(slot_batches, 0, sizeof slot_batches);
    memset(slot_ring, 0, sizeof slot_ring); memset(slot_stale, 0, sizeof slot_stale);
    last_retired_q = 0; batches_submitted = batches_folded = 0; present_q = 0; pending = 0;
    memset(obj_need, 0, sizeof obj_need); memset(obj_live, 0, sizeof obj_live); memset(obj_pend, 0, sizeof obj_pend);
    memset(njunk, 0, sizeof njunk); deferred = 0; fail_next_submit = 0;
    fail_seen = 0; seg_serial = 0; nseg_open = 0; memset(nseg_sent, 0, sizeof nseg_sent); seg_dist_max = 0;
    rng = seed;
    op_record_into(NULL, 0);
}

/* One run: `steps` random operations; `gpu_pct` = chance per step that the GPU completes its oldest submission. */
static void run(u32 nslots, unsigned seed, u32 steps, unsigned gpu_pct, int fif)
{
    reset(nslots, seed);
    for (u32 i = 0; i < steps; i++) {
        const unsigned r = rnd(100);
        if (r < 55) draw();
        else if (r < 63) flush();
        else if (r < 75) destroy();
        else if (r < 77) submit_and_wait();
        else if (r < 78) idle();
        else if (r < 83) rsx_vkif_poll(&st, &ops, pending);
        else if (r < 88) present(fif);
        else if (r < 89) { fail_next_submit = 1; }
        if (rnd(100) < gpu_pct && q_done < q_n) q_done++;
    }
    idle();
    if (present_q) { gpu_until(present_q); present_q = 0; }
    CHECK(rsx_vkif_busy(&st) == 0, "frames still in flight after idle");
    CHECK(batches_folded == batches_submitted, "%llu batches submitted, %llu folded (seed %u, %u slots)",
          (unsigned long long)batches_submitted, (unsigned long long)batches_folded, seed, nslots);
    for (u32 s = 0; s < RSX_VKIF_SLOTS_MAX; s++) CHECK(njunk[s] == 0, "slot %u keeps deferred objects after idle", s);
    /* D3 of the 3B refuter: the counter ring bound */
    CHECK(seg_dist_max <= RING * nslots + RING, "%llu serials opened while a segment was unfolded (%u slots of %u)",
          (unsigned long long)seg_dist_max, nslots, RING);
    CHECK(seg_dist_max <= RSX_VKIF_LIVE_SEGMENTS_MAX(RING), "the header's bound is too small");
    if (seg_dist_max > seg_dist_worst) seg_dist_worst = seg_dist_max;
}

int main(void)
{
    /* the protocol holds whatever the GPU speed, with 1, 2 and 3 slots */
    for (u32 n = 1; n <= 3; n++)
        for (unsigned seed = 1; seed <= 40; seed++)
            run(n, seed * 7919u, 4000, seed % 4 == 0 ? 100 : seed % 4 == 1 ? 50 : seed % 4 == 2 ? 10 : 1, n > 1);

    /* one slot is the old model: every flush waits, nothing overlaps */
    run(1, 99u, 20000, 5, 0);
    CHECK(st.busy_max <= 1 && st.overlapped == 0, "one slot left %u slots in flight", st.busy_max);
    CHECK(st.present_overlap == 0, "one frame in flight overlapped presents");
    const u64 waits1 = st.slot_waits;

    /* two slots on a slow GPU: a frame is recorded while the previous one runs, presents overlap, fewer waits */
    run(2, 99u, 20000, 5, 1);
    CHECK(st.busy_max == 2 && st.overlapped > 0, "two slots never had two frames in flight (max %u)", st.busy_max);
    CHECK(st.present_overlap > 0, "present N never found present N-1 still running");
    CHECK(st.slot_waits < waits1, "two slots waited %llu times, one slot %llu", (unsigned long long)st.slot_waits,
          (unsigned long long)waits1);
    CHECK(deferred > 0, "no destroy was deferred");
    printf("vk_inflight: 2 slots: %llu batches in %llu frames, %llu submitted while the other frame ran, %llu slot"
           " waits (1 slot: %llu), %llu of %llu presents overlapped, %llu destroys deferred\n",
           (unsigned long long)st.submits, (unsigned long long)st.rotations, (unsigned long long)st.overlapped,
           (unsigned long long)st.slot_waits, (unsigned long long)waits1, (unsigned long long)st.present_overlap,
           (unsigned long long)st.presents, (unsigned long long)deferred);

    /* a poll never waits: it retires only what has completed, never the slot with commands recorded */
    reset(2, 5u);
    draw(); flush(); present(1); draw(); flush();
    const u64 before = q_done;
    rsx_vkif_poll(&st, &ops, pending);
    CHECK(q_done == before, "poll advanced the GPU");
    CHECK(rsx_vkif_busy(&st) == 2, "poll retired a frame that had not completed");
    gpu_until(q_n);
    draw();
    rsx_vkif_poll(&st, &ops, pending);
    CHECK(st.inflight[st.cur] && !st.inflight[(st.cur + 1u) % 2u] && st.polled == 1,
          "poll: the completed other frame retired, the one being recorded kept");

    /* retiring a slot retires every slot submitted before it first (fences signal in queue order) */
    reset(3, 6u);
    draw(); present(1); draw(); present(1);    /* slots 0 and 1 in flight, recording into 2 */
    const u32 newer = (st.cur + 2u) % 3u;      /* slot 1: the newer of the two */
    rsx_vkif_retire(&st, &ops, newer, 0, 0);
    CHECK(rsx_vkif_busy(&st) == 0, "retiring the newer frame left the older in flight");

    /* after a queue wait with commands still recorded, the slot being recorded keeps its deferred objects and
     * its rings; the other frame retires */
    reset(2, 7u);
    draw(); present(1); draw(); flush(); draw();   /* the other frame and one batch of this one in flight */
    for (u32 o = 0; o < NOBJ; o++) destroy_obj(o);
    gpu_until(q_n);
    rsx_vkif_after_queue_wait(&st, &ops, pending);
    CHECK(njunk[st.cur] > 0, "objects of the batch being recorded were freed at a queue wait");
    CHECK(!st.inflight[(st.cur + 1u) % 2u], "the other frame was not retired at a queue wait");

    printf("vk_inflight: at most %llu counters opened while a segment was in flight (header bound %u for %u queries a slot)\n",
           (unsigned long long)seg_dist_worst, RSX_VKIF_LIVE_SEGMENTS_MAX(RING), RING);
    if (fails) { fprintf(stderr, "vk_inflight: %d failures\n", fails); return 1; }
    printf("vk_inflight: ok\n");
    return 0;
}
