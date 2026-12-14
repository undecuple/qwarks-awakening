/* Host test for R&C patch 8071 (rsx_zpass_report.h, carried from KZ2 patch 8004): the draw engine's ZPASS report
 * bookkeeping and the conditional-render decision per draw, against a fake counting backend (no GPU).
 *  - no counted draw since CLEAR_REPORT_VALUE: the report is 0, a conditional draw is skipped (RSX: 0 samples);
 *  - a counter whose total is known: 0 skips, non-0 draws; still on the GPU: handed to the GPU (RSX_ZR_GPU);
 *  - a running count cut by two GET_REPORTs: the second total includes the first (counter chain);
 *  - a backend that cannot count (zpass_begin 0) or a lost counter: the report is unknown, the draw runs ("visible");
 *  - R&C's rule: a counted draw the host dropped (rsx_zr_unseen) makes the count unknown until the next clear, never
 *    a short count, and closes the open counter. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "rsx_zpass_report.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)

/* Fake backend counters: total[c] = own[c] + total[prev[c]]; state 1 known, 0 pending, -1 lost. */
static u64 own[64];
static u32 prev_of[64];
static int state[64];
static u32 next_counter;

static u32 fake_begin(u32 prev) { u32 c = ++next_counter; own[c] = 0; prev_of[c] = prev; state[c] = 1; return c; }
static int fake_result(void* user, u32 c, u64* samples)
{
    (void)user;
    u64 t = 0;
    for (; c; c = prev_of[c]) { if (state[c] < 0) return -1; if (state[c] == 0) return 0; t += own[c]; }
    *samples = t;
    return 1;
}

/* One draw that reaches the host: open a counter if needed and add `samples` to the open one. */
static void draw(rsx_zr_state* s, u64 samples, int can_count)
{
    u32 p = 0;
    if (rsx_zr_needs_counter(s, &p)) rsx_zr_opened(s, can_count ? fake_begin(p) : 0);
    if (s->open) own[s->open] += samples;
}

static int cond(rsx_zr_state* s, u32 off, u32* ctr)
{
    return rsx_zr_condition(s, (2u << 24) | off, fake_result, NULL, ctr);
}

int main(void)
{
    rsx_zr_state* s = calloc(1, sizeof *s);
    if (!s) return 2;
    rsx_zr_reset(s);
    u32 ctr = 0;

    /* Not mode 2: unconditional. */
    CHECK(rsx_zr_condition(s, 0x01000000u, fake_result, NULL, &ctr) == RSX_ZR_DRAW, "mode 1 draws");
    /* Unknown offset (never reported): drawn. */
    CHECK(cond(s, 0x40, &ctr) == RSX_ZR_DRAW, "unknown offset draws");

    /* Clear, counting on, no draw, GET_REPORT: NEVER -> skip. */
    rsx_zr_method(s, RSX_ZR_M_CLEAR_REPORT, 1);
    rsx_zr_method(s, RSX_ZR_M_ZPASS_ENABLE, 1);
    rsx_zr_method(s, RSX_ZR_M_GET_REPORT, (1u << 24) | 0x10);
    CHECK(cond(s, 0x10, &ctr) == RSX_ZR_SKIP, "no counted draw since the clear skips");

    /* A proxy with 0 samples, then one with 50, each cut by a GET_REPORT. */
    rsx_zr_method(s, RSX_ZR_M_CLEAR_REPORT, 1);
    draw(s, 0, 1);
    rsx_zr_method(s, RSX_ZR_M_GET_REPORT, (1u << 24) | 0x20);
    CHECK(cond(s, 0x20, &ctr) == RSX_ZR_SKIP, "known 0 skips");
    draw(s, 50, 1);
    rsx_zr_method(s, RSX_ZR_M_GET_REPORT, (1u << 24) | 0x30);
    CHECK(cond(s, 0x30, &ctr) == RSX_ZR_DRAW, "known 50 (chained: 0 + 50) draws");
    u64 n = 0;
    CHECK(fake_result(NULL, s->slot[rsx_zr_slot_find(s, 0x30, 0)].counter, &n) == 1 && n == 50, "chain total %llu", (unsigned long long)n);

    /* Pending on the GPU: RSX_ZR_GPU with the counter. */
    rsx_zr_method(s, RSX_ZR_M_CLEAR_REPORT, 1);
    draw(s, 7, 1);
    const u32 pend_c = s->open;
    state[pend_c] = 0;
    rsx_zr_method(s, RSX_ZR_M_GET_REPORT, (1u << 24) | 0x50);
    CHECK(cond(s, 0x50, &ctr) == RSX_ZR_GPU && ctr == pend_c, "pending -> GPU decides (counter %u)", ctr);
    /* Lost: drawn. */
    state[pend_c] = -1;
    CHECK(cond(s, 0x50, &ctr) == RSX_ZR_DRAW, "lost counter draws");

    /* A backend that cannot count: unknown, drawn, never skipped. */
    rsx_zr_method(s, RSX_ZR_M_CLEAR_REPORT, 1);
    draw(s, 0, 0);
    rsx_zr_method(s, RSX_ZR_M_GET_REPORT, (1u << 24) | 0x60);
    CHECK(cond(s, 0x60, &ctr) == RSX_ZR_DRAW, "no-count backend: drawn");

    /* R&C rule: counted draw dropped by the host. Draw 0 samples, then a draw the host drops: the report must not be
     * a known 0 (the dropped draw may have passed), it is unknown -> drawn; and it stays unknown until a clear. */
    rsx_zr_method(s, RSX_ZR_M_CLEAR_REPORT, 1);
    draw(s, 0, 1);
    const u32 open_before = s->open;
    CHECK(rsx_zr_unseen(s) == open_before && s->open == 0, "unseen closes the open counter");
    rsx_zr_method(s, RSX_ZR_M_GET_REPORT, (1u << 24) | 0x70);
    CHECK(cond(s, 0x70, &ctr) == RSX_ZR_DRAW, "unseen draw: report unknown, drawn (not a wrong 0)");
    draw(s, 0, 1);
    CHECK(s->open == 0, "no new counter while the count is unknown");
    rsx_zr_method(s, RSX_ZR_M_GET_REPORT, (1u << 24) | 0x74);
    CHECK(cond(s, 0x74, &ctr) == RSX_ZR_DRAW, "still unknown after a later draw");
    rsx_zr_method(s, RSX_ZR_M_CLEAR_REPORT, 1);
    rsx_zr_method(s, RSX_ZR_M_GET_REPORT, (1u << 24) | 0x78);
    CHECK(cond(s, 0x78, &ctr) == RSX_ZR_SKIP, "a clear makes the count known again");
    /* Not counting: unseen is a no-op. */
    rsx_zr_method(s, RSX_ZR_M_ZPASS_ENABLE, 0);
    CHECK(rsx_zr_unseen(s) == 0 && s->chain == 0, "unseen while not counting changes nothing");
    CHECK(s->n_unseen == 1, "one unseen draw counted (%llu)", (unsigned long long)s->n_unseen);

    /* Another report type at an offset: unknown -> drawn. */
    rsx_zr_method(s, RSX_ZR_M_GET_REPORT, (2u << 24) | 0x80);
    CHECK(cond(s, 0x80, &ctr) == RSX_ZR_DRAW, "non-ZPASS report draws");

    free(s);
    if (fails) { fprintf(stderr, "test_engp_zpass_cond: %d failed\n", fails); return 1; }
    printf("test_engp_zpass_cond: all passed\n");
    return 0;
}
