/* Host test for R&C patch 8072 (rsx_zpass_report.h rsx_zr_report_value / rsx_zr_drain, KZ2 patch 8005 with R&C
 * patch 7017's rule): ZPASS report values the draw engine gives the walker and writes into guest memory, against a
 * fake counting backend (no GPU).
 *  - known at walk time: this query's own count; no counted draw since the clear: 0;
 *  - still on the GPU at walk time: the walker's "visible" (0xFFFF), never the offset's last count (7017 (1));
 *  - an offset reused by a newer GET_REPORT before the older count arrives: the older count is not written over it
 *    (7017 (2)), whether the newer one is pending, answered at walk time, a NEVER 0, or another report type;
 *  - the newest pending count does reach the guest; drain stops at the first count still on the GPU;
 *  - rb_base (KZ2 8005's rule, PS3RECOMP_ENG_REPORT_RB_BASE=1) reproduces the wrong 0s, so the test can tell. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "rsx_zpass_report.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)

static u64 own[256];
static u32 prev_of[256];
static int state[256];      /* 1 known, 0 pending */
static u32 next_counter;
static u32 guest[64];       /* report value word per offset / 16 */
static int writes;

static u32 fake_begin(u32 prev) { u32 c = ++next_counter; own[c] = 0; prev_of[c] = prev; state[c] = 1; return c; }
static int fake_result(void* user, u32 c, u64* samples)
{
    (void)user;
    u64 t = 0;
    for (; c; c = prev_of[c]) { if (state[c] < 0) return -1; if (state[c] == 0) return 0; t += own[c]; }
    *samples = t;
    return 1;
}
static void fake_write(void* user, u32 off, u32 v) { (void)user; guest[(off & 0x3FFu) / 16u] = v; writes++; }

/* One counted draw of `samples`, left pending on the GPU when `pending`. */
static u32 draw(rsx_zr_state* s, u64 samples, int pending)
{
    u32 p = 0;
    if (rsx_zr_needs_counter(s, &p)) rsx_zr_opened(s, fake_begin(p));
    own[s->open] += samples;
    if (pending) state[s->open] = 0;
    return s->open;
}

/* The walker: engine sees GET_REPORT, then the walker stores the value the engine gives. */
static u32 get_report(rsx_zr_state* s, u32 type, u32 off)
{
    rsx_zr_method(s, RSX_ZR_M_GET_REPORT, (type << 24) | off);
    const u32 v = type == 1u ? rsx_zr_report_value(s, off, 0xFFFFu, fake_result, NULL) : 0u;
    guest[off / 16u] = v;
    return v;
}

static void drain(rsx_zr_state* s) { rsx_zr_drain(s, fake_result, NULL, fake_write, NULL); }

/* ToD's case: object A (visible, 40 samples) then object B (hidden, 0) reuse offset 0x100 in consecutive frames;
 * A's count is still on the GPU when B's GET_REPORT is walked. Returns the value the guest reads for B at the end. */
static u32 reuse_case(int rb_base, u32* walk_a, u32* walk_b)
{
    rsx_zr_state* s = calloc(1, sizeof *s);
    rsx_zr_reset(s);
    s->rb_base = rb_base;
    rsx_zr_method(s, RSX_ZR_M_ZPASS_ENABLE, 1);
    /* frame 0: B hidden at 0x100, known at once (gives the slot a last count of 0) */
    rsx_zr_method(s, RSX_ZR_M_CLEAR_REPORT, 1);
    draw(s, 0, 0);
    get_report(s, 1, 0x100);
    /* frame 1: A visible at 0x100, pending */
    rsx_zr_method(s, RSX_ZR_M_CLEAR_REPORT, 1);
    const u32 ca = draw(s, 40, 1);
    *walk_a = get_report(s, 1, 0x100);
    /* frame 2: C visible at 0x100, pending too; then A's count arrives */
    rsx_zr_method(s, RSX_ZR_M_CLEAR_REPORT, 1);
    const u32 cc = draw(s, 25, 1);
    *walk_b = get_report(s, 1, 0x100);
    state[ca] = 1;
    drain(s);
    const u32 after_a = guest[0x10];
    state[cc] = 1;
    drain(s);
    free(s);
    return after_a;
}

int main(void)
{
    rsx_zr_state* s = calloc(1, sizeof *s);
    if (!s) return 2;
    rsx_zr_reset(s);
    rsx_zr_method(s, RSX_ZR_M_ZPASS_ENABLE, 1);

    /* Known at walk time. */
    rsx_zr_method(s, RSX_ZR_M_CLEAR_REPORT, 1);
    draw(s, 12, 0);
    CHECK(get_report(s, 1, 0x00) == 12, "known count at walk time");
    /* NEVER. */
    rsx_zr_method(s, RSX_ZR_M_CLEAR_REPORT, 1);
    CHECK(get_report(s, 1, 0x10) == 0, "no counted draw since the clear: 0");
    /* Pending: visible now, the count later. */
    rsx_zr_method(s, RSX_ZR_M_CLEAR_REPORT, 1);
    u32 c = draw(s, 33, 1);
    CHECK(get_report(s, 1, 0x20) == 0xFFFFu, "pending: walker's visible");
    drain(s);
    CHECK(guest[2] == 0xFFFFu && writes == 0, "drain waits for the GPU");
    state[c] = 1;
    drain(s);
    CHECK(guest[2] == 33 && writes == 1, "the count arrives (%u)", guest[2]);

    /* Pending with a known 0 last count at the offset: still visible, not the last 0 (7017 (1)). */
    rsx_zr_method(s, RSX_ZR_M_CLEAR_REPORT, 1);
    draw(s, 0, 0);
    CHECK(get_report(s, 1, 0x30) == 0, "a 0 count");
    rsx_zr_method(s, RSX_ZR_M_CLEAR_REPORT, 1);
    c = draw(s, 9, 1);
    CHECK(get_report(s, 1, 0x30) == 0xFFFFu, "pending after a 0 at the same offset: visible, not the old 0");

    /* Superseded by a newer GET_REPORT answered at walk time (known), NEVER, or another type. */
    rsx_zr_method(s, RSX_ZR_M_CLEAR_REPORT, 1);
    draw(s, 5, 0);
    CHECK(get_report(s, 1, 0x30) == 5, "newer known report");
    state[c] = 1;
    int w0 = writes;
    drain(s);
    CHECK(guest[3] == 5 && writes == w0, "older count not written over the newer known one (%u)", guest[3]);

    rsx_zr_method(s, RSX_ZR_M_CLEAR_REPORT, 1);
    c = draw(s, 7, 1);
    get_report(s, 1, 0x40);
    rsx_zr_method(s, RSX_ZR_M_CLEAR_REPORT, 1);
    CHECK(get_report(s, 1, 0x40) == 0, "newer NEVER report");
    state[c] = 1; w0 = writes; drain(s);
    CHECK(guest[4] == 0 && writes == w0, "older count not written over a newer NEVER 0");

    rsx_zr_method(s, RSX_ZR_M_CLEAR_REPORT, 1);
    c = draw(s, 8, 1);
    get_report(s, 1, 0x50);
    get_report(s, 2, 0x50);
    state[c] = 1; w0 = writes; drain(s);
    CHECK(writes == w0, "older ZPASS count not written over a newer report of another type");
    CHECK(s->n_superseded == 3, "superseded counted (%llu)", (unsigned long long)s->n_superseded);
    free(s);

    /* The ToD reuse case, fixed and base. */
    u32 wa = 0, wb = 0;
    const u32 fixed_mid = reuse_case(0, &wa, &wb);
    CHECK(wa == 0xFFFFu, "fixed: A's walk value is visible, not B's 0 (%u)", wa);
    CHECK(wb == 0xFFFFu, "fixed: C's walk value is visible (%u)", wb);
    CHECK(fixed_mid == 0xFFFFu, "fixed: A's late count does not land on C's report (%u)", fixed_mid);
    CHECK(guest[0x10] == 25, "fixed: C's own count lands (%u)", guest[0x10]);
    const u32 base_mid = reuse_case(1, &wa, &wb);
    CHECK(wa == 0, "base (KZ2 8005 rule) reproduces the wrong walk-time 0 (%u)", wa);
    CHECK(base_mid == 40, "base writes A's count over C's report (%u)", base_mid);

    if (fails) { fprintf(stderr, "test_engp_zpass_values: %d failed\n", fails); return 1; }
    printf("test_engp_zpass_values: all passed\n");
    return 0;
}
