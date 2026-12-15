/* Host test for R&C patch 7148 (RC_WWS_PROBE: the WWS job-list probe, runtime/diag/wws_list_probe.{h,c}). Synthetic
 * guest memory only (no game data): a job-list header line with the layout RC1's policy module and PPU job-list code
 * use (header +8 = list t, +0x20+4t = entries - 1, +0x30+4t = entries EA, record of eight be u16 at +0x40+16t:
 * [1] grab cursor, [2..7] per-SPU lowest held job index or 0xFFFF; entry type = be u16 at bytes 2..3, EA at 4..7).
 * Checks: busy SPUs = record[2..7] != 0xFFFF; the PPU wait minimum over record[1..7] (record[0] ignored); AllocateJob's
 * type rule for entry[cursor] (1 job = wait, 3/4 control = ctl, any other type a dependency: the be u16 AT its EA,
 * nonzero = blocked, zero = ctl; not the u16 at EA + 14); queued = type-1 entries only, the scan stepping over 3 and
 * satisfied dependencies and stopping at 0, 4, a blocked dependency and the list end; the state rule (held first);
 * only list t is read; refused headers; the instance readyCount / contention bytes; the report line; and the real
 * sampler thread: `on` mode (RC_WWS_PROBE set) prints a watch line and a report with held=100.0%, `off` mode prints
 * nothing. Usage: t off | t on (port/rc/tests/run_wws_list_probe_test.sh). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "wws_list_probe.h"

uint8_t* vm_base;

static int fails;
#define T(c, ...) do { if (!(c)) { fprintf(stdout, "FAIL: " __VA_ARGS__); fputc('\n', stdout); fails++; } } while (0)

enum { MEM = 1u << 20, HDR = 0x1000, ENT = 0x2000, SPURS = 0x8000, DEP = 0x9000 };
static uint8_t* mem;

static void be16(uint32_t ea, unsigned v) { mem[ea] = (uint8_t)(v >> 8); mem[ea + 1] = (uint8_t)v; }
static void be32(uint32_t ea, uint32_t v) { be16(ea, v >> 16); be16(ea + 2, v & 0xFFFF); }

/* A reset list t (func_0053F250 + func_0053FCE8): cursor 0, all slots free, `n` entries at ENT. */
static void reset(unsigned t, uint32_t n)
{
    memset(mem, 0, MEM);
    be32(HDR + 8, t);
    be32(HDR + 0x20 + 4 * t, n - 1);
    be32(HDR + 0x30 + 4 * t, ENT);
    for (unsigned k = 2; k < 8; k++) be16(HDR + 0x40 + 16 * t + 2 * k, 0xFFFF);
}
static void cursor(unsigned t, unsigned c) { be16(HDR + 0x40 + 16 * t + 2, c); }
static void slot(unsigned t, unsigned spu, unsigned v) { be16(HDR + 0x40 + 16 * t + 4 + 2 * spu, v); }
static void entry(unsigned e, unsigned hi, unsigned type, uint32_t ea) { be16(ENT + 8 * e, hi); be16(ENT + 8 * e + 2, type); be32(ENT + 8 * e + 4, ea); }

static int sample(wws_probe_acc* a) { return wws_probe_sample(mem, MEM, HDR, SPURS, 1, a); }

static void test_pure(void)
{
    wws_probe_acc a;
    /* idle: cursor 5, nothing held, entry[5] empty */
    reset(3, 256); cursor(3, 5);
    memset(&a, 0, sizeof a);
    T(sample(&a) == WWS_IDLE, "idle list not idle");
    T(a.last_cursor == 5 && a.last_min == 5, "idle cursor/min %u/%u", a.last_cursor, a.last_min);
    /* record[0] holds 0 after a reset: the wait minimum ignores it */
    be16(HDR + 0x40 + 16 * 3, 0);
    T(wws_rec_min(mem + HDR + 0x40 + 48) == 5, "record[0] counted in the minimum");
    T(wws_rec_busy(mem + HDR + 0x40 + 48) == 0, "record[0]/[1] counted as busy SPUs");
    /* an entry whose type halfword is 0 is nothing to take, whatever bytes 0..1 and 4..7 hold */
    entry(5, 0x1234, 0, 0x00ABCDE0);
    memset(&a, 0, sizeof a);
    T(sample(&a) == WWS_IDLE, "an entry with type 0 counted as queued");
    /* wait: two jobs and a control entry from the cursor, then a job, no SPU holds one; bytes 0..1 zero. queued counts
     * the three jobs only (the scan steps over the type-3 entry) */
    entry(5, 0, 1, 0x00A00000); entry(6, 0, 1, 0x00A00100); entry(7, 0, 3, 0); entry(8, 0, 1, 0x00A00200);
    memset(&a, 0, sizeof a);
    T(sample(&a) == WWS_WAIT, "queued work with no SPU is not wait");
    T(a.queued_sum == 3 && a.queued_max == 3, "queued %llu max %u (want 3)", (unsigned long long)a.queued_sum, a.queued_max);
    /* held beats wait: SPU 4 holds job 4 */
    slot(3, 4, 4);
    memset(&a, 0, sizeof a);
    T(sample(&a) == WWS_HELD, "a held job is not held");
    T(a.busy_sum == 1, "busy %llu (want 1)", (unsigned long long)a.busy_sum);
    T(a.last_min == 4, "minimum %u (want SPU 4's 4)", a.last_min);
    slot(3, 0, 3); slot(3, 5, 2);
    T(wws_rec_busy(mem + HDR + 0x40 + 48) == 3, "busy SPUs 0, 4, 5");
    T(wws_rec_min(mem + HDR + 0x40 + 48) == 2, "minimum over the SPU slots");
    /* AllocateJob's type rule at the cursor (LS 0x2480): 3 and 4 are control, not jobs */
    reset(3, 64); cursor(3, 4);
    entry(4, 0, 3, 0); entry(5, 0, 1, 0x100);
    memset(&a, 0, sizeof a);
    T(sample(&a) == WWS_CTL && a.queued_max == 1, "type 3 at the cursor: state/queued %u (want ctl, 1)", a.queued_max);
    entry(4, 0, 4, 2);   /* a list switch: the scan stops there */
    memset(&a, 0, sizeof a);
    T(sample(&a) == WWS_CTL && a.queued_max == 0, "type 4 at the cursor: queued %u (want ctl, 0)", a.queued_max);
    /* a dependency (any other type): the be u16 at its EA, nonzero = blocked; the u16 at EA + 14 is not it */
    entry(4, 0, 2, DEP); be16(DEP, 1); be16(DEP + 14, 0);
    memset(&a, 0, sizeof a);
    T(sample(&a) == WWS_BLOCKED && a.queued_max == 0, "pending dependency not blocked (queued %u)", a.queued_max);
    be16(DEP, 0); be16(DEP + 14, 5);
    memset(&a, 0, sizeof a);
    T(sample(&a) == WWS_CTL && a.queued_max == 1, "satisfied dependency not stepped over (queued %u)", a.queued_max);
    entry(4, 0, 0x8001, DEP + 0x20); be16(DEP + 0x20, 0x100);   /* any type other than 0/1/3/4 */
    memset(&a, 0, sizeof a);
    T(sample(&a) == WWS_BLOCKED, "type 0x8001 not a dependency");
    entry(4, 0, 2, MEM - 1);   /* counter outside guest memory: blocked, not read */
    memset(&a, 0, sizeof a);
    T(sample(&a) == WWS_BLOCKED, "unreadable dependency not blocked");
    /* a job after a pending dependency is not takeable; a held slot still ranks first */
    entry(4, 0, 1, 0x100); entry(5, 0, 2, DEP); be16(DEP, 7); entry(6, 0, 1, 0x200);
    memset(&a, 0, sizeof a);
    T(sample(&a) == WWS_WAIT && a.queued_max == 1, "queued past a blocked dependency: %u (want 1)", a.queued_max);
    cursor(3, 5); slot(3, 0, 4);
    memset(&a, 0, sizeof a);
    T(sample(&a) == WWS_HELD && a.queued_max == 0, "held not ranked over blocked");
    /* only list t is read: a busy slot of list 2 does not make list 3 run */
    reset(3, 256); cursor(3, 9); slot(2, 1, 0);
    memset(&a, 0, sizeof a);
    T(sample(&a) == WWS_IDLE && a.t == 3, "another list's record read");
    /* list t = 0 works the same way (the rule is not tied to 3) */
    reset(0, 16); cursor(0, 2); entry(2, 0, 1, 0x100);
    memset(&a, 0, sizeof a);
    T(sample(&a) == WWS_WAIT && a.t == 0, "list 0 not read");
    /* the queue scan stops at the list's last entry */
    reset(3, 7); cursor(3, 5);
    for (unsigned e = 0; e < 12; e++) entry(e, 0, 1, 0x100 * e);
    memset(&a, 0, sizeof a);
    T(sample(&a) == WWS_WAIT && a.queued_max == 2, "queued past the list end: %u (want 2)", a.queued_max);
    /* and at WWS_QUEUE_SCAN */
    reset(3, 1000); cursor(3, 0);
    for (unsigned e = 0; e < 200; e++) entry(e, 0, 1, 0x100);
    memset(&a, 0, sizeof a);
    sample(&a);
    T(a.queued_max == WWS_QUEUE_SCAN, "queue scan cap %u", a.queued_max);
    /* refused headers */
    memset(&a, 0, sizeof a);
    T(wws_probe_sample(mem, MEM, HDR + 4, SPURS, 1, &a) == -1, "unaligned header accepted");
    T(wws_probe_sample(mem, MEM, 0, SPURS, 1, &a) == -1, "header 0 accepted");
    reset(3, 16); be32(HDR + 0x3C, 0);
    T(wws_probe_sample(mem, MEM, HDR, SPURS, 1, &a) == -1, "list without entries accepted");
    reset(3, 16); be32(HDR + 0x2C, (MEM - ENT) / 8);
    T(wws_probe_sample(mem, MEM, HDR, SPURS, 1, &a) == -1, "list past the end of memory accepted");
    T(a.n == 0, "a refused sample was counted");
    /* instance bytes: readyCount1[wid] at +wid, current contention at +0x20+wid */
    reset(3, 16); mem[SPURS + 1] = 2; mem[SPURS + 0x21] = 3; mem[SPURS + 0] = 7;
    memset(&a, 0, sizeof a);
    sample(&a); sample(&a);
    T(a.ready_sum == 4 && a.cont_sum == 6, "ready/cont sums %llu/%llu (want 4/6)", (unsigned long long)a.ready_sum,
      (unsigned long long)a.cont_sum);
    /* the report line: two idle, one held, one wait, one blocked, one ctl (n=6) */
    reset(3, 64); cursor(3, 1);
    memset(&a, 0, sizeof a);
    sample(&a); sample(&a);
    slot(3, 2, 1); sample(&a);
    slot(3, 2, 0xFFFF); entry(1, 0, 1, 0x100); sample(&a);
    entry(1, 0, 2, DEP); be16(DEP, 1); sample(&a);
    entry(1, 0, 3, 0); sample(&a);
    char line[256];
    wws_probe_format(&a, line, sizeof line);
    T(strstr(line, "list3 n=6 idle=33.3% held=16.7% wait=16.7% blocked=16.7% ctl=16.7% busy=1.00 ") != NULL,
      "report line: %s", line);
}

/* The sampler thread: RC_WWS_PROBE is read once at the first registration. */
static void test_thread(int on)
{
    reset(3, 64); cursor(3, 3); slot(3, 1, 2);   /* SPU 1 holds job 2: held */
    mem[SPURS + 1] = 1;
    vm_base = mem;
    const char* td = getenv("TMPDIR");
    char tpl[512];
    snprintf(tpl, sizeof tpl, "%s/wwsprobeXXXXXX", td && *td ? td : "/tmp");
    int fd = mkstemp(tpl);
    T(fd >= 0, "mkstemp");
    fflush(stderr);
    const int saved = dup(2);
    dup2(fd, 2);
    wws_probe_register(SPURS, 1, HDR, "WwsLightTfrag");
    usleep(on ? 900000 : 300000);
    fflush(stderr);
    dup2(saved, 2);
    close(saved);
    FILE* f = fopen(tpl, "r");
    char buf[8192] = {0};
    if (f) (void)!fread(buf, 1, sizeof buf - 1, f);
    if (f) fclose(f);
    unlink(tpl);
    if (on) {
        T(strstr(buf, "[wws-probe] watch spurs=0x00008000 wid=1 WwsLightTfrag hdr=0x00001000") != NULL,
          "no watch line: %s", buf);
        T(strstr(buf, "list3 n=") != NULL && strstr(buf, "idle=0.0% held=100.0% wait=0.0% blocked=0.0% ctl=0.0% busy=1.00") != NULL &&
          strstr(buf, "ready=1.00 cont=0.00 cur=3 min=2") != NULL, "no held=100%% report: %s", buf);
    } else {
        T(buf[0] == 0, "RC_WWS_PROBE unset but output: %s", buf);
    }
}

int main(int argc, char** argv)
{
    const int on = argc > 1 && !strcmp(argv[1], "on");
    mem = calloc(1, MEM);
    if (!mem) return 2;
    test_pure();
    test_thread(on);
    if (fails) { printf("test_wws_list_probe (%s): %d FAIL\n", on ? "on" : "off", fails); return 1; }
    printf("test_wws_list_probe (%s): PASS\n", on ? "on" : "off");
    return 0;
}
