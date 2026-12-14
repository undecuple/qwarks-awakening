/* Host test of runtime patch 7151 (g_rc_spu_park_hook in spu_ch_wait) with RC_IGJOB_PROF's park accumulator
 * (port/rc/a4o/a4o_jobdiag.h ig_open / ig_park / ig_close), end to end on the real patched spu_channels.c
 * (spu_park_hook_rt.c). This thread plays the SPU host thread inside a job call; another thread is the PPU that posts
 * the mailbox word. Run by run_spu_park_hook_test.sh. */
#include "a4o_jobdiag.h"
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

extern "C" {
void rt_setup(void (*hook)(void* ctx, uint32_t channel, int phase));
void* rt_ctx(void);
uint32_t rt_read_inmbox(void);
void rt_post_inmbox(uint32_t v);
uint32_t rt_inmbox_count(void);
uint32_t rt_read_evstat_unmasked(void);
uint32_t rt_ch_inmbox(void);
}

static int g_fail;
#define CHECK(c, ...) do { if (!(c)) { g_fail = 1; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
                                      fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

static long long now_ns()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}
static void busy_ms(double ms)   /* host compute: a spin on the clock, never a block */
{
    const long long end = now_ns() + (long long)(ms * 1e6);
    while (now_ns() < end) { }
}

/* The hook as the A4O glue installs it (ig_park_hook), plus a record of every call. */
static rcjd::IgOpen g_open;
static int g_calls[2];
static uint32_t g_last_ch;
static void* g_last_ctx;
static void park_hook(void* ctx, uint32_t ch, int phase)
{
    g_calls[phase & 1]++;
    g_last_ch = ch; g_last_ctx = ctx;
    rcjd::ig_park(&g_open, phase, now_ns());
}
static void reset_calls() { g_calls[0] = g_calls[1] = 0; g_last_ch = 0xFFFFFFFFu; g_last_ctx = 0; }

/* The PPU side: waits until the SPU thread is about to read, then posts after delay_ms. */
static volatile int g_about_to_read;
static double g_delay_ms;
static void* poster(void*)
{
    while (!__atomic_load_n(&g_about_to_read, __ATOMIC_SEQ_CST)) { }
    struct timespec d = {0, (long)(g_delay_ms * 1e6)};
    nanosleep(&d, 0);
    rt_post_inmbox(0xC0FFEE01u);
    return 0;
}

/* One job call: busy pre_ms, a blocking mailbox read whose word arrives delay_ms later (or is already there when
 * delay_ms < 0), busy post_ms. Returns the call's wall time in ns; park and waits from the accumulator. */
static long long job_call(double pre_ms, double delay_ms, double post_ms, long long* park, uint32_t* waits)
{
    static uint8_t ls[0x40000];
    memset(&g_open, 0, sizeof g_open);
    CHECK(rcjd::ig_open(&g_open, 51, rcjd::IG_JOBCALL_RET, 4, ls, now_ns()), "job did not open");
    busy_ms(pre_ms);
    pthread_t t;
    if (delay_ms >= 0) {
        g_delay_ms = delay_ms;
        __atomic_store_n(&g_about_to_read, 0, __ATOMIC_SEQ_CST);
        pthread_create(&t, 0, poster, 0);
        __atomic_store_n(&g_about_to_read, 1, __ATOMIC_SEQ_CST);
    } else {
        rt_post_inmbox(0xC0FFEE01u);   /* input already there: the read must not park */
    }
    const uint32_t v = rt_read_inmbox();
    CHECK(v == 0xC0FFEE01u, "mailbox word %08X", v);
    if (delay_ms >= 0) pthread_join(t, 0);
    busy_ms(post_ms);
    const long long dt = rcjd::ig_close(&g_open, rcjd::IG_JOBCALL_RET, 4, now_ns());
    *park = g_open.park; *waits = g_open.waits;
    return dt;
}

int main()
{
    const double ms = 1e-6;   /* ms per ns tick */
    rt_setup(park_hook);
    static rcjd::IgTab tab;

    /* 1. A job that parks ~30 ms in a real blocking rdch (posted from another thread) between 10 + 5 ms of compute:
     *    one phase 0/1 pair on SPU_RdInMbox; park ~30 ms, cpu ~15 ms (wall - park). Upper bounds allow the runtime's
     *    10 ms re-poll and a loaded host. */
    reset_calls();
    long long park; uint32_t waits;
    long long dt = job_call(10, 30, 5, &park, &waits);
    printf("parking job: wall %.2f ms park %.2f cpu %.2f waits %u (hook %d/%d)\n", dt * ms, park * ms, (dt - park) * ms,
           waits, g_calls[0], g_calls[1]);
    CHECK(g_calls[0] == 1 && g_calls[1] == 1, "hook calls %d/%d", g_calls[0], g_calls[1]);
    CHECK(g_last_ch == rt_ch_inmbox() && g_last_ctx == rt_ctx(), "hook channel %u ctx %p", g_last_ch, g_last_ctx);
    CHECK(waits == 1, "waits %u", waits);
    CHECK(park * ms >= 28.0 && park * ms <= 60.0, "park %.2f ms, want ~30", park * ms);
    CHECK((dt - park) * ms >= 14.5 && (dt - park) * ms <= 40.0, "cpu %.2f ms, want ~15", (dt - park) * ms);
    rcjd::ig_note(&tab, 0x00C10000u, 0, 0, dt, park, waits);

    /* 2. A job whose read finds its input: no park, no hook call; cpu = wall. */
    reset_calls();
    dt = job_call(8, -1, 0, &park, &waits);
    printf("non-parking job: wall %.2f ms park %.2f waits %u (hook %d/%d)\n", dt * ms, park * ms, waits, g_calls[0],
           g_calls[1]);
    CHECK(g_calls[0] == 0 && g_calls[1] == 0, "hook called for a read with input: %d/%d", g_calls[0], g_calls[1]);
    CHECK(park == 0 && waits == 0 && dt * ms >= 7.5, "park %lld waits %u wall %.2f", park, waits, dt * ms);
    rcjd::ig_note(&tab, 0x00C20000u, 0, 1, dt, park, waits);

    /* 3. RdEventStat with the event mask 0 returns at once: no hook call. */
    reset_calls();
    (void)rt_read_evstat_unmasked();
    CHECK(g_calls[0] == 0 && g_calls[1] == 0, "unmasked RdEventStat called the hook");

    /* 4. A park outside an open job call: the hook runs, nothing is counted. */
    reset_calls();
    memset(&g_open, 0, sizeof g_open);
    g_delay_ms = 5; __atomic_store_n(&g_about_to_read, 1, __ATOMIC_SEQ_CST);
    pthread_t t; pthread_create(&t, 0, poster, 0);
    (void)rt_read_inmbox();
    pthread_join(t, 0);
    CHECK(g_calls[0] == 1 && g_calls[1] == 1 && g_open.park == 0 && g_open.waits == 0, "park outside a job counted");

    /* 5. Hook off (null): the blocking read still completes and nothing is called. */
    rt_setup(0);
    reset_calls();
    __atomic_store_n(&g_about_to_read, 0, __ATOMIC_SEQ_CST);
    g_delay_ms = 5;
    pthread_create(&t, 0, poster, 0);
    __atomic_store_n(&g_about_to_read, 1, __ATOMIC_SEQ_CST);
    CHECK(rt_read_inmbox() == 0xC0FFEE01u, "read with the hook off");
    pthread_join(t, 0);
    CHECK(g_calls[0] == 0 && g_calls[1] == 0, "null hook called");
    CHECK(rt_inmbox_count() == 0, "mailbox left %u", rt_inmbox_count());

    /* The report line of the two jobs: park and cpu per job and per SPU. */
    FILE* f = tmpfile();
    CHECK(rcjd::ig_report(&tab, 0, 1.0, ms, f) == 2, "two lines");
    rewind(f);
    char got[2048] = {0};
    size_t nr = fread(got, 1, sizeof got - 1, f); got[nr] = 0;
    fclose(f);
    fputs(got, stdout);
    CHECK(strstr(got, "waits 1 | spu0 ") && strstr(got, "park 0.0 cpu ") && strstr(got, "waits 0 | spu1 0.0/"),
          "report:\n%s", got);

    if (g_fail) return 1;
    printf("PASS test_spu_park_hook: real spu_ch_wait parks call the 7151 hook once per blocked read (phase 0/1, "
           "channel, ctx), a job parking ~30 ms reports park ~30 and cpu ~wall-30, reads with input or no event mask "
           "call nothing, parks outside a job are not counted, a null hook is off\n");
    return 0;
}
