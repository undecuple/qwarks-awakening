/* Host test of port/rc/a4o/a4o_jobdiag.h (RC_JOBWAIT_TRACE keyed by caller, RC_IGJOB_PROF per-job time); run by
 * run_a4o_jobdiag_test.sh. Guest memory is a calloc'd 256 MB buffer (pages stay untouched but for the strings). */
#include "a4o_jobdiag.h"
#include "a4o_igjobcap.h"   /* rc_igjob_span_image: the hooks' kernel match (rc_igjob_code_image_at) */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail;
#define CHECK(c, ...) do { if (!(c)) { g_fail = 1; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
                                      fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

/* RC_IGJOB_PROF shared table hammered from several threads through the non-Windows lock (rcjd::IgPosixLock), as the
 * SPU host threads of a Linux build would: every call must be counted once (in a second's snapshot or in the table
 * left at the end), no table may pass IG_JOBS, and the reports must come out. 200 distinct jobs, so the 128-job limit
 * and its dropped count are raced too. Without the lock, increments are lost and nj overruns the table. */
enum { HAM_THREADS = 8, HAM_CALLS = 200000, HAM_JOBS = 200 };
static rcjd::IgShared g_ham;
static rcjd::IgPosixLock g_ham_lock;
static long long g_ham_clock;
struct HamOut { unsigned long long noted, reports, firsts, over; };
static void* ham_thread(void* arg)
{
    HamOut* out = (HamOut*)arg;
    rcjd::IgTab* snap = new rcjd::IgTab();
    for (unsigned i = 0; i < HAM_CALLS; i++) {
        const long long now = __atomic_add_fetch(&g_ham_clock, 1, __ATOMIC_RELAXED);
        const uint32_t job = (uint32_t)((i * 7u + (unsigned)(uintptr_t)(out)) % HAM_JOBS);
        const int r = rcjd::ig_shared_close(&g_ham, &g_ham_lock, 5000.0, 0x00C00000u + job * 0x100u, 0, (int)(i & 7u),
                                            1, now, snap);
        if (r & rcjd::IG_CLOSE_FIRST) out->firsts++;
        if (r & rcjd::IG_CLOSE_REPORT) {   /* outside the lock, as the hook prints */
            out->reports++;
            if (snap->nj > rcjd::IG_JOBS) out->over++;
            for (uint32_t k = 0; k < snap->nj && k < rcjd::IG_JOBS; k++) out->noted += snap->j[k].n;
            out->noted += snap->dropped;
        }
    }
    delete snap;
    return 0;
}

static void put_be32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }

int main()
{
    using namespace rcjd;
    uint8_t* mem = (uint8_t*)calloc(1, GUEST_STR_HI);
    if (!mem) { fprintf(stderr, "no memory\n"); return 2; }
    strcpy((char*)mem + 0xE01000, "IndexTrim");
    strcpy((char*)mem + 0xE01100, "igAnim");
    memcpy(mem + 0xE01200, "bad\x01name", 9);
    memset(mem + 0xE01300, 'A', 64);   /* unterminated within NAME_MAX_LEN */

    /* entry addresses (s7-spu-jobs.md s.2) */
    CHECK(entry_ea(0, 2, 3) == 0xFF5780u + 0x80u + 2 * 0x2000u + 3 * 0x40u, "q0 entry %08X", entry_ea(0, 2, 3));
    CHECK(entry_ea(0, 2, 131) == entry_ea(0, 2, 3), "q0 slot wraps at 128");
    CHECK(entry_ea(1, 4, 5) == 0xFF5780u + 0xA5D0u + 4 * 0x200u + 5 * 0x40u, "q1 entry %08X", entry_ea(1, 4, 5));

    /* names */
    char nm[NAME_MAX_LEN + 1];
    CHECK(guest_name(mem, 0xE01000, nm, sizeof nm) == 1 && !strcmp(nm, "IndexTrim"), "name '%s'", nm);
    CHECK(guest_name(mem, 0xE01200, nm, sizeof nm) == 0 && !strcmp(nm, "?"), "non-printable '%s'", nm);
    CHECK(guest_name(mem, 0xE01300, nm, sizeof nm) == 0 && !strcmp(nm, "?"), "unterminated '%s'", nm);
    CHECK(guest_name(mem, 0x100, nm, sizeof nm) == 0 && !strcmp(nm, "?"), "low pointer '%s'", nm);
    CHECK(guest_name(mem, GUEST_STR_HI - 8, nm, sizeof nm) == 0, "high pointer");
    CHECK(guest_name(mem, 0xE01500, nm, sizeof nm) == 0, "empty string");

    /* jobwait by caller: 600 callers -> 512 rows, 88 waits dropped */
    static JwTab jw;
    for (uint32_t i = 0; i < 600; i++) jw_note(&jw, 0x00700000u + i * 4u, 0, i & 7u, i & 127u, 0, 10, 1, 0, 0);
    CHECK(jw.nk == JW_KEYS && JW_KEYS == 512, "rows %u", jw.nk);
    CHECK(jw.dropped == 88, "dropped %llu", (unsigned long long)jw.dropped);
    char line[4096];
    int o = jw_top(&jw, mem, 1.0, line, snprintf(line, sizeof line, "[jobwait] top:"), (int)sizeof line);
    CHECK(o > 0 && strstr(line, "| dropped 88"), "dropped item: %s", line);
    CHECK(jw.nk == 0 && jw.dropped == 0, "cleared after the report");
    /* the IndexTrim sync waits on pieces on SPU 2, 3, 4; another caller waits less; a queue-1 caller */
    put_be32(mem + entry_ea(0, 2, 3) + 0x34, 0xE01000);
    jw_note(&jw, 0x006A6484u, 0, 2, 3, 0xE01000, 40, 1, 0, 0);
    jw_note(&jw, 0x006A6484u, 0, 3, 3, 0xE01000, 20, 1, 1, 1);
    jw_note(&jw, 0x006A6484u, 0, 4, 3, 0xE01000, 10, 0, 1, 1);
    jw_note(&jw, 0x0061AE80u, 0, 2, 9, 0xE01100, 15, 1, 0, 0);
    put_be32(mem + entry_ea(1, 1, 2), 0x11223344u);
    jw_note(&jw, 0x0075627Cu, 1, 1, 2, 0, 5, 1, 0, 0);
    o = jw_top(&jw, mem, 1.0, line, snprintf(line, sizeof line, "[jobwait] top:"), (int)sizeof line);
    const char* want = "[jobwait] top: lr 006A6484 IndexTrim spu2+3+4 q0 n 2 ms 70.0 max 40.00 rd 1/1"
                       " lr 0061AE80 igAnim spu2 q0 n 1 ms 15.0 max 15.00 rd 0/0"
                       " lr 0075627C ? spu1 q1 n 1 ms 5.0 max 5.00 rd 0/0 ent 00FFFFD0:11223344.00000000.00000000.00000000";
    CHECK(!strcmp(line, want), "line\n got  %s\n want %s", line, want);

    /* igjob: open/close at the kernel's job call */
    static uint8_t ls[0x40000];
    put_be32(ls + IG_HDR_LS + 0x30, 0x00CAC780u);
    put_be32(ls + IG_HDR_LS + 0x34, 0xE01000u);
    IgOpen op; memset(&op, 0, sizeof op);
    CHECK(!ig_open(&op, 50, IG_JOBCALL_RET, 7, ls, 100), "other image opens");
    CHECK(!ig_open(&op, 51, 0x3F940, 7, ls, 100), "other return pc opens");
    CHECK(ig_open(&op, 51, IG_JOBCALL_RET, 7, ls, 100) && op.code_ea == 0x00CAC780u && op.name_ea == 0xE01000u,
          "open: code %08X name %08X", op.code_ea, op.name_ea);
    CHECK(ig_close(&op, IG_JOBCALL_RET, 9, 150) == -1, "a nested drain at another depth closes");
    CHECK(ig_close(&op, 0x00400, 7, 150) == -1, "another bracket's drain closes");
    CHECK(ig_close(&op, IG_JOBCALL_RET, 7, 160) == 60, "close dt");
    CHECK(ig_close(&op, IG_JOBCALL_RET, 7, 170) == -1, "closed twice");

    /* igjob as in the game: the kernel is a resident code span (image 51, LS 0x3F580 + 0x480, patches 7038/7039) of
     * the igPm policy context, whose ctx->image_id is -1 (patch 7034). ig_prof_hook takes the image from the span
     * holding the call site (rc_igjob_code_image_at(ctx, rp - 4) = this lookup over ctx->resident_code[]). */
    {
        struct rc_code_span sp[4] = {{0x00100u, 0x2000u, 63}, {0x3F580u, 0x480u, 51}, {0, 0, 0}, {0, 0, 0}};
        int img = rc_igjob_span_image(sp, 4, IG_JOBCALL_RET - 4, -1);
        memset(&op, 0, sizeof op);
        CHECK(img == 51 && ig_open(&op, img, IG_JOBCALL_RET, 7, ls, 200) && ig_close(&op, IG_JOBCALL_RET, 7, 230) == 30,
              "ctx image -1, kernel span 51 at the call site: image %d, not opened", img);
        sp[1].image_id = 50;                                  /* another image owns the span: rejected */
        img = rc_igjob_span_image(sp, 4, IG_JOBCALL_RET - 4, -1);
        memset(&op, 0, sizeof op);
        CHECK(img == 50 && !ig_open(&op, img, IG_JOBCALL_RET, 7, ls, 200), "span owner 50 opens (image %d)", img);
        sp[1].image_id = 51; sp[1].size = 0x300;              /* the span ends before the call site: ctx image -1 */
        img = rc_igjob_span_image(sp, 4, IG_JOBCALL_RET - 4, -1);
        CHECK(img == -1 && !ig_open(&op, img, IG_JOBCALL_RET, 7, ls, 200), "call site outside the span opens (%d)", img);
        CHECK(rc_igjob_span_image(sp, 0, IG_JOBCALL_RET - 4, 51) == 51, "no span: the context image is kept");
    }

    /* per-job table and report */
    static IgTab ig;
    ig_note(&ig, 0x00CAC780u, 0xE01000, 2, 1000);
    ig_note(&ig, 0x00CAC780u, 0xE01000, 3, 2000);
    ig_note(&ig, 0x00CAC780u, 0xE01000, 4, 3000);
    ig_note(&ig, 0x00D51C80u, 0xE01100, 2, 500);
    ig_note(&ig, 0x00D0E180u, 0x0, -1, 100);
    FILE* f = tmpfile();
    CHECK(ig_report(&ig, mem, 5.0, 0.001, f) == 3, "three lines");
    rewind(f);
    char got[2048] = {0};
    size_t nr = fread(got, 1, sizeof got - 1, f); got[nr] = 0;
    fclose(f);
    const char* want_ig = "[igjob] qpc=5s IndexTrim ea 00CAC780 n 3 ms 6.0 max 3.00 | spu2 1/1.0 spu3 1/2.0 spu4 1/3.0"
                          " | park 0.0 cpu 6.0 waits 0 | spu2 0.0/1.0 spu3 0.0/2.0 spu4 0.0/3.0\n"
                          "[igjob] qpc=5s igAnim ea 00D51C80 n 1 ms 0.5 max 0.50 | spu2 1/0.5"
                          " | park 0.0 cpu 0.5 waits 0 | spu2 0.0/0.5\n"
                          "[igjob] qpc=5s ? ea 00D0E180 n 1 ms 0.1 max 0.10 | spu7 1/0.1"
                          " | park 0.0 cpu 0.1 waits 0 | spu7 0.0/0.1\n";
    CHECK(!strcmp(got, want_ig), "report\n got:\n%s want:\n%s", got, want_ig);
    f = tmpfile();
    CHECK(ig_report(&ig, mem, 6.0, 0.001, f) == 0, "the table is cleared after a report");
    fclose(f);

    /* park / cpu (runtime patch 7151's hook through ig_park), on a tick clock (1 tick = 1 us here):
     * a persistent server job open 1000 ticks that parks 300 + 600 (two parked reads) reports park 900, cpu 100;
     * a job that never parks reports park 0, cpu = wall; parks outside an open call and a phase 1 without its phase 0
     * are not counted; a call closed while parked counts the park up to the close. */
    {
        IgOpen p; memset(&p, 0, sizeof p);
        CHECK(!ig_park(&p, 0, 10) && !ig_park(&p, 1, 50) && p.park == 0 && p.waits == 0, "park outside a job counted");
        CHECK(ig_open(&p, 51, IG_JOBCALL_RET, 7, ls, 1000), "open");
        CHECK(!ig_park(&p, 1, 1010) && p.park == 0, "phase 1 without phase 0 counted");
        ig_park(&p, 0, 1050); CHECK(ig_park(&p, 1, 1350) == 1, "park closed");
        ig_park(&p, 0, 1380); ig_park(&p, 1, 1980);
        const long long dt = ig_close(&p, IG_JOBCALL_RET, 7, 2000);
        CHECK(dt == 1000 && p.park == 900 && p.waits == 2, "server job: dt %lld park %lld waits %u", dt, p.park, p.waits);
        ig_note(&ig, 0x00D00000u, 0xE01000, 0, dt, p.park, p.waits);
        ig_note(&ig, 0x00D00000u, 0xE01000, 0, dt, p.park, p.waits);   /* a second frame on spu0 */
        CHECK(ig_open(&p, 51, IG_JOBCALL_RET, 7, ls, 3000) && p.park == 0 && p.waits == 0, "open resets the park");
        const long long dt2 = ig_close(&p, IG_JOBCALL_RET, 7, 3400);
        CHECK(dt2 == 400 && p.park == 0 && p.waits == 0, "compute job: dt %lld park %lld", dt2, p.park);
        ig_note(&ig, 0x00CAC780u, 0xE01100, 2, dt2, p.park, p.waits);
        ig_open(&p, 51, IG_JOBCALL_RET, 7, ls, 4000);   /* closed while parked (a lost phase 1): park to the close */
        ig_park(&p, 0, 4100); ig_park(&p, 0, 4200);     /* a second phase 0 restarts the open park */
        CHECK(ig_close(&p, IG_JOBCALL_RET, 7, 4500) == 500 && p.park == 300 && p.waits == 1, "closed parked: park %lld",
              p.park);
        ig_note(&ig, 0x00D00000u, 0xE01000, 1, 500, p.park, p.waits);
        f = tmpfile();
        CHECK(ig_report(&ig, mem, 7.0, 0.001, f) == 2, "two park lines");
        rewind(f);
        nr = fread(got, 1, sizeof got - 1, f); got[nr] = 0;
        fclose(f);
        const char* want_pk = "[igjob] qpc=7s IndexTrim ea 00D00000 n 3 ms 2.5 max 1.00 | spu0 2/2.0 spu1 1/0.5"
                              " | park 2.1 cpu 0.4 waits 5 | spu0 1.8/0.2 spu1 0.3/0.2\n"
                              "[igjob] qpc=7s igAnim ea 00CAC780 n 1 ms 0.4 max 0.40 | spu2 1/0.4"
                              " | park 0.0 cpu 0.4 waits 0 | spu2 0.0/0.4\n";
        CHECK(!strcmp(got, want_pk), "park report\n got:\n%s want:\n%s", got, want_pk);
    }
    for (uint32_t i = 0; i < IG_JOBS + 3; i++) ig_note(&ig, 0x00C00000u + i * 0x100u, 0, 2, 1);
    CHECK(ig.nj == IG_JOBS && ig.dropped == 3, "jobs %u dropped %llu", ig.nj, (unsigned long long)ig.dropped);

    /* the shared table under the lock, from HAM_THREADS threads */
    pthread_t th[HAM_THREADS];
    static HamOut ho[HAM_THREADS];
    for (int i = 0; i < HAM_THREADS; i++) pthread_create(&th[i], 0, ham_thread, &ho[i]);
    for (int i = 0; i < HAM_THREADS; i++) pthread_join(th[i], 0);
    unsigned long long noted = 0, reports = 0, firsts = 0, over = 0;
    for (int i = 0; i < HAM_THREADS; i++) {
        noted += ho[i].noted; reports += ho[i].reports; firsts += ho[i].firsts; over += ho[i].over;
    }
    CHECK(g_ham.tab.nj <= IG_JOBS && over == 0, "table past IG_JOBS: left %u, %llu snapshots", g_ham.tab.nj, over);
    for (uint32_t k = 0; k < g_ham.tab.nj && k < IG_JOBS; k++) noted += g_ham.tab.j[k].n;
    noted += g_ham.tab.dropped;
    const unsigned long long total = (unsigned long long)HAM_THREADS * HAM_CALLS;
    CHECK(noted == total, "threads: %llu calls counted, %llu made", noted, total);
    CHECK(firsts == 1, "first-call line %llu times", firsts);
    CHECK(reports >= total / 5000 / 2 && reports <= total / 5000 + 1, "reports %llu, expected up to %llu", reports,
          total / 5000);
    printf("threads: %d x %d calls over %d jobs, %llu counted, %llu reports\n", HAM_THREADS, HAM_CALLS, HAM_JOBS, noted,
           reports);

    free(mem);
    if (g_fail) return 1;
    printf("PASS test_a4o_jobdiag: entry addresses, guarded names, 512 caller rows + dropped count, caller line "
           "format, kernel job-call open/close by return pc and depth, per-job/per-SPU report, park/cpu split (7151 hook), the shared table "
           "from 8 threads under the lock\n");
    return 0;
}
