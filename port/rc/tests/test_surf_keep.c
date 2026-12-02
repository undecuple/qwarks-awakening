/* Host test for R&C patch 2178 (libs/video/rsx_surf_keep.h): sampled render surfaces stay in the read state between
 * draws. A model tracks each resource's real D3D12 state; a driver plays live draw's use of the header (the draw
 * path, the barrier/clear/bind hooks, Close, present, surface recreate) and records every transition into the model,
 * which checks StateBefore, the state each operation needs, and that no barrier names a retired resource.
 * Mode 0 = the old per-draw pair, for the barrier counts. Build: cc -std=c11 -I<tree>/libs/video test_surf_keep.c */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rsx_surf_keep.h"

enum { RT = 1, PSR = 2, COPY = 3 };
#define NRES 4096
static char g_res[NRES];          /* resources are addresses inside this array */
static int g_state[NRES];         /* model state; 0 = retired */
static int g_fail, g_checks;
static unsigned long long g_bars, g_calls;
static int g_mode = 1;            /* 1 = keep, 0 = per-draw pair */
static sk_set g_sk;
static const char* g_case = "";

#define CHECK(c, ...) do { g_checks++; if (!(c)) { g_fail++; if (g_fail < 40) { printf("FAIL %s: ", g_case); \
    printf(__VA_ARGS__); printf("\n"); } } } while (0)

static int rid(const void* p) { return (int)((const char*)p - g_res); }
static const void* R(int i) { return &g_res[i]; }

static void trans(const void* t, int before, int after)
{
    const int r = rid(t);
    CHECK(g_state[r] != 0, "barrier on retired resource %d", r);
    CHECK(g_state[r] == before, "resource %d state %d, barrier says %d", r, g_state[r], before);
    g_state[r] = after;
    g_bars++;
}
/* one ResourceBarrier call of n transitions */
static void bars(const void* const* t, int n, int before, int after)
{
    if (!n) return;
    g_calls++;
    for (int i = 0; i < n; i++) trans(t[i], before, after);
}

/* live surfaces: slot -> resource id */
#define NSURF 8
static int g_slot[NSURF];
static int g_next = 0;
static void reset_all(void)
{
    memset(g_state, 0, sizeof g_state); memset(&g_sk, 0, sizeof g_sk);
    g_bars = g_calls = 0; g_next = 0;
    for (int s = 0; s < NSURF; s++) { g_slot[s] = g_next++; g_state[g_slot[s]] = RT; }
}
static const void* S(int slot) { return R(g_slot[slot]); }

/* the hook on any ResourceBarrier with StateBefore = RENDER_TARGET (a helper: window copy, write-back, rg16...) */
static void hook_rt(const void* t)
{
    if (g_sk.n && sk_take(&g_sk, t)) bars(&t, 1, PSR, RT);
}
static void helper_copy(int slot)   /* RT -> COPY_SOURCE, copy, back */
{
    const void* t = S(slot);
    hook_rt(t);
    bars(&t, 1, RT, COPY);
    bars(&t, 1, COPY, RT);
}
static void clear_rtv(int slot)     /* ClearRenderTargetView hook */
{
    const void* t = S(slot);
    if (g_sk.n && sk_take(&g_sk, t)) bars(&t, 1, PSR, RT);
    CHECK(g_state[rid(t)] == RT, "clear of surface %d in state %d", slot, g_state[rid(t)]);
}
static void close_list(void)
{
    const void* t[SK_MAX] = {0};
    const unsigned n = sk_restore_all(&g_sk, t);
    bars(t, (int)n, PSR, RT);
    for (int s = 0; s < NSURF; s++)
        CHECK(g_state[g_slot[s]] == RT, "surface %d not RENDER_TARGET at Close (state %d)", s, g_state[g_slot[s]]);
    CHECK(g_sk.n == 0, "lent set not empty after Close (%u)", g_sk.n);
}
static void present(void) { close_list(); }   /* ld_present_body: restore-all (same check) */
static void recreate(int slot)
{
    sk_drop(&g_sk, S(slot));
    g_state[g_slot[slot]] = 0;                 /* retired */
    g_slot[slot] = g_next++;
    if (g_next >= NRES) { fprintf(stderr, "resource pool exhausted\n"); exit(2); }
    g_state[g_slot[slot]] = RT;
}
/* one draw: sampled slots (distinct), bound slots (rt0 + MRT) */
static void draw(const int* smp, int ns, const int* bnd, int nb)
{
    const void* sp[16]; const void* bp[4];
    for (int i = 0; i < ns; i++) sp[i] = S(smp[i]);
    for (int i = 0; i < nb; i++) bp[i] = S(bnd[i]);
    if (g_mode) {
        const void* rs[SK_MAX + 4]; const void* aq[16];
        unsigned nr, na, kept;
        sk_draw(&g_sk, sp, (unsigned)ns, bp, (unsigned)nb, rs, &nr, aq, &na, &kept);
        if (nr + na) g_calls++;   /* one call in live draw: restores, then acquires */
        for (unsigned i = 0; i < nr; i++) trans(rs[i], PSR, RT);
        for (unsigned i = 0; i < na; i++) trans(aq[i], RT, PSR);
    } else {
        for (int i = 0; i < ns; i++) bars(&sp[i], 1, RT, PSR);
    }
    for (int i = 0; i < ns; i++)
        CHECK(g_state[rid(sp[i])] == PSR, "draw samples surface %d in state %d", smp[i], g_state[rid(sp[i])]);
    for (int i = 0; i < nb; i++) {
        int also = 0;
        for (int k = 0; k < ns; k++) if (smp[k] == bnd[i]) also = 1;
        if (!also) CHECK(g_state[rid(bp[i])] == RT, "draw binds surface %d in state %d", bnd[i], g_state[rid(bp[i])]);
    }
    if (!g_mode)
        for (int i = 0; i < ns; i++) bars(&sp[i], 1, PSR, RT);
}

static void case1(void)
{
    g_case = "1 one sampled surface, 1000 draws";
    for (g_mode = 0; g_mode < 2; g_mode++) {
        reset_all();
        const int s = 1, t = 0;
        for (int i = 0; i < 1000; i++) draw(&s, 1, &t, 1);
        close_list();
        if (g_mode) CHECK(g_bars == 2, "keep: %llu transitions, want 2 (1 acquire + 1 restore at Close)", g_bars);
        else CHECK(g_bars == 2000, "pair: %llu transitions, want 2000", g_bars);
    }
}
static void case2(void)
{
    g_case = "2 textured/untextured alternation";
    g_mode = 1; reset_all();
    const int s = 1, t = 0;
    for (int i = 0; i < 1000; i++) { draw(&s, 1, &t, 1); draw(NULL, 0, &t, 1); }
    CHECK(g_bars == 1, "%llu transitions before Close, want 1 acquire", g_bars);
    close_list();
    CHECK(g_bars == 2, "%llu transitions, want 2", g_bars);
}
static void case3(void)
{
    g_case = "3 lent surface bound as rt0 then MRT";
    g_mode = 1; reset_all();
    const int s = 1, t0 = 0, mrt[3] = { 0, 2, 1 };
    draw(&s, 1, &t0, 1);
    draw(NULL, 0, &s, 1);                  /* S as rt0: restored first */
    draw(&s, 1, &t0, 1);                   /* acquire again */
    draw(NULL, 0, mrt, 3);                 /* S as mrt[2] */
    const int s2[2] = { 1, 3 };
    draw(s2, 2, mrt, 3);                   /* sampled and bound: stays read state for the draw */
    draw(NULL, 0, &s, 1);
    close_list();
}
static void case4(void)
{
    g_case = "4 clear, helper and present on a lent surface";
    g_mode = 1; reset_all();
    const int s = 1, t = 0, s3 = 3;
    draw(&s, 1, &t, 1); clear_rtv(1);
    draw(&s, 1, &t, 1); helper_copy(1);
    draw(&s, 1, &t, 1); draw(&s3, 1, &t, 1); present();
    draw(&s, 1, &t, 1); helper_copy(2);    /* a helper on another surface leaves S lent */
    CHECK(sk_find(&g_sk, S(1)) >= 0, "S restored by a helper on another surface");
    close_list();
}
static void case5(void)
{
    g_case = "5 recreate a lent surface";
    g_mode = 1; reset_all();
    const int s = 1, t = 0;
    draw(&s, 1, &t, 1);
    recreate(1);                           /* new resource at slot 1, old one retired while lent */
    draw(&s, 1, &t, 1);                    /* acquires the new resource */
    close_list();                          /* must not touch the retired one */
}
static void case6(void)
{
    g_case = "6 every list ends empty";
    g_mode = 1; reset_all();
    const int t = 0;
    for (int l = 0; l < 50; l++) {
        for (int i = 0; i < 40; i++) { const int s = 1 + (i % 7); draw(&s, 1, &t, 1); }
        close_list();
    }
}
/* random streams: no model check may fail; keep never records more transitions than the pair */
static unsigned long long g_rng = 0x2174ULL;
static unsigned rnd(unsigned n) { g_rng = g_rng * 6364136223846793005ULL + 1442695040888963407ULL; return (unsigned)(g_rng >> 33) % n; }
static void run_random(int mode, unsigned long long seed, int events, unsigned long long* nb, unsigned long long* nc)
{
    g_mode = mode; g_rng = seed; reset_all();
    for (int e = 0; e < events; e++) {
        const unsigned k = rnd(100);
        if (k < 80) {
            /* distinct slots from a shuffle: bound first, then sampled; live draw never samples its rt0 as a
             * surface (feedback copy), but an MRT slot may also be sampled */
            int perm[NSURF];
            for (int i = 0; i < NSURF; i++) perm[i] = i;
            for (int i = NSURF - 1; i > 0; i--) { const int j = (int)rnd((unsigned)i + 1), x = perm[i]; perm[i] = perm[j]; perm[j] = x; }
            const int nbd = 1 + (rnd(4) == 0 ? (int)rnd(3) : 0), ns = (int)rnd(4);
            int bnd[4], smp[4];
            for (int i = 0; i < nbd; i++) bnd[i] = perm[i];
            for (int i = 0; i < ns; i++) smp[i] = perm[1 + i];   /* overlaps MRT slots 1.. when nbd > 1 */
            draw(smp, ns, bnd, nbd);
        } else if (k < 86) helper_copy((int)rnd(NSURF));
        else if (k < 90) clear_rtv((int)rnd(NSURF));
        else if (k < 94) close_list();
        else if (k < 96) present();
        else recreate((int)rnd(NSURF));
    }
    close_list();
    *nb = g_bars; *nc = g_calls;
}

int main(void)
{
    case1(); case2(); case3(); case4(); case5(); case6();
    g_case = "7 random";
    unsigned long long kb = 0, kc = 0, pb = 0, pc = 0;
    for (unsigned long long seed = 1; seed <= 40; seed++) {
        unsigned long long b, c;
        run_random(1, seed, 20000, &b, &c); kb += b; kc += c;
        run_random(0, seed, 20000, &b, &c); pb += b; pc += c;
    }
    CHECK(kb < pb, "keep %llu transitions >= pair %llu", kb, pb);
    printf("random: 800000 events, keep %llu transitions / %llu calls, pair %llu / %llu\n", kb, kc, pb, pc);
    printf("%d checks, %d failed\n", g_checks, g_fail);
    if (g_fail) { printf("FAIL test_surf_keep\n"); return 1; }
    printf("PASS test_surf_keep\n");
    return 0;
}
