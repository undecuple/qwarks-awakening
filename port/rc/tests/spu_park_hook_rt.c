/* The real runtime side of run_spu_park_hook_test.sh: the patched runtime/spu/spu_channels.c compiled in (as
 * runtime/spu/tests/test_spu_channel_semantics.c does, same build line and stubs), behind a small C API that the C++
 * driver (test_spu_park_hook.cpp, which holds port/rc/a4o/a4o_jobdiag.h) calls. Patch 7151's g_rc_spu_park_hook is
 * the hook under test. */
#include <stdint.h>
#include <stdio.h>
#include <time.h>

static uint8_t g_guest_mem[1u << 20];
uint8_t* vm_base = g_guest_mem;
uint32_t ppu_vm_size = 0;

#include "spu_channels.c"

static spu_context g_rt;

/* Blocking reads on (as the igPm interpreter has them, patch 7037), a fresh context, the hook set (null = off). */
void rt_setup(void (*hook)(void* ctx, uint32_t channel, int phase))
{
    spu_context_init(&g_rt, 3);
    g_rt.image_id = -1;
    g_spu_force_ch_block = 1;
    g_rc_spu_park_hook = (void (*)(spu_context*, uint32_t, int))hook;
}
void* rt_ctx(void) { return &g_rt; }
uint32_t rt_read_inmbox(void) { return spu_rdch(&g_rt, SPU_RdInMbox)._u32[0]; }
void rt_post_inmbox(uint32_t v) { spu_channel_write(&g_rt.ch_in_mbox, v); spu_ch_wake(&g_rt); }
uint32_t rt_inmbox_count(void) { return __atomic_load_n(&g_rt.ch_in_mbox.count, __ATOMIC_SEQ_CST); }
/* RdEventStat with the event mask 0: returns at once (never parks). */
uint32_t rt_read_evstat_unmasked(void) { g_rt.event_mask = 0; return spu_rdch(&g_rt, SPU_RdEventStat)._u32[0]; }
uint32_t rt_ch_inmbox(void) { return SPU_RdInMbox; }

/* ---------------------------------------------------------------------------
 * The runtime beyond the SPU channel layer, stubbed as in test_spu_channel_semantics.c. None of it is on the path
 * this test drives.
 * -----------------------------------------------------------------------*/
static uint64_t rt_now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}
void ppu_resv_break_store(uint64_t ea)                 { (void)ea; }
void ps3_ww_report_inline(uint32_t a, uint64_t v, int w) { (void)a; (void)v; (void)w; }
unsigned long long ps3_ms_now(void)                    { return rt_now_ns() / 1000000u; }
uint32_t g_ww_lo = 0xFFFFFFFFu, g_ww_hi = 0;
int      g_resv_store_active = 0;
uint32_t g_barrier_sync_watch = 0;
void (*g_spurs_kernel_hook)(uint32_t) = 0;
uint32_t g_ydkj_spurs_ctx_ea = 0;
uint32_t g_ydkj_real_spurs_ea = 0;
uint32_t g_ydkj_real_taskset_ea = 0;
uint32_t g_ydkj_real_taskid = 0;
void spurs_ef_set_from_spu(uint32_t ea, uint16_t bits) { (void)ea; (void)bits; }
void ydkj_wake_all_event_flags(void)                   { }
void spurs_pm_build_context(spu_context* c, uint32_t a, uint32_t b, uint32_t d) { (void)c; (void)a; (void)b; (void)d; }
uint32_t g_spu_image_src_ea, g_spu_image_ls_start, g_spu_image_span;
void spu_thread_publish_ctx(uint32_t tid, void* ctx) { (void)tid; (void)ctx; }
