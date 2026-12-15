/* All 4 One 1.03 (BCUS98175): host wrappers for port/rc/a4o/ppu_overrides.txt. The lift renames each listed function's
 * body to func_<addr>__lifted and announces PPU_OVERRIDE_<addr> (ppu_overrides.h); the wrapper here calls that body.
 *
 * RC_JOBWAIT_TRACE=1 (fps plan S0e, diagnostic, default off; 2026-11-24): what the main thread waits on at the ig job
 * wait. One "[jobwait]" line per second, no per-draw logging. Off: the lifted body only (one cached getenv test).
 *
 * func_007733F0 (read in the lifted code, work/recomp/a4o ppu_recomp_038.cpp): ig job-completion wait. r3 = the EA
 * of a u64 job handle. Handle bits (rldicl/rlwinm decode @0x773410-0x773434): slot = h & 0x3FF, SPU index =
 * (h >> 10) & 7, queue = (h >> 13) & 1, generation = (h >> 14) & 0x3FFFF. Queue 0 (r7 = rldicl(h,51,63) == 0, beq
 * loc_00773488) compares the per-SPU counters at 0xFF5780 + 0xA080 / 0xA300 + spu * 0x80 (@0x773488-0x7734B4);
 * queue 1 (fall-through) tests bit 1 of the u16 at +0xE of the entry 0xFF5780 + 0xA5D0 + spu * 0x200 + slot * 0x40
 * (@0x773440-0x773470). A done handle returns at once; otherwise it spins through func_00740080(0x100) for the first
 * 0x137B8 timebase ticks (@0x773590), then usleep(30) (sc 0x8D, @0x773594; the [perf-wait] site lr 0x7735A0), with a
 * 0x17C841C0-tick timeout message (@0x7735AC).
 * The wrapper times each call and keys it by the caller's address (ctx->lr at entry; the lifted call site sets it,
 * e.g. 0x006A6484 for IndexTrim's sync; up to 512 callers per second, rcjd::JwTab in a4o_jobdiag.h; it was the handle
 * (queue, SPU, slot) in 64 keys until 2026-11-25, which dropped most heavy-gameplay waits), and reads the waited
 * entry's job name pointer (entry+0x34, s7-spu-jobs.md s.2). It also takes the per-SPU counts of SPU reads of the
 * GCM label/report window and the control register (put/get/ref) before and after (runtime patch 7125,
 * g_spu_gcmwin_reads), and counts the waits during which the waited SPU (and any SPU) read them: a job that waits on
 * RSX output has to poll one of them.
 * ASSUMPTION: the handle's SPU index is the SPURS SPU number (SpursKernelContext spuNum, LS 0x1C8), the index patch
 * 7125 counts by while a SPURS policy module runs (the ig jobs run under SPURS, whose contexts all carry spu_id 0).
 * ASSUMPTION: an RSX dependency shows as SPU reads of those windows; a job that reads walker output elsewhere in main
 * memory (a semaphore released to main memory, a surface write-back) is not seen.
 * The same line carries the label-0x48 inject-at-GET spin of the frame end func_00690F38: after the M2MF copy-queue
 * inject (SEMAPHORE_OFFSET 0x480 / RELEASE 1 at GET, put moved @0x6916FC) it polls label 0x48 with usleep(30) at
 * @0x69173C, whose lr is the last call's return address 0x6916D4 (func_0073CB24 @0x6916D0); and the label-0x41 wait
 * func_00690D2C(0x41) at lr 0x69108C. Both from rsx_perf_gcm_wait_site_total (runtime patch 7125), so they need
 * RSX_PERF=1 (the level sweep's default diagnostics). ASSUMPTION: func_0073CB24 leaves lr at its return address (the
 * lifted code restores lr on return).
 * Line: [jobwait] qpc=S (host clock, not the [perf] t=) calls N waited W ms M | spin48 n/ms | wait41 n/ms | gcmrd lbl L ctl C | top:
 * then per caller (top 6 by wait time) "lr 006A6484 IndexTrim spu2+3+4 q0 n 30 ms 391.0 max 41.20 rd 0/0" (queue 1
 * adds "ent EA:w0.w1.w2.w3", its entry's first 16 bytes raw, as before): the caller,
 * the last waited entry's job name ("?" when the pointer leads to no printable string), the SPUs it waited on, the
 * queue, waits that were not done on entry, total and longest wait in ms, rd-own/rd-any; "| dropped N" when more
 * than 512 callers waited in the second.
 *
 * RC_IGJOB_PROF=1 (fps plan S7 fix #3, diagnostic, default off; 2026-11-25): per-job SPU time at the ig kernel's job
 * call. Armed at the first job wait: it sets the runtime's framed-call hook (patch 7128, g_rc_spu_bisl_hook), which
 * opens at the kernel's `bisl $r0,$r13` @0x3F8F0 (image 51, return 0x3F8F4) with the job's code EA and name pointer
 * from its entry at LS 0x3FA30/0x3FA34, and closes when control is back at 0x3F8F4 at the same host depth. Host QPC
 * time of the whole call (the job's own SPU work plus any wait inside it). The SPU is the SPURS SPU number of the host
 * thread (spu_gcmwin_spurs_spu, patch 7128; spu7 = outside a SPURS run). Once per second, one line per job that ran:
 * "[igjob] qpc=S IndexTrim ea 00CAC780 n 30 ms 391.0 max 41.20 | spu2 10/180.2 spu3 10/110.4 spu4 10/100.4"
 * (calls, total and longest call in ms, then calls/ms per SPU), busiest first, then (2026-12-10, runtime patch 7151's
 * park hook g_rc_spu_park_hook) "| park P cpu C waits K | spu2 p/c ...": the part of the calls' wall time the SPU host
 * thread spent blocked in a channel read (spu_ch_wait: rdch InMbox / SigNotify / EventStat with a mask, the
 * reservation-lost wait included, lockstep token reacquire included), cpu = wall - park (compute, spins, DMA,
 * preemption), the parked reads, and park/cpu per SPU. A persistent server job (igCollBroad, igCollNarrow) parked for
 * work shows its frame time as park. Off: no hook, one cached getenv test per job wait. */
#include "ppu_recomp.h"
#include "ppu_overrides.h"
#include "a4o_jobdiag.h"
#include "a4o_igjobcap.h"   /* RC_SPU_JOBCAP: ig job records for tools/spu/jobreplay (2026-11-25) */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include "win32_compat.h"   /* QueryPerformanceFrequency/Counter of rsx_perf_now off Windows (CLOCK_MONOTONIC ns) */
#endif

extern "C" {
extern uint8_t* vm_base;
extern uint32_t ppu_hle_inject_base;                       /* runtime/memory/vm.h VM_HLE_INJECT_BASE */
extern uint32_t g_spu_gcmwin_base;                         /* runtime/spu/spu_coherency.c, R&C patch 7125 */
extern volatile long long g_spu_gcmwin_reads[8][2];
long long rsx_perf_now(void);   /* libs/video/cellGcmSys.c: QueryPerformanceCounter ticks (win32_compat.h off Windows) */
int rsx_perf_gcm_wait_site_total(unsigned lr, long long* n, long long* ticks);   /* R&C patch 7125 */
struct spu_context;
extern void (*g_rc_spu_bisl_hook)(struct spu_context* ctx, uint32_t return_pc, int phase);   /* runtime patch 7128 */
void rc_spu_bisl_hook_ctx(const struct spu_context* ctx, int32_t* image_id, uint32_t* host_depth, const uint8_t** ls);
int spu_gcmwin_spurs_spu(void);                            /* runtime patch 7128 */
extern void (*g_rc_spu_park_hook)(struct spu_context* ctx, uint32_t channel, int phase);   /* runtime patch 7151 */
}

#ifdef PPU_OVERRIDE_007733F0
namespace {
/* The ticks per second of rsx_perf_now: QueryPerformanceFrequency, from the same API as its counter (Windows QPC; off
 * Windows the win32_compat.h shim, whose counter and frequency are CLOCK_MONOTONIC ns and 1e9). */
double perf_freq()
{
    LARGE_INTEGER f; QueryPerformanceFrequency(&f);
    return (double)f.QuadPart;
}
/* The tables' lock on every platform (non-Windows builds had none before 2026-11-25). */
#ifdef _WIN32
struct JdLock {
    SRWLOCK l = SRWLOCK_INIT;
    void lock() { AcquireSRWLockExclusive(&l); }
    void unlock() { ReleaseSRWLockExclusive(&l); }
};
#else
using JdLock = rcjd::IgPosixLock;
#endif

int jw_on()
{
    static int on = -1;
    if (on < 0) { const char* e = getenv("RC_JOBWAIT_TRACE"); on = (e && *e && *e != '0') ? 1 : 0; }
    return on;
}
uint32_t be32(uint32_t ea) { uint32_t v; memcpy(&v, vm_base + ea, 4); return __builtin_bswap32(v); }

struct jw_t {
    rcjd::JwTab tab;
    uint64_t calls, waited; long long ticks;
    long long t_last; double freq;
    long long s48_n, s48_t, s41_n, s41_t;
    long long rd_lbl, rd_ctl;
} g_jw;
JdLock g_jw_lock;

void jw_reads(long long* lbl, long long* ctl, uint32_t spu, long long* own)
{
    *lbl = *ctl = 0;
    for (int i = 0; i < 8; i++) {
        *lbl += __atomic_load_n(&g_spu_gcmwin_reads[i][0], __ATOMIC_RELAXED);
        *ctl += __atomic_load_n(&g_spu_gcmwin_reads[i][1], __ATOMIC_RELAXED);
    }
    *own = __atomic_load_n(&g_spu_gcmwin_reads[spu & 7u][0], __ATOMIC_RELAXED) +
           __atomic_load_n(&g_spu_gcmwin_reads[spu & 7u][1], __ATOMIC_RELAXED);
}

/* Called with the lock held, at most once per second. */
void jw_report(long long now)
{
    const double ms = 1000.0 / g_jw.freq;
    long long n48, t48, n41, t41;
    rsx_perf_gcm_wait_site_total(0x006916D4u, &n48, &t48);   /* label-0x48 spin in func_00690F38 */
    rsx_perf_gcm_wait_site_total(0x0069108Cu, &n41, &t41);   /* func_00690D2C(0x41) */
    long long lbl, ctl, own;
    jw_reads(&lbl, &ctl, 0, &own);
    char line[2048];
    int o = snprintf(line, sizeof line,
                     "[jobwait] qpc=%.0fs calls %llu waited %llu ms %.1f | spin48 %lld/%.1fms | wait41 %lld/%.1fms"
                     " | gcmrd lbl %lld ctl %lld | top:",
                     (double)now / g_jw.freq, (unsigned long long)g_jw.calls, (unsigned long long)g_jw.waited,
                     g_jw.ticks * ms, n48 - g_jw.s48_n, (t48 - g_jw.s48_t) * ms, n41 - g_jw.s41_n,
                     (t41 - g_jw.s41_t) * ms, lbl - g_jw.rd_lbl, ctl - g_jw.rd_ctl);
    g_jw.s48_n = n48; g_jw.s48_t = t48; g_jw.s41_n = n41; g_jw.s41_t = t41; g_jw.rd_lbl = lbl; g_jw.rd_ctl = ctl;
    o = rcjd::jw_top(&g_jw.tab, vm_base, ms, line, o, (int)sizeof line);
    fprintf(stderr, "%s\n", line);
    g_jw.calls = 0; g_jw.waited = 0; g_jw.ticks = 0;
}

/* RC_IGJOB_PROF (see the top of the file): the runtime's framed-call hook (patch 7128), on the SPU host threads. */
int ig_prof_on()
{
    static int on = -1;
    if (on < 0) { const char* e = getenv("RC_IGJOB_PROF"); on = (e && *e && *e != '0') ? 1 : 0; }
    return on;
}
rcjd::IgShared g_ig;
JdLock g_ig_lock;
thread_local rcjd::IgOpen t_ig_open;
thread_local rcjd::IgTab* t_ig_snap;                        /* a second's table, printed outside the lock (heap) */

void (*g_ig_prev_hook)(struct spu_context*, uint32_t, int);   /* RC_SPU_JOBCAP's hook when it armed first */
void ig_prof_hook(struct spu_context* sctx, uint32_t rp, int phase)
{
    if (g_ig_prev_hook) g_ig_prev_hook(sctx, rp, phase);    /* the two hooks chain in either arming order */
    if (rp != rcjd::IG_JOBCALL_RET) return;                 /* every other framed call and drain: one compare */
    if (phase == 1 && !t_ig_open.open) return;
    int32_t img; uint32_t depth; const uint8_t* ls;
    rc_spu_bisl_hook_ctx(sctx, &img, &depth, &ls);
    img = rc_igjob_code_image_at(sctx, rp - 4);             /* the kernel's resident span (ctx image is -1 in igPm) */
    const long long now = rsx_perf_now();
    if (phase == 0) { rcjd::ig_open(&t_ig_open, img, rp, depth, ls, now); return; }
    const long long dt = rcjd::ig_close(&t_ig_open, rp, depth, now);
    if (dt < 0) return;
    const int spu = spu_gcmwin_spurs_spu();
    static const double freq = perf_freq();
    if (!t_ig_snap) t_ig_snap = new rcjd::IgTab();          /* once per SPU host thread, only with RC_IGJOB_PROF=1 */
    const int r = rcjd::ig_shared_close(&g_ig, &g_ig_lock, freq, t_ig_open.code_ea, t_ig_open.name_ea, spu, dt, now,
                                        t_ig_snap, t_ig_open.park, t_ig_open.waits);
    /* the formatting and the stderr writes run after the lock is released */
    if (r & rcjd::IG_CLOSE_FIRST) {   /* proof that the hook matched the kernel's job call */
        char name[rcjd::NAME_MAX_LEN + 1];
        rcjd::guest_name(vm_base, t_ig_open.name_ea, name, sizeof name);
        fprintf(stderr, "[igjob] first job call: kernel image %d return 0x%05X depth %u spu %d ea %08X %s %.3f ms\n", img,
                rp, depth, spu, t_ig_open.code_ea, name, dt * 1000.0 / freq);
    }
    if (r & rcjd::IG_CLOSE_REPORT) rcjd::ig_report(t_ig_snap, vm_base, (double)now / freq, 1000.0 / freq, stderr);
}
/* Runtime patch 7151: a parked channel read on this SPU host thread; counted only inside an open job call. */
void (*g_ig_prev_park_hook)(struct spu_context*, uint32_t, int);
void ig_park_hook(struct spu_context* sctx, uint32_t ch, int phase)
{
    if (g_ig_prev_park_hook) g_ig_prev_park_hook(sctx, ch, phase);
    if (t_ig_open.open) rcjd::ig_park(&t_ig_open, phase, rsx_perf_now());
}
void ig_prof_arm()
{
    static int armed = 0;
    if (armed) return;
    armed = 1;
    g_ig_prev_hook = g_rc_spu_bisl_hook;
    g_rc_spu_bisl_hook = ig_prof_hook;
    g_ig_prev_park_hook = g_rc_spu_park_hook;
    g_rc_spu_park_hook = ig_park_hook;
    fprintf(stderr, "[igjob] RC_IGJOB_PROF armed: kernel image %u job call return 0x%05X (runtime patch 7128 hook, "
            "7151 park hook)\n",
            (unsigned)rcjd::IG_KERNEL_IMAGE, (unsigned)rcjd::IG_JOBCALL_RET);
}
}   // namespace

/* @0x007733F0  ig job-completion wait (wrapper; the lifted body does the wait) */
void func_007733F0(ppu_context* ctx)
{
    if (__builtin_expect(ig_prof_on() > 0, 0) && vm_base) ig_prof_arm();
    (void)rc_igjobcap_arm();                               /* RC_SPU_JOBCAP: reads the env once, then one cached test */
    if (!jw_on() || !vm_base) { func_007733F0__lifted(ctx); return; }
    if (!g_spu_gcmwin_base) g_spu_gcmwin_base = ppu_hle_inject_base;   /* arm the SPU-side counts (patch 7125) */
    const uint32_t lr = (uint32_t)ctx->lr;                 /* the caller: the lifted call site set it */
    const uint32_t hea = (uint32_t)ctx->gpr[3];
    const uint64_t h = ((uint64_t)be32(hea) << 32) | be32(hea + 4);
    const uint32_t q = (uint32_t)(h >> 13) & 1u, spu_ix = (uint32_t)(h >> 10) & 7u, slot = (uint32_t)h & 0x3FFu;
    const uint32_t name_ea = h ? be32(rcjd::entry_ea(q, spu_ix, slot) + 0x34u) : 0;   /* the entry's job name */
    long long lbl0, ctrl_before, own0, lbl1, ctrl_after, own1;
    jw_reads(&lbl0, &ctrl_before, spu_ix, &own0);
    const long long t0 = rsx_perf_now();
    func_007733F0__lifted(ctx);
    const long long t1 = rsx_perf_now();
    jw_reads(&lbl1, &ctrl_after, spu_ix, &own1);
    const long long dt = t1 - t0;
    g_jw_lock.lock();
    if (!g_jw.freq) { g_jw.freq = perf_freq(); g_jw.t_last = t1; }
    g_jw.calls++;
    if (h) {   /* a zero handle returns at once (@0x773448) */
        const int waited = dt > (long long)(g_jw.freq / 100000.0);   /* > 10 us: the handle was not done on entry */
        g_jw.waited += (uint64_t)waited; g_jw.ticks += dt;
        rcjd::jw_note(&g_jw.tab, lr, q, spu_ix, slot, name_ea, dt, waited, own1 != own0,
                      lbl1 != lbl0 || ctrl_after != ctrl_before);
    }
    if (t1 - g_jw.t_last >= (long long)g_jw.freq) { jw_report(t1); g_jw.t_last = t1; }
    g_jw_lock.unlock();
}
#endif
