/* All 4 One 1.03: the tables behind RC_JOBWAIT_TRACE and RC_IGJOB_PROF (port/rc/a4o/a4o_ppu_overrides.cpp). No clock
 * and no guest memory of its own, and the lock is the caller's (ig_shared_close takes it as a parameter; IgPosixLock is
 * the non-Windows one), so port/rc/tests/test_a4o_jobdiag.cpp runs all of it on host, with threads.
 * Identifiers carry an rcjd prefix or live in namespace rcjd (Windows headers define short names such as ctl1, max).
 *
 * ig job system (read in the lifted PPU code): state block 0xFF5780; queue 0 =
 * 128 entries x 64 B per SPU at +0x80 + spu * 0x2000; queue 1 = 8 entries x 64 B per SPU at +0xA5D0 + spu * 0x200. The
 * kick (func_00773080) stores the job's name pointer at entry+0x34; the kernel GETs the 64-byte entry to LS 0x3FA00
 * before the job call, so LS 0x3FA30 (quad 3 word 0) is the job's code EA and LS 0x3FA34 the name pointer.
 * The kernel's job call: `bisl $r0,$r13` @0x3F8F0, return 0x3F8F4, kernel image id 51 (data/titles/a4o_igjobs.json),
 * lifted as a framed bisl (spu_bisl_framed, runtime patch 7099; the hook is patch 7128).
 * ASSUMPTION (read in the PPU kick, not yet seen in a run): the queue-1 kick (func_007732AC) puts the name at +0x34 too;
 * a pointer that does not lead to a printable string prints as "?". */
#ifndef RC_A4O_JOBDIAG_H
#define RC_A4O_JOBDIAG_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#ifndef _WIN32
#include <pthread.h>
#endif

namespace rcjd {

enum : uint32_t {
    IG_STATE = 0xFF5780u,
    IG_KERNEL_IMAGE = 51u,          /* data/titles/a4o_igjobs.json kernel image_id */
    IG_JOBCALL_RET = 0x3F8F4u,      /* return pc of the kernel's job call (bisl @0x3F8F0) */
    IG_HDR_LS = 0x3FA00u,           /* the job's 64-byte entry, GET by the kernel */
    GUEST_STR_LO = 0x10000u,        /* a name pointer is read only inside main memory */
    GUEST_STR_HI = 0x10000000u,
    NAME_MAX_LEN = 40u
};

inline uint32_t rd_be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

/* The guest EA of the queue entry a handle (queue, SPU, slot) names. */
inline uint32_t entry_ea(uint32_t q, uint32_t spu, uint32_t slot)
{
    return q ? IG_STATE + 0xA5D0u + (spu & 7u) * 0x200u + (slot & 7u) * 0x40u
             : IG_STATE + 0x80u + (spu & 7u) * 0x2000u + (slot & 127u) * 0x40u;
}

/* Copy the guest string at ea (printable ASCII, NUL-terminated within NAME_MAX_LEN bytes) into out; "?" otherwise.
 * Returns 1 when a name was read. */
inline int guest_name(const uint8_t* base, uint32_t ea, char* out, size_t cap)
{
    if (cap < 2) return 0;
    out[0] = '?'; out[1] = 0;
    if (!base || ea < GUEST_STR_LO || ea >= GUEST_STR_HI - NAME_MAX_LEN) return 0;
    size_t i = 0;
    for (; i < NAME_MAX_LEN && i + 1 < cap; i++) {
        const uint8_t c = base[ea + i];
        if (!c) break;
        if (c < 0x21 || c > 0x7E) { out[0] = '?'; out[1] = 0; return 0; }
        out[i] = (char)c;
    }
    if (i == 0 || i >= NAME_MAX_LEN || i + 1 >= cap) { out[0] = '?'; out[1] = 0; return 0; }
    out[i] = 0;
    return 1;
}

/* ---- RC_JOBWAIT_TRACE: the waits keyed by the caller's address (ctx->lr at the wrapper's entry) ---- */
enum { JW_KEYS = 512, JW_TOP = 6 };
struct JwKey {
    uint32_t lr, spus;                 /* spus: bit i = waited on SPU i */
    uint32_t q, spu, slot, name_ea;    /* the last waited handle and its entry's name pointer */
    uint64_t n, waited, rd_own, rd_any;
    long long ticks, tmax;
};
struct JwTab {
    JwKey k[JW_KEYS];
    uint32_t nk;
    uint64_t dropped;                  /* waits of callers past the 512th distinct one this second */
};
/* The caller's row; a new caller gets a row while there is room, else null (counted in dropped). */
inline JwKey* jw_row(JwTab* t, uint32_t lr)
{
    for (uint32_t i = 0; i < t->nk; i++)
        if (t->k[i].lr == lr) return &t->k[i];
    if (t->nk >= JW_KEYS) { t->dropped++; return 0; }
    JwKey* k = &t->k[t->nk++];
    memset(k, 0, sizeof *k);
    k->lr = lr;
    return k;
}
inline void jw_note(JwTab* t, uint32_t lr, uint32_t q, uint32_t spu, uint32_t slot, uint32_t name_ea, long long dt,
                    int waited, int rd_own, int rd_any)
{
    JwKey* k = jw_row(t, lr);
    if (!k) return;
    k->n++; k->waited += (uint64_t)(waited != 0); k->ticks += dt; if (dt > k->tmax) k->tmax = dt;
    k->spus |= 1u << (spu & 7u); k->q = q; k->spu = spu; k->slot = slot; k->name_ea = name_ea;
    if (waited && rd_own) k->rd_own++;
    if (waited && rd_any) k->rd_any++;
}
/* Append the top JW_TOP callers by wait time to line (at offset o, capacity cap), then clear the table for the next
 * second. Item: " lr 006A6484 IndexTrim spu2+3+4 q0 n 30 ms 391.0 max 41.20 rd 0/0". Returns the new offset. */
inline int jw_top(JwTab* t, const uint8_t* base, double ms_per_tick, char* line, int o, int cap)
{
    for (int r = 0; r < JW_TOP && o > 0 && o < cap - 200; r++) {
        int b = -1;
        for (uint32_t i = 0; i < t->nk; i++)
            if (t->k[i].ticks > 0 && (b < 0 || t->k[i].ticks > t->k[b].ticks)) b = (int)i;
        if (b < 0) break;
        JwKey* k = &t->k[b];
        char name[NAME_MAX_LEN + 1];
        guest_name(base, k->name_ea, name, sizeof name);
        o += snprintf(line + o, (size_t)(cap - o), " lr %08X %s spu", k->lr, name);
        int first = 1;
        for (uint32_t s = 0; s < 8; s++)
            if (k->spus & (1u << s)) { o += snprintf(line + o, (size_t)(cap - o), first ? "%u" : "+%u", s); first = 0; }
        o += snprintf(line + o, (size_t)(cap - o), " q%u n %llu ms %.1f max %.2f rd %llu/%llu", k->q,
                      (unsigned long long)k->waited, k->ticks * ms_per_tick, k->tmax * ms_per_tick,
                      (unsigned long long)k->rd_own, (unsigned long long)k->rd_any);
        if (k->q && base) {   /* queue 1: its entry layout is not decoded yet, so also the first 16 bytes, raw */
            const uint32_t ent = entry_ea(1, k->spu, k->slot);
            o += snprintf(line + o, (size_t)(cap - o), " ent %08X:%08X.%08X.%08X.%08X", ent, rd_be32(base + ent),
                          rd_be32(base + ent + 4), rd_be32(base + ent + 8), rd_be32(base + ent + 12));
        }
        k->ticks = -k->ticks;   /* printed */
    }
    if (t->dropped && o > 0 && o < cap - 40)
        o += snprintf(line + o, (size_t)(cap - o), " | dropped %llu", (unsigned long long)t->dropped);
    t->nk = 0; t->dropped = 0;
    return o;
}

/* ---- RC_IGJOB_PROF: per-job SPU time at the kernel's job call ---- */
enum { IG_JOBS = 128, IG_SPUS = 8 };
struct IgJob {
    uint32_t code_ea, name_ea;
    uint64_t n, sn[IG_SPUS], waits;
    long long ticks, tmax, st[IG_SPUS];
    long long park, sp[IG_SPUS];       /* parked ticks (runtime patch 7151): the job's SPU thread blocked in a channel read */
};
struct IgTab {
    IgJob j[IG_JOBS];
    uint32_t nj;
    uint64_t dropped;
};
/* One open job call per SPU host thread (the caller keeps it thread-local). park / waits: the time and count of the
 * parked channel reads inside the open call (ig_park, from runtime patch 7151's hook); park_t0 = the open park's start
 * (0 = none). */
struct IgOpen {
    uint32_t rp, depth, code_ea, name_ea;
    long long t0;
    int open;
    long long park, park_t0;
    uint32_t waits;
};
/* Hook phase 0: open when the framed call is the kernel's job call (image IG_KERNEL_IMAGE, return pc IG_JOBCALL_RET);
 * ls = the SPU's local store (the job entry at IG_HDR_LS). Returns 1 when opened. */
inline int ig_open(IgOpen* o, int32_t image_id, uint32_t rp, uint32_t depth, const uint8_t* ls, long long now)
{
    if (image_id != (int32_t)IG_KERNEL_IMAGE || rp != IG_JOBCALL_RET || !ls) return 0;
    o->rp = rp; o->depth = depth;
    o->code_ea = rd_be32(ls + IG_HDR_LS + 0x30);
    o->name_ea = rd_be32(ls + IG_HDR_LS + 0x34);
    o->t0 = now; o->open = 1;
    o->park = 0; o->park_t0 = 0; o->waits = 0;
    return 1;
}
/* Runtime patch 7151's park hook on the same SPU host thread: phase 0 = the thread blocks in a channel read (spu_ch_wait),
 * phase 1 = the read got its input. Counted only inside an open job call. A phase 0 with a park already open (its
 * phase 1 lost to a stop request's longjmp) restarts it. Returns 1 when a park was closed and added. */
inline int ig_park(IgOpen* o, int phase, long long now)
{
    if (!o->open) return 0;
    if (phase == 0) { o->park_t0 = now ? now : 1; return 0; }
    if (!o->park_t0) return 0;
    o->park += now - o->park_t0; o->park_t0 = 0; o->waits++;
    return 1;
}
/* Hook phase 1: the open call ends when control is back at its return pc at its host depth. Returns its duration in
 * ticks, or -1 (not this call: another bracket's drain, a nested call, or nothing open). */
inline long long ig_close(IgOpen* o, uint32_t rp, uint32_t depth, long long now)
{
    if (!o->open || rp != o->rp || depth != o->depth) return -1;
    o->open = 0;
    if (o->park_t0) { o->park += now - o->park_t0; o->park_t0 = 0; o->waits++; }   /* not expected: closed while parked */
    return now - o->t0;   /* park <= this: every park starts after the open (ig_park counts only while open) */
}
inline void ig_note(IgTab* t, uint32_t code_ea, uint32_t name_ea, int spu, long long dt, long long park = 0,
                    uint64_t waits = 0)
{
    uint32_t i = 0;
    while (i < t->nj && t->j[i].code_ea != code_ea) i++;
    if (i == t->nj) {
        if (t->nj >= IG_JOBS) { t->dropped++; return; }
        memset(&t->j[i], 0, sizeof t->j[i]);
        t->j[i].code_ea = code_ea;
        t->nj++;
    }
    IgJob* j = &t->j[i];
    j->name_ea = name_ea;
    j->n++; j->ticks += dt; if (dt > j->tmax) j->tmax = dt;
    const uint32_t s = spu < 0 ? IG_SPUS - 1 : (uint32_t)spu & (IG_SPUS - 1);
    j->sn[s]++; j->st[s] += dt;
    j->park += park; j->sp[s] += park; j->waits += waits;
}
/* One line per job that ran this second, busiest first, then clear:
 * "[igjob] qpc=S IndexTrim ea 00CAC780 n 30 ms 391.0 max 41.20 | spu2 10/180.2 spu3 10/110.4 spu4 10/100.4
 *  | park 20.0 cpu 371.0 waits 4 | spu2 20.0/160.2 spu3 0.0/110.4 spu4 0.0/100.4"
 * (spu7 = a call seen outside a SPURS policy run). ms = wall (open to close), park = the part its SPU host thread spent
 * blocked in channel reads (runtime patch 7151; 0 without it), cpu = ms - park (host time not parked: compute, spins,
 * DMA and OS preemption), waits = parked reads; the last group is park/cpu per SPU. Returns the number of lines. */
inline int ig_report(IgTab* t, const uint8_t* base, double now_s, double ms_per_tick, FILE* out)
{
    int lines = 0;
    for (;;) {
        int b = -1;
        for (uint32_t i = 0; i < t->nj; i++)
            if (t->j[i].n && (b < 0 || t->j[i].ticks > t->j[b].ticks)) b = (int)i;
        if (b < 0) break;
        IgJob* j = &t->j[b];
        char name[NAME_MAX_LEN + 1], line[768];
        guest_name(base, j->name_ea, name, sizeof name);
        int o = snprintf(line, sizeof line, "[igjob] qpc=%.0fs %s ea %08X n %llu ms %.1f max %.2f |", now_s, name,
                         j->code_ea, (unsigned long long)j->n, j->ticks * ms_per_tick, j->tmax * ms_per_tick);
        for (uint32_t s = 0; s < IG_SPUS && o > 0 && o < (int)sizeof line - 40; s++)
            if (j->sn[s])
                o += snprintf(line + o, sizeof line - (size_t)o, " spu%u %llu/%.1f", s, (unsigned long long)j->sn[s],
                              j->st[s] * ms_per_tick);
        if (o > 0 && o < (int)sizeof line - 80)
            o += snprintf(line + o, sizeof line - (size_t)o, " | park %.1f cpu %.1f waits %llu |", j->park * ms_per_tick,
                          (j->ticks - j->park) * ms_per_tick, (unsigned long long)j->waits);
        for (uint32_t s = 0; s < IG_SPUS && o > 0 && o < (int)sizeof line - 40; s++)
            if (j->sn[s])
                o += snprintf(line + o, sizeof line - (size_t)o, " spu%u %.1f/%.1f", s, j->sp[s] * ms_per_tick,
                              (j->st[s] - j->sp[s]) * ms_per_tick);
        fprintf(out, "%s\n", line);
        lines++;
        j->n = 0;
    }
    if (t->dropped) { fprintf(out, "[igjob] qpc=%.0fs dropped %llu calls (more than %d jobs)\n", now_s,
                              (unsigned long long)t->dropped, (int)IG_JOBS); lines++; }
    t->nj = 0; t->dropped = 0;
    return lines;
}

/* ---- RC_IGJOB_PROF shared state: one table for every SPU host thread ---- */
struct IgShared {
    IgTab tab;
    long long t_last;
    double freq;                       /* ticks per second of the caller's clock (0 = not set yet) */
    int first;
};
enum { IG_CLOSE_FIRST = 1, IG_CLOSE_REPORT = 2 };
/* A closed job call of dt ticks at now: noted in s->tab under *lk (any type with lock()/unlock()). Once a second (freq
 * ticks after the last report) the table is copied to *snap and cleared, still under the lock; the caller prints snap
 * with ig_report after this returns, so no thread waits on the stderr write. Returns IG_CLOSE_FIRST for the very
 * first call (the caller prints the proof line) and IG_CLOSE_REPORT when snap holds a second's table. Before
 * 2026-11-25 the table had no lock off Windows (two threads adding the 128th job overran it) and ig_report ran under
 * the Windows lock. */
template <class L>
inline int ig_shared_close(IgShared* s, L* lk, double freq, uint32_t code_ea, uint32_t name_ea, int spu, long long dt,
                           long long now, IgTab* snap, long long park = 0, uint64_t waits = 0)
{
    int r = 0;
    lk->lock();
    if (!s->freq) { s->freq = freq; s->t_last = now; }
    if (!s->first) { s->first = 1; r |= IG_CLOSE_FIRST; }
    ig_note(&s->tab, code_ea, name_ea, spu, dt, park, waits);
    if (now - s->t_last >= (long long)s->freq) {
        snap->nj = s->tab.nj; snap->dropped = s->tab.dropped;
        memcpy(snap->j, s->tab.j, s->tab.nj * sizeof s->tab.j[0]);
        s->tab.nj = 0; s->tab.dropped = 0;
        s->t_last = now;
        r |= IG_CLOSE_REPORT;
    }
    lk->unlock();
    return r;
}
#ifndef _WIN32
/* The lock of non-Windows builds (Windows: an SRW lock in a4o_ppu_overrides.cpp). */
struct IgPosixLock {
    pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
    void lock() { pthread_mutex_lock(&m); }
    void unlock() { pthread_mutex_unlock(&m); }
};
#endif

}   // namespace rcjd
#endif
