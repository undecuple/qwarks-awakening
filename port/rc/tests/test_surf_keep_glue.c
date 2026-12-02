/* Host test for R&C patch 2178: the D3D12 glue of rsx_live_draw.c itself (the lines between "R&C patch 2178 glue
 * begin" and "glue end", which run_surf_keep_test.sh extracts to sk_glue.inc with the file's own LD_SWAP_BUFFERS,
 * MAX_SURFACES and SRV_TABLE_SIZE), compiled against a fake command list whose ResourceBarrier,
 * ClearRenderTargetView and OMSetRenderTargets feed a model of each resource's real state.
 * The harness calls the glue the way live draw does: sink_end_impl (ld_sk_pre_draw, the mode-0 RT -> PSR loop, the
 * target bind, a flush inside the draw, ld_sk_before_draw, Draw, ld_sk_after_draw, the mode-0 PSR -> RT loop), the
 * helpers through the hooked calls (barrier to COPY_SOURCE and back, clear, RTV bind), Close and present
 * (ld_sk_restore_all), the upscaler (ld_sk_restore_tex) and surface recreation (sk_drop, as retire_texture does).
 * The model checks every barrier's StateBefore, the state each clear, bind and Draw needs, and that every list ends
 * with every surface in RENDER_TARGET; in verify mode the glue's own miss counter must stay 0 in both modes.
 * Build: see run_surf_keep_test.sh. */
#define _POSIX_C_SOURCE 200809L   /* setenv */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint32_t u32;
typedef uint64_t u64;
typedef unsigned UINT;
typedef int BOOL;
#define FALSE 0
typedef int D3D12_RESOURCE_STATES;
#define D3D12_RESOURCE_STATE_RENDER_TARGET          0x4
#define D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE  0x80
#define D3D12_RESOURCE_STATE_COPY_SOURCE            0x800
#define D3D12_RESOURCE_BARRIER_TYPE_TRANSITION      0
#define D3D12_RESOURCE_BARRIER_TYPE_UAV             2
#define D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES     0xffffffffu

typedef struct ID3D12Resource { int id; } ID3D12Resource;
typedef struct {
    ID3D12Resource* pResource;
    UINT Subresource;
    D3D12_RESOURCE_STATES StateBefore, StateAfter;
} D3D12_RESOURCE_TRANSITION_BARRIER;
typedef struct {
    int Type, Flags;
    union { D3D12_RESOURCE_TRANSITION_BARRIER Transition; struct { ID3D12Resource* pResource; } UAV; };
} D3D12_RESOURCE_BARRIER;
typedef struct { size_t ptr; } D3D12_CPU_DESCRIPTOR_HANDLE;
typedef struct ID3D12DescriptorHeap ID3D12DescriptorHeap;
typedef struct {
    D3D12_CPU_DESCRIPTOR_HANDLE* (*GetCPUDescriptorHandleForHeapStart)(ID3D12DescriptorHeap*, D3D12_CPU_DESCRIPTOR_HANDLE*);
} ID3D12DescriptorHeapVtbl;
struct ID3D12DescriptorHeap { const ID3D12DescriptorHeapVtbl* lpVtbl; size_t start; };
typedef struct ID3D12GraphicsCommandList ID3D12GraphicsCommandList;
typedef struct {
    void (*ResourceBarrier)(ID3D12GraphicsCommandList*, UINT, const D3D12_RESOURCE_BARRIER*);
    void (*ClearRenderTargetView)(ID3D12GraphicsCommandList*, D3D12_CPU_DESCRIPTOR_HANDLE, const float*, UINT, const void*);
    void (*OMSetRenderTargets)(ID3D12GraphicsCommandList*, UINT, const D3D12_CPU_DESCRIPTOR_HANDLE*, BOOL,
                               const D3D12_CPU_DESCRIPTOR_HANDLE*);
} ID3D12GraphicsCommandListVtbl;
struct ID3D12GraphicsCommandList { const ID3D12GraphicsCommandListVtbl* lpVtbl; int id; };

/* the part of live draw's ld_state the glue reads (the glue's macros come after these declarations, as in the file) */
typedef struct { ID3D12Resource* tex; u32 offset; } surface_t;
#define NSURF 8
static struct {
    ID3D12GraphicsCommandList* list;
    ID3D12DescriptorHeap* rtv_heap;
    u32 rtv_step;
    surface_t surfaces[64];
    u32 n_surfaces;
} g;

#include "sk_glue.inc"

#if MAX_SURFACES > 64
#error "harness: surfaces[] smaller than MAX_SURFACES"
#endif

/* ---- the model ---- */
#define NRES 4096
static ID3D12Resource g_res[NRES];
static int g_state[NRES];          /* model state; 0 = retired or never created */
static int g_next;
static int g_fail, g_checks;
static u64 g_trans;                /* transitions the fake list saw on surfaces */
static int g_mode, g_verify;
static const char* g_case = "";
static const void* g_cur[16];      /* the harness's own view of the current draw's sampled set */
static int g_ncur;
static int g_open = 1;

#define CHECK(c, ...) do { g_checks++; if (!(c)) { g_fail++; if (g_fail < 40) { printf("FAIL %s (mode %d verify %d): ", \
    g_case, g_mode, g_verify); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static int rid(const void* t) { return (int)((const ID3D12Resource*)t - g_res); }
static int is_cur(const void* t) { for (int i = 0; i < g_ncur; i++) if (g_cur[i] == t) return 1; return 0; }

static void fake_rb(ID3D12GraphicsCommandList* l, UINT n, const D3D12_RESOURCE_BARRIER* b)
{
    CHECK(l == g.list && g_open, "barrier on a list that is not the open g.list");
    for (UINT i = 0; i < n; i++) {
        if (b[i].Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION) continue;
        const int r = rid(b[i].Transition.pResource);
        CHECK(r >= 0 && r < NRES && g_state[r] != 0, "barrier on a retired resource %d", r);
        CHECK(g_state[r] == b[i].Transition.StateBefore, "resource %d is in 0x%X, barrier says StateBefore 0x%X", r,
              (unsigned)g_state[r], (unsigned)b[i].Transition.StateBefore);
        g_state[r] = b[i].Transition.StateAfter;
        g_trans++;
    }
}
static int handle_slot(D3D12_CPU_DESCRIPTOR_HANDLE h)
{
    const size_t k = (h.ptr - g.rtv_heap->start) / g.rtv_step;
    return k < LD_SWAP_BUFFERS ? -1 : (int)(k - LD_SWAP_BUFFERS);
}
static void fake_clear(ID3D12GraphicsCommandList* l, D3D12_CPU_DESCRIPTOR_HANDLE h, const float* c, UINT nr, const void* r)
{
    (void)c; (void)nr; (void)r;
    CHECK(l == g.list && g_open, "clear on a list that is not the open g.list");
    const int s = handle_slot(h);
    if (s < 0) return;
    const int x = rid(g.surfaces[s].tex);
    CHECK(g_state[x] == D3D12_RESOURCE_STATE_RENDER_TARGET, "clear of surface %d in state 0x%X", s, (unsigned)g_state[x]);
}
static void fake_om(ID3D12GraphicsCommandList* l, UINT n, const D3D12_CPU_DESCRIPTOR_HANDLE* h, BOOL single,
                    const D3D12_CPU_DESCRIPTOR_HANDLE* d)
{
    (void)d;
    CHECK(l == g.list && g_open, "bind on a list that is not the open g.list");
    for (UINT i = 0; i < n; i++) {
        D3D12_CPU_DESCRIPTOR_HANDLE x = h[single ? 0 : i];
        if (single) x.ptr += (size_t)i * g.rtv_step;
        const int s = handle_slot(x);
        if (s < 0) continue;
        const void* t = g.surfaces[s].tex;
        if (is_cur(t)) continue;   /* sampled and bound by the same draw: read state, as before 2174 */
        CHECK(g_state[rid(t)] == D3D12_RESOURCE_STATE_RENDER_TARGET, "bind of surface %d in state 0x%X", s,
              (unsigned)g_state[rid(t)]);
    }
}
static D3D12_CPU_DESCRIPTOR_HANDLE* fake_heap_start(ID3D12DescriptorHeap* hp, D3D12_CPU_DESCRIPTOR_HANDLE* out)
{
    out->ptr = hp->start;
    return out;
}
static const ID3D12GraphicsCommandListVtbl g_vt = { fake_rb, fake_clear, fake_om };
static const ID3D12DescriptorHeapVtbl g_hvt = { fake_heap_start };
static ID3D12GraphicsCommandList g_lists[2] = { { &g_vt, 0 }, { &g_vt, 1 } };
static ID3D12DescriptorHeap g_heap = { &g_hvt, 0x10000 };

static D3D12_CPU_DESCRIPTOR_HANDLE rtv_of(int slot)
{
    D3D12_CPU_DESCRIPTOR_HANDLE h = { g_heap.start + (size_t)(LD_SWAP_BUFFERS + slot) * g.rtv_step };
    return h;
}
static void new_res(int slot)
{
    if (g_next >= NRES) { fprintf(stderr, "resource pool exhausted\n"); exit(2); }
    g.surfaces[slot].tex = &g_res[g_next];
    g.surfaces[slot].offset = 0x100000u * (u32)slot;
    g_state[g_next++] = D3D12_RESOURCE_STATE_RENDER_TARGET;   /* surface_get creates surfaces in RENDER_TARGET */
    g_sk_vst[slot] = D3D12_RESOURCE_STATE_RENDER_TARGET;
}
static void reset_all(int mode, int verify)
{
    memset(g_state, 0, sizeof g_state); memset(&g_sk, 0, sizeof g_sk); memset(g_sk_st, 0, sizeof g_sk_st);
    memset(&g, 0, sizeof g);
    g_next = 0; g_trans = 0; g_ncur = 0; g_open = 1; g_sk_ncur = 0;
    g_mode = mode; g_verify = verify;
    setenv("LD_SURF_KEEP", mode ? "1" : "0", 1);
    setenv("LD_SURF_KEEP_VERIFY", verify ? "1" : "0", 1);
    g_sk_mode = -1;
    g.list = &g_lists[0]; g.rtv_heap = &g_heap; g.rtv_step = 32; g.n_surfaces = NSURF;
    for (int s = 0; s < NSURF; s++) new_res(s);
}
static void all_rt(const char* where)
{
    for (int s = 0; s < (int)g.n_surfaces; s++)
        CHECK(g_state[rid(g.surfaces[s].tex)] == D3D12_RESOURCE_STATE_RENDER_TARGET, "%s: surface %d in state 0x%X",
              where, s, (unsigned)g_state[rid(g.surfaces[s].tex)]);
}
/* ld_flush_body / ld_submit_nowait: restore-all, Close, a new list */
static void close_list(void)
{
    ld_sk_restore_all(1, "close_list");
    g_open = 0;
    all_rt("Close");
    CHECK(g_sk.n == 0, "lent set not empty after Close (%u)", g_sk.n);
    g.list = g.list == &g_lists[0] ? &g_lists[1] : &g_lists[0];
    g_open = 1;
}
static void bar1(const void* t, int before, int after)   /* one transition, written as live draw writes it (hooked) */
{
    D3D12_RESOURCE_BARRIER b;
    memset(&b, 0, sizeof b);
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = (ID3D12Resource*)t;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = before;
    b.Transition.StateAfter = after;
    g.list->lpVtbl->ResourceBarrier(g.list, 1, &b);
}
/* a helper that copies from the surface (surface_window, write-back, resolve...): RT -> COPY_SOURCE and back */
static void helper_copy(int slot)
{
    const void* t = g.surfaces[slot].tex;
    bar1(t, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
    bar1(t, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
}
/* a helper that renders into the surface (ld_downsample, ld_scaled_blit, the movie compositor): bind its RTV */
static void helper_bind(int slot)
{
    const D3D12_CPU_DESCRIPTOR_HANDLE h = rtv_of(slot);
    g.list->lpVtbl->OMSetRenderTargets(g.list, 1, &h, FALSE, NULL);
}
static void clear_rtv(int slot)
{
    static const float c[4] = { 0, 0, 0, 0 };
    g.list->lpVtbl->ClearRenderTargetView(g.list, rtv_of(slot), c, 0, NULL);
}
static void present(void)
{
    ld_sk_restore_all(0, "ld_present_body");
    all_rt("present");
    helper_copy(0);
}
static void upscaler(int slot)   /* ld_dm_blit hands the resource to code outside the file: explicit restore */
{
    const void* t = g.surfaces[slot].tex;
    ld_sk_restore_tex(g.list, t, "ld_dm_blit");
    D3D12_RESOURCE_BARRIER b;
    memset(&b, 0, sizeof b);
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = (ID3D12Resource*)t;
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    b.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    (g.list->lpVtbl->ResourceBarrier)(g.list, 1, &b);   /* outside the file: not hooked */
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    b.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    (g.list->lpVtbl->ResourceBarrier)(g.list, 1, &b);
}
static void recreate(int slot)   /* surface_get: retire_texture(old) drops it from the lent set, new resource in RT */
{
    const void* old = g.surfaces[slot].tex;
    sk_drop(&g_sk, old);
    g_state[rid(old)] = 0;
    new_res(slot);
}
/* sink_end_impl: smp = surf_used (distinct, never the draw's rt0), bnd = mrt (bnd[0] = rt0) */
static void draw(const int* smp, int ns, const int* bnd, int nb, int flush_mid)
{
    u32 used[16], mrt[4];
    for (int i = 0; i < ns; i++) { used[i] = (u32)smp[i]; g_cur[i] = g.surfaces[smp[i]].tex; }
    g_ncur = ns;
    for (int i = 0; i < nb; i++) mrt[i] = (u32)bnd[i];
    const int keep = ld_sk_pre_draw(used, (u32)ns, mrt, (u32)nb);
    CHECK(keep == g_mode, "ld_sk_pre_draw says mode %d", keep);
    if (!keep)
        for (int k = 0; k < ns; k++)
            bar1(g.surfaces[used[k]].tex, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    D3D12_CPU_DESCRIPTOR_HANDLE h[4];
    for (int i = 0; i < nb; i++) h[i] = rtv_of(bnd[i]);
    g.list->lpVtbl->OMSetRenderTargets(g.list, (UINT)nb, h, FALSE, NULL);
    if (flush_mid && keep) close_list();   /* a flush inside the draw (pixel-ring wrap): the list changes */
    ld_sk_before_draw(used, (u32)ns, mrt, (u32)nb);
    for (int i = 0; i < ns; i++)
        CHECK(g_state[rid(g_cur[i])] == D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, "Draw samples surface %d in 0x%X",
              smp[i], (unsigned)g_state[rid(g_cur[i])]);
    for (int i = 0; i < nb; i++) {
        const void* t = g.surfaces[bnd[i]].tex;
        if (!is_cur(t))
            CHECK(g_state[rid(t)] == D3D12_RESOURCE_STATE_RENDER_TARGET, "Draw writes surface %d in 0x%X", bnd[i],
                  (unsigned)g_state[rid(t)]);
    }
    ld_sk_after_draw(keep, (u32)ns);
    g_ncur = 0;
    if (!keep)
        for (int k = 0; k < ns; k++)
            bar1(g.surfaces[used[k]].tex, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
}
static void end_case(void)
{
    close_list();
    if (g_verify) CHECK(g_sk_st[3] == 0, "verify counted %llu misses", (unsigned long long)g_sk_st[3]);
}

/* directed cases, each run in both modes with verify off and on */
static void case_counts(int mode, int verify)
{
    g_case = "counts: 1000 draws sample S into T";
    reset_all(mode, verify);
    const int s = 1, t = 0;
    for (int i = 0; i < 1000; i++) draw(&s, 1, &t, 1, 0);
    end_case();
    if (mode) CHECK(g_trans == 2, "keep: %llu transitions, want 2 (acquire + Close restore)", (unsigned long long)g_trans);
    else CHECK(g_trans == 2000, "pair: %llu transitions, want 2000", (unsigned long long)g_trans);
    CHECK(g_sk_st[0] == g_trans, "sbar %llu != transitions %llu", (unsigned long long)g_sk_st[0],
          (unsigned long long)g_trans);
}
static void case_helpers(int mode, int verify)
{
    const int s = 1, t = 0, s3 = 3;
    g_case = "barrier helper (RT -> COPY_SOURCE) on a lent surface";
    reset_all(mode, verify); draw(&s, 1, &t, 1, 0); helper_copy(1); draw(&s, 1, &t, 1, 0); end_case();
    g_case = "clear of a lent surface after its draw";
    reset_all(mode, verify); draw(&s, 1, &t, 1, 0); clear_rtv(1); end_case();
    g_case = "RTV bind of a lent surface by a helper";
    reset_all(mode, verify); draw(&s, 1, &t, 1, 0); helper_bind(1); end_case();
    g_case = "clear of the last surface slot";
    reset_all(mode, verify); { const int sl = NSURF - 1; draw(&sl, 1, &t, 1, 0); } clear_rtv(NSURF - 1); end_case();
    g_case = "lent surface bound as rt0, then as MRT, then sampled and bound";
    reset_all(mode, verify);
    { const int m3[3] = { 0, 2, 1 }, s2[2] = { 1, 3 };
      draw(&s, 1, &t, 1, 0); draw(NULL, 0, &s, 1, 0); draw(&s, 1, &t, 1, 0); draw(NULL, 0, m3, 3, 0);
      draw(s2, 2, m3, 3, 0); draw(NULL, 0, &s, 1, 0); }
    end_case();
    g_case = "flush inside a draw";
    reset_all(mode, verify); draw(&s, 1, &t, 1, 0); draw(&s, 1, &t, 1, 1); draw(&s3, 1, &t, 1, 1); end_case();
    g_case = "present, upscaler";
    reset_all(mode, verify); draw(&s, 1, &t, 1, 0); present(); draw(&s, 1, &t, 1, 0); upscaler(1); end_case();
    g_case = "recreate a lent surface";
    reset_all(mode, verify); draw(&s, 1, &t, 1, 0); recreate(1); draw(&s, 1, &t, 1, 0); end_case();
    g_case = "untextured draws leave the set";
    reset_all(mode, verify);
    for (int i = 0; i < 100; i++) { draw(&s, 1, &t, 1, 0); draw(NULL, 0, &t, 1, 0); }
    if (mode) CHECK(g_trans == 1, "keep: %llu transitions before Close, want 1", (unsigned long long)g_trans);
    end_case();
}
static u64 g_rng;
static unsigned rnd(unsigned n) { g_rng = g_rng * 6364136223846793005ULL + 1442695040888963407ULL; return (unsigned)(g_rng >> 33) % n; }
static void case_random(int mode, int verify, u64 seed)
{
    g_case = "random stream";
    reset_all(mode, verify);
    g_rng = seed;
    for (int e = 0; e < 4000; e++) {
        const unsigned k = rnd(100);
        if (k < 76) {
            int perm[NSURF];
            for (int i = 0; i < NSURF; i++) perm[i] = i;
            for (int i = NSURF - 1; i > 0; i--) { const int j = (int)rnd((unsigned)i + 1), x = perm[i]; perm[i] = perm[j]; perm[j] = x; }
            const int nbd = 1 + (rnd(4) == 0 ? (int)rnd(3) : 0), ns = (int)rnd(4);
            int bnd[4], smp[4];
            for (int i = 0; i < nbd; i++) bnd[i] = perm[i];
            for (int i = 0; i < ns; i++) smp[i] = perm[1 + i];   /* may overlap MRT slots 1.., never rt0 */
            draw(smp, ns, bnd, nbd, rnd(50) == 0);
        } else if (k < 82) helper_copy((int)rnd(NSURF));
        else if (k < 86) clear_rtv((int)rnd(NSURF));
        else if (k < 89) helper_bind((int)rnd(NSURF));
        else if (k < 92) close_list();
        else if (k < 94) present();
        else if (k < 96) upscaler((int)rnd(NSURF));
        else recreate((int)rnd(NSURF));
    }
    end_case();
}

int main(void)
{
    u64 tk = 0, tp = 0;
    /* opt-in (rebase 2026-11-30): unset, empty, "0" and "2" all mean the old pair; only "1" turns keep on */
    g_case = "opt-in switch";
    {
        static const char* const vals[] = {NULL, "", "0", "2", "1"};
        for (int i = 0; i < 5; i++) {
            if (vals[i]) setenv("LD_SURF_KEEP", vals[i], 1); else unsetenv("LD_SURF_KEEP");
            g_sk_mode = -1;
            CHECK(ld_sk_on() == (i == 4), "LD_SURF_KEEP=%s gives mode %d", vals[i] ? vals[i] : "(unset)", g_sk_mode);
        }
    }
    for (int verify = 0; verify < 2; verify++)
        for (int mode = 0; mode < 2; mode++) {
            case_counts(mode, verify);
            case_helpers(mode, verify);
            for (u64 seed = 1; seed <= 20; seed++) {
                case_random(mode, verify, seed);
                if (mode) tk += g_trans; else tp += g_trans;
            }
        }
    g_case = "random totals";
    CHECK(tk < tp, "keep %llu transitions >= pair %llu", (unsigned long long)tk, (unsigned long long)tp);
    printf("glue random: keep %llu transitions, pair %llu (2 x 20 streams of 4000 events each)\n",
           (unsigned long long)tk, (unsigned long long)tp);
    printf("%d checks, %d failed\n", g_checks, g_fail);
    if (g_fail) { printf("FAIL test_surf_keep_glue\n"); return 1; }
    printf("PASS test_surf_keep_glue\n");
    return 0;
}
