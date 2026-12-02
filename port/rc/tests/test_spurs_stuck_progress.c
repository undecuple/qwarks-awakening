/* Host test for patch 7131 (the SPURS stuck watcher decides "stuck" by lack of progress, and its sampling does not hold
 * up its own loop). Unity build of the patched libs/spurs/cellSpurs.c; the REAL watcher thread (spurs_watch_thread)
 * runs on synthetic SPURS state: four instances, runs in progress, and policy-module lane contexts set up as the logs
 * show them. No game data. Run with port/rc/tests/run_spurs_stuck_progress_test.sh.
 *
 * Expected (SPURS_STUCK_MS=300, every run started 10 s ago, a 1.5 s window):
 *   "ig"    kt0-4 wid 2: five lanes parked in rdch SPU_RdEventStat on their own lock line, no event, line unchanged, no
 *           job open (the ig job kernel's idle at pc 0x3F750)                        -> NOT reported
 *   "wake"  kt0 wid 3: a lane parked on EventStat with its event already raised (a wake that never came) -> reported
 *           kt1 wid 6: a lane running and completing parked reads every 5 ms (busy, progressing)      -> NOT reported
 *           kt2 wid 7: a lane parked on a lock line that changed since its GETLLAR (lost reservation not seen)
 *                                                                                     -> reported
 *   "audio" kt0 wid 4: the WWS MachStat trap: lane stopped at `stop 0` pc 0x1714, status 0x2 (negative control 1)
 *                                                                                     -> reported
 *   "lock"  kt0-1 wid 5: the A4O ig lock-bit stall: two job lanes in GETLLAR waits (pc 0x00890 / 0x0F8A0) inside an
 *           open job call (call_frame), line unchanged (negative control 2)          -> reported
 *           kt2-4 wid 5: the other ig lanes idle at 0x3F750                           -> NOT reported
 *   watcher: one pass every ~50 ms; the largest gap between two passes (g_kz3_stall_scan calls) < 250 ms.
 * Both directions are checked, so a watcher that reports every long run (the old rule) fails and one that reports
 * nothing fails too. */
#include "libs/spurs/cellSpurs.c"
#include "rc_vm_stubs.h"
#include <pthread.h>
#include <stdatomic.h>
#include <unistd.h>
#include <fcntl.h>
#if __has_include("spu_wait_state.h")
#define HAVE_7131 1
#endif
int (*g_kz3_spurs_switch_wanted)(uint32_t, uint32_t, uint64_t);
int (*g_kz3_spurs_kpoll)(uint32_t, uint32_t, uint32_t, uint32_t*);

/* The policy-module context table of runtime/spu/spurs_policy.c, filled by the test. */
static spu_context* s_ctx[16][6];
void* spu_pm_ctx_peek(uint32_t wid, uint32_t spu_num) { return (wid < 16 && spu_num < 6) ? s_ctx[wid][spu_num] : NULL; }
uint32_t spu_pm_ctx_pc(void* p) { return p ? (((spu_context*)p)->pc & SPU_LS_MASK) : 0; }
void spu_pm_ctx_describe(void* p, char* out, int n)
{
    const spu_context* c = p;
    snprintf(out, n, "pc=0x%05X status=0x%X evstat=0x%X", c->pc & SPU_LS_MASK, c->status, c->event_status);
}
void spu_pm_ctx_describe_resv(void* p, char* out, int n)
{
    const spu_context* c = p;
    snprintf(out, n, "resv=%d@0x%08X evmask=0x%X", c->resv_valid, c->resv_ea, c->event_mask);
}

static spu_context* lane(uint32_t wid, uint32_t sn, uint32_t pc, uint32_t status)
{
    spu_context* c = calloc(1, sizeof *c);
    assert(c);
    c->pc = pc;
    c->status = status;
    s_ctx[wid][sn] = c;
    return c;
}
/* Parked in rdch SPU_RdEventStat (lock-line-lost) with a reservation on line ea, like the ig kernel's idle. */
static spu_context* parked_lr(uint32_t wid, uint32_t sn, uint32_t pc, uint32_t ea)
{
    spu_context* c = lane(wid, sn, pc, SPU_STATUS_WAITING_CHANNEL);
    c->event_mask = 0x400;
    c->resv_valid = 1;
    c->resv_ea = ea;
    memcpy(c->resv_line, vm_base + ea, 128);
#ifdef HAVE_7131
    c->ch_wait_ch = SPU_RdEventStat;
#endif
    return c;
}

static void inst(int j, u32 ea, const char* prefix, int nkt, u32 wid, u64 t0)
{
    s_inst[j].ea = ea;
    s_inst[j].nspus = 5;
    s_inst[j].nthreads = nkt;
    snprintf(s_inst[j].prefix, sizeof s_inst[j].prefix, "%s", prefix);
    for (int kt = 0; kt < nkt; kt++) { s_run_wid[j][kt] = wid; s_run_t0[j][kt] = t0; }
}

/* Watcher passes (patch 1081's per-pass hook). */
static u64 s_pass_t[4096];
static atomic_int s_passes;
static void on_pass(unsigned long long now_ms)
{
    const int n = atomic_fetch_add(&s_passes, 1);
    if (n < 4096) s_pass_t[n] = now_ms;
}

static atomic_int s_stop;
static void* busy_main(void* arg)   /* the progressing lane: runs, parks, gets its input, every 5 ms */
{
    spu_context* c = arg;
    while (!atomic_load(&s_stop)) {
        c->pc = 0x2000 + (c->pc + 4) % 0x100;
#ifdef HAVE_7131
        __atomic_store_n(&c->ch_wake_n, c->ch_wake_n + 1, __ATOMIC_RELAXED);
#endif
        usleep(5000);
    }
    return NULL;
}
static void* watch_main(void* arg) { (void)arg; spurs_watch_thread(NULL); return NULL; }

static int fails;
static void check(const char* what, int ok)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) fails++;
}
static int reported(const char* log, const char* prefix, int kt)
{
    char key[96];
    snprintf(key, sizeof key, "[spurs-stuck] \"%s\" kernel thread %d ", prefix, kt);
    return strstr(log, key) != NULL;
}

int main(void)
{
    ppu_vm_size = 0x100000;
    vm_base = calloc(1, ppu_vm_size);
    assert(vm_base);
    setenv("SPURS_STUCK_MS", "300", 1);
    unsetenv("KZ3_SPURS_KERNEL");   /* the per-SPU kernel (patch 1074 default): lane kt runs on kernel thread kt */
    for (u32 a = 0x20000; a < 0x22000; a += 4) vm_write32(a, 0xC0DE0000u | a);   /* lock lines with content */

    const u64 t0 = GetTickCount64() - 10000;   /* every run started 10 s ago */
    inst(0, 0x10000, "ig", 5, 2, t0);
    for (u32 sn = 0; sn < 5; sn++) parked_lr(2, sn, 0x3F750, 0x20880 + 0x80 * sn);

    inst(1, 0x11000, "wake", 3, 3, t0);
    s_run_wid[1][1] = 6; s_run_wid[1][2] = 7;
    { spu_context* c = parked_lr(3, 0, 0x3F750, 0x21000); c->event_status = 0x400; }   /* event raised, no wake */
    spu_context* busy = lane(6, 1, 0x2000, SPU_STATUS_RUNNING);
    parked_lr(7, 2, 0x3F750, 0x21100);
    vm_write32(0x21100, 0x12345678);   /* the line changed after the GETLLAR snapshot */

    inst(2, 0x12000, "audio", 1, 4, t0);
    lane(4, 0, 0x1714, SPU_STATUS_STOPPED_BY_STOP);   /* rdch SPU_RdMachStat; andi 1; brnz 0x1714 -> stop 0 */

    inst(3, 0x13000, "lock", 5, 5, t0);
    static int frame;   /* an open framed job call (patch 7099): the lanes are inside a job */
    { spu_context* c = parked_lr(5, 0, 0x00890, 0x21800); c->call_frame = &frame; c->host_depth = 2; }
    { spu_context* c = parked_lr(5, 1, 0x0F8A0, 0x21800); c->call_frame = &frame; c->host_depth = 2; }
    for (u32 sn = 2; sn < 5; sn++) parked_lr(5, sn, 0x3F750, 0x21880 + 0x80 * sn);

    /* stderr (the watcher's reports) into a file */
    char path[] = "/tmp/rc_stuck_XXXXXX";
    const int fd = mkstemp(path);
    assert(fd >= 0);
    fflush(stderr);
    const int saved = dup(2);
    dup2(fd, 2);

    g_kz3_stall_scan = on_pass;
    pthread_t tb, tw;
    assert(!pthread_create(&tb, NULL, busy_main, busy));
    assert(!pthread_create(&tw, NULL, watch_main, NULL));
    usleep(1500 * 1000);
    const int passes = atomic_load(&s_passes);
    atomic_store(&s_stop, 1);
    pthread_join(tb, NULL);

    fflush(stderr);
    dup2(saved, 2);
    static char log[1 << 20];
    const ssize_t n = pread(fd, log, sizeof log - 1, 0);
    log[n > 0 ? n : 0] = 0;
    close(fd);
    unlink(path);

    check("ig: five idle kernel lanes (parked, no input, no job) are not reported",
          !reported(log, "ig", 0) && !reported(log, "ig", 1) && !reported(log, "ig", 2) && !reported(log, "ig", 3) &&
          !reported(log, "ig", 4));
    check("wake kt0: a parked lane whose event is already raised (missed wake) is reported", reported(log, "wake", 0));
    check("wake kt1: a busy lane completing parked reads is not reported", !reported(log, "wake", 1));
    check("wake kt2: a parked lane whose reserved line changed (lost reservation unseen) is reported",
          reported(log, "wake", 2));
    check("audio kt0 (negative control 1): the MachStat stop-0 trap at 0x1714 is reported", reported(log, "audio", 0));
    check("lock kt0/kt1 (negative control 2): the ig lock-bit wait inside a job is reported",
          reported(log, "lock", 0) && reported(log, "lock", 1));
    check("lock kt2-4: the idle ig lanes next to it are not reported",
          !reported(log, "lock", 2) && !reported(log, "lock", 3) && !reported(log, "lock", 4));
    u64 gap = 0;
    for (int i = 1; i < passes && i < 4096; i++) if (s_pass_t[i] - s_pass_t[i - 1] > gap) gap = s_pass_t[i] - s_pass_t[i - 1];
    if (passes < 2) gap = 1500;
    printf("     watcher passes in 1.5 s: %d, largest gap %llu ms\n", passes, (unsigned long long)gap);
    check("watcher: sampling does not hold up the loop (largest pass gap < 250 ms, >= 10 passes)", passes >= 10 && gap < 250);
    if (fails) {
        printf("---- watcher output ----\n%s------------------------\n", log);
        printf("FAIL: %d check(s)\n", fails);
        fflush(stdout);
        _exit(1);
    }
    /* one report line, as the log shows it */
    const char* l = strstr(log, "[spurs-stuck] \"audio\"");
    if (l) { const char* e = strchr(l, '\n'); printf("     e.g. %.*s\n", e ? (int)(e - l) : 200, l); }
    puts("PASS test_spurs_stuck_progress");
    fflush(stdout);
    _exit(0);   /* the watcher thread never returns */
}
