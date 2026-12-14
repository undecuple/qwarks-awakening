/* a4o_igjobcap.c -- record ig job calls for the host replayer (tools/spu/jobreplay; R&C 2026-11-25). Format and API:
 * a4o_igjobcap.h. Ported from Killzone 3's port/spu/kz3_jobhook.c (SPU pass 120; read, not copied): the same event
 * capture over runtime patch 1141's hooks, bracketed by R&C runtime patch 7128's framed-call hook instead of 1141's
 * WWS job-call bracket (which never opens for the ig kernel), without KZ3's post phase and native-job dispatch.
 *
 * RC_SPU_JOBCAP=<img>[,<img>...|all][,n=N][,skip=K][,t=SECONDS]
 *   records the ig kernel's job calls of the listed job images (data/titles/a4o_igjobs.json ids, 63 = IndexTrim;
 *   `all` = every image of the table): the first N (default 8) calls of each image after skipping K (default 0),
 *   counted from T seconds after the capture was armed (default 0; armed at the first job wait). Out:
 *   RC_SPU_JOBCAP_OUT (default "igjobcap", relative to the exe's working directory = work/proton/<name>/app in a
 *   Proton run)/img<img>/<call>/rec.bin + index.json, and one "[igjobcap] wrote" line per record.
 *   The event hooks are installed only while a record can still be made and removed once every image has its N (a
 *   process-global install, never per thread: each event is filtered by this thread's open record). Records are
 *   written on the SPU host thread: the run slows while it records (a measurement switch, not for timing runs).
 * Unset = nothing installed: the runtime's hooks stay null; the cost is one cached test per job wait in the a4o
 * wrapper that arms it.
 */
#include "spu_context.h"
#include "a4o_igjobcap.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if defined(__SSE__) || defined(_M_X64)
#include <xmmintrin.h>
#define JC_MXCSR() _mm_getcsr()
#else
#define JC_MXCSR() 0u
#endif
#if defined(_WIN32)
#include <direct.h>
#include <windows.h>
#define jc_mkdir(p) _mkdir(p)
static uint64_t jc_now_ns(void)
{
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (uint64_t)((double)c.QuadPart * 1e9 / (double)f.QuadPart);
}
#else
#include <sys/stat.h>
#define jc_mkdir(p) mkdir((p), 0777)
static uint64_t jc_now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}
#endif

/* runtime patch 1141 (event hooks) and R&C runtime patch 7128 (framed-call hook, SPURS SPU number) */
extern void (*g_spu_jcap_ch)(spu_context*, int kind, uint32_t ch, const u128* v);
extern void (*g_spu_jcap_xfer)(spu_context*, uint32_t lsa, uint64_t ea, uint32_t size, uint32_t cmd);
extern void (*g_spu_jcap_irq)(spu_context*, int enter, uint32_t pc);
extern void (*g_rc_spu_bisl_hook)(spu_context* ctx, uint32_t return_pc, int phase);
extern int spu_gcmwin_spurs_spu(void);
extern uint8_t* vm_base;

/* data/titles/a4o_igjobs.json "jobs" (code EA -> image id); port/rc/tests/run_igjobcap_test.sh checks it against the
 * json. */
const struct rc_igjob_map rc_a4o_igjobs[] = {
    {0x00C8B400u, 60}, {0x00C8DD80u, 61}, {0x00C8EA00u, 62}, {0x00CAC780u, 63}, {0x00CB0100u, 64}, {0x00CB5F80u, 65},
    {0x00CC9080u, 66}, {0x00CE2E00u, 67}, {0x00CF8000u, 68}, {0x00D05200u, 69}, {0x00D08700u, 70}, {0x00D09100u, 71},
    {0x00D0A980u, 72}, {0x00D0C800u, 73}, {0x00D0E180u, 74}, {0x00D0EC80u, 75}, {0x00D28D80u, 76}, {0x00D2A700u, 77},
    {0x00D2B800u, 78}, {0x00D3C580u, 79}, {0x00D48880u, 80}, {0x00D49380u, 81}, {0x00D4A100u, 82}, {0x00D4CF00u, 83},
    {0x00D51C80u, 84}, {0x00D7FE00u, 85}, {0x00D87E80u, 86},
};
#define JC_A4O_N ((int)(sizeof rc_a4o_igjobs / sizeof rc_a4o_igjobs[0]))
const int rc_a4o_igjobs_n = JC_A4O_N;
enum { JC_KERNEL_IMAGE = 51, JC_CALL_RET = 0x3F8F4, JC_HDR_LS = 0x3FA00, JC_MAXIMG = 512 };
#define JC_EVCAP (192u << 20) /* event bytes per record; a call past it is dropped (reported) */

static uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

/* ---- configuration ---- */
static uint8_t s_want[JC_MAXIMG];
static unsigned s_n = 8, s_skip = 0;
static double s_t = 0;
static char s_out[400] = "igjobcap";
static int s_kernel = JC_KERNEL_IMAGE;
static uint32_t s_ret = JC_CALL_RET;
static const struct rc_igjob_map* s_map = rc_a4o_igjobs;
static int s_nmap = JC_A4O_N;
static volatile unsigned s_seen[JC_MAXIMG], s_done[JC_MAXIMG];
static volatile int s_left;   /* images still owed records */
static volatile int s_live;   /* records open now */
static volatile unsigned s_written;
static uint64_t s_t0;
static void (*s_prev_hook)(spu_context*, uint32_t, int);

int rc_igjobcap_parse(const char* s)
{
    memset(s_want, 0, sizeof s_want);
    s_n = 8; s_skip = 0; s_t = 0;
    int n = 0;
    for (const char* q = s; q && *q;) {
        char* end;
        if (!strncmp(q, "n=", 2))
            s_n = (unsigned)strtoul(q + 2, &end, 0);
        else if (!strncmp(q, "skip=", 5))
            s_skip = (unsigned)strtoul(q + 5, &end, 0);
        else if (!strncmp(q, "t=", 2))
            s_t = strtod(q + 2, &end);
        else if (!strncmp(q, "all", 3)) {
            end = (char*)q + 3;
            for (int i = 0; i < s_nmap; i++)
                if (s_map[i].image > 0 && s_map[i].image < JC_MAXIMG && !s_want[s_map[i].image]) {
                    s_want[s_map[i].image] = 1;
                    n++;
                }
        } else {
            if (!strncmp(q, "img", 3)) q += 3;
            const long img = strtol(q, &end, 0);
            if (end == q || img <= 0 || img >= JC_MAXIMG) return -1;
            if (!s_want[img]) { s_want[img] = 1; n++; }
        }
        if (end == q) return -1;
        q = end;
        if (*q == ',')
            q++;
        else if (*q)
            return -1;
    }
    return n;
}

static int jc_image_of(uint32_t code_ea)
{
    for (int i = 0; i < s_nmap; i++)
        if (s_map[i].code_ea == code_ea) return s_map[i].image;
    return 0;
}

/* ---- per-SPU-thread record ---- */
struct jc_rec {
    int on;
    spu_context* ctx;
    struct rc_jrec_hdr h;
    uint8_t *ls_in, *ls_out, *ls_irq;
    u128 regs_in[128], regs_out[128];
    int in_irq;
    uint8_t* ev;
    size_t evn, evcap;
    int overflow;
};
static _Thread_local struct jc_rec t_rec;

static void jc_put(struct jc_rec* c, const struct rc_jrec_ev* e, const uint8_t* data)
{
    const size_t pad = ((size_t)e->size + 7u) & ~(size_t)7u;
    const size_t need = c->evn + sizeof *e + pad;
    if (need > JC_EVCAP) { c->overflow = 1; return; }
    if (need > c->evcap) {
        size_t nc = c->evcap ? c->evcap * 2 : (1u << 20);
        while (nc < need) nc *= 2;
        uint8_t* p = (uint8_t*)realloc(c->ev, nc);
        if (!p) { c->overflow = 1; return; }
        c->ev = p; c->evcap = nc;
    }
    memcpy(c->ev + c->evn, e, sizeof *e);
    if (e->size) memcpy(c->ev + c->evn + sizeof *e, data, e->size);
    if (pad > e->size) memset(c->ev + c->evn + sizeof *e + e->size, 0, pad - e->size);
    c->evn = need;
    c->h.nevents++;
}

static void jc_ch(spu_context* ctx, int kind, uint32_t ch, const u128* v)
{
    struct jc_rec* c = &t_rec;
    if (!c->on || c->ctx != ctx) return;
    struct rc_jrec_ev e;
    memset(&e, 0, sizeof e);
    e.kind = (uint8_t)kind;
    e.phase = ctx->irq_saved ? RC_JPH_IRQ : RC_JPH_JOB;
    if (kind == RC_JEV_KERN) {   /* a SPURS kernel service the runtime answered (selectWorkload): ch = link, v = r3 */
        e.lsa = 0x9D0u;
        e.cmd = ch;
        if (v) memcpy(e.v, v, 16);
        jc_put(c, &e, NULL);
    } else if (kind == RC_JEV_ATOM) {
        const uint32_t lsa = ctx->mfc_lsa & (RC_JREC_LS - 1);
        e.cmd = ch;
        e.lsa = lsa;
        e.ea = ctx->mfc_eal & ~127u;
        e.size = lsa + 128 <= RC_JREC_LS ? 128 : RC_JREC_LS - lsa;
        jc_put(c, &e, &ctx->ls[lsa]);
    } else {
        e.ch = (uint16_t)ch;
        if (v) memcpy(e.v, v, 16);
        jc_put(c, &e, NULL);
    }
}

static void jc_xfer(spu_context* ctx, uint32_t lsa, uint64_t ea, uint32_t size, uint32_t cmd)
{
    struct jc_rec* c = &t_rec;
    if (!c->on || c->ctx != ctx) return;
    struct rc_jrec_ev e;
    memset(&e, 0, sizeof e);
    e.kind = RC_JEV_XFER;
    e.phase = ctx->irq_saved ? RC_JPH_IRQ : RC_JPH_JOB;
    e.cmd = cmd;
    e.lsa = lsa & (RC_JREC_LS - 1);
    e.ea = ea;
    e.size = e.lsa + size <= RC_JREC_LS ? size : RC_JREC_LS - e.lsa;
    jc_put(c, &e, &ctx->ls[e.lsa]);
}

/* an interrupt taken inside a recorded call (enter) / its iret: the handler's net LS change */
static void jc_irq(spu_context* ctx, int enter, uint32_t pc)
{
    struct jc_rec* c = &t_rec;
    if (!c->on || c->ctx != ctx) return;
    struct rc_jrec_ev e;
    memset(&e, 0, sizeof e);
    e.phase = RC_JPH_IRQ;
    e.lsa = pc;
    c->h.flags |= RC_JREC_IRQ;
    if (enter) {
        if (!c->ls_irq) c->ls_irq = (uint8_t*)malloc(RC_JREC_LS);
        if (!c->ls_irq) { c->overflow = 1; return; }
        if (!c->in_irq) memcpy(c->ls_irq, ctx->ls, RC_JREC_LS);   /* a second take before the iret keeps the first */
        c->in_irq = 1;
        e.kind = RC_JEV_IRQ_ENTER;
        jc_put(c, &e, NULL);
        return;
    }
    if (!c->in_irq) return;
    c->in_irq = 0;
    size_t cap = 4096, n = 0;
    uint8_t* d = (uint8_t*)malloc(cap);
    if (!d) { c->overflow = 1; return; }
    for (uint32_t i = 0; i < RC_JREC_LS;) {
        if (ctx->ls[i] == c->ls_irq[i]) { i++; continue; }
        uint32_t j = i + 1, same = 0;
        for (; j < RC_JREC_LS && same < 16; j++) same = ctx->ls[j] == c->ls_irq[j] ? same + 1 : 0;
        const uint32_t len = j - i - same;
        const size_t need = n + 8 + ((len + 3u) & ~3u);
        if (need > cap) {
            while (need > cap) cap *= 2;
            uint8_t* nd = (uint8_t*)realloc(d, cap);
            if (!nd) { free(d); c->overflow = 1; return; }
            d = nd;
        }
        memcpy(d + n, &i, 4);
        memcpy(d + n + 4, &len, 4);
        memcpy(d + n + 8, &ctx->ls[i], len);
        memset(d + n + 8 + len, 0, ((len + 3u) & ~3u) - len);
        n = need;
        i += len;
    }
    e.kind = RC_JEV_IRQ_LS;
    e.size = (uint32_t)n;
    jc_put(c, &e, d);
    free(d);
}

static void jc_json_dma(FILE* f, const struct jc_rec* c, const char* key, int want)   /* want 1 GET, 2 PUT, 3 ATOM */
{
    fprintf(f, ",\n \"%s\": [", key);
    unsigned k = 0;
    for (size_t o = 0; o < c->evn;) {
        const struct rc_jrec_ev* e = (const struct rc_jrec_ev*)(c->ev + o);
        const uint32_t op = e->cmd & 0xFF;
        const int cls = e->kind == RC_JEV_ATOM ? 3
                        : e->kind == RC_JEV_XFER ? ((op >= 0x40 && op <= 0x4F) ? 1 : (op >= 0x20 && op <= 0x3F) ? 2 : 0)
                                                 : 0;
        if (cls == want && k < 512) {
            fprintf(f, "%s[\"0x%02X\",\"0x%08llX\",\"0x%05X\",%u]", k ? "," : "", e->cmd & 0xFFFF,
                    (unsigned long long)e->ea, e->lsa, e->size);
            k++;
        }
        o += sizeof *e + ((e->size + 7u) & ~7u);
    }
    fprintf(f, "]");
}

/* mkdir -p: every component of path (RC_SPU_JOBCAP_OUT may name a folder whose parents do not exist yet) */
static void jc_mkdirs(const char* path)
{
    char p[512];
    snprintf(p, sizeof p, "%s", path);
    for (char* q = p + 1; *q; q++)
        if (*q == '/' || *q == '\\') {
            const char sep = *q;
            *q = 0;
            jc_mkdir(p);
            *q = sep;
        }
    jc_mkdir(p);
}

static void jc_done_one(void)
{
    if (__atomic_sub_fetch(&s_live, 1, __ATOMIC_ACQ_REL) == 0 && __atomic_load_n(&s_left, __ATOMIC_ACQUIRE) <= 0) {
        g_spu_jcap_ch = 0;   /* nothing open, nothing owed: the event hooks go (a racing event sees on == 0) */
        g_spu_jcap_xfer = 0;
        g_spu_jcap_irq = 0;
    }
}

static void jc_finish(struct jc_rec* c)
{
    const int img = (int)c->h.image;
    if (c->overflow) {
        fprintf(stderr, "[igjobcap] image %d call %u: more than %u MB of records or out of memory, dropped\n", img,
                c->h.call, JC_EVCAP >> 20);
    } else {
        char dir[512], path[600];
        jc_mkdirs(s_out);
        snprintf(dir, sizeof dir, "%s/img%d", s_out, img);
        jc_mkdir(dir);
        snprintf(dir, sizeof dir, "%s/img%d/%u", s_out, img, c->h.call);
        jc_mkdir(dir);
        snprintf(path, sizeof path, "%s/rec.bin", dir);
        FILE* f = fopen(path, "wb");
        int ok = f != NULL;
        if (f) {
            ok &= fwrite(&c->h, sizeof c->h, 1, f) == 1;
            ok &= fwrite(c->ls_in, 1, RC_JREC_LS, f) == RC_JREC_LS;
            ok &= fwrite(c->regs_in, sizeof c->regs_in, 1, f) == 1;
            ok &= fwrite(c->ls_out, 1, RC_JREC_LS, f) == RC_JREC_LS;
            ok &= fwrite(c->regs_out, sizeof c->regs_out, 1, f) == 1;
            if (c->evn) ok &= fwrite(c->ev, 1, c->evn, f) == c->evn;
            ok &= fclose(f) == 0;
        }
        snprintf(path, sizeof path, "%s/index.json", dir);
        f = fopen(path, "w");
        if (f) {
            fprintf(f,
                    "{\"format\": \"%.8s v%u\", \"image\": %d, \"call\": %u, \"seen\": %u, \"name\": \"%s\", "
                    "\"code_ea\": \"0x%08X\", \"entry\": \"0x%05X\", \"lr\": \"0x%05X\", \"kernel_image\": %u, "
                    "\"spurs_spu\": %d, \"spu_id\": %u, \"mxcsr\": \"0x%04X\", \"irq\": %u,\n"
                    " \"t_open_ms\": %.3f, \"dur_us\": %.1f, \"events\": %u",
                    c->h.magic, c->h.version, img, c->h.call, c->h.seen, c->h.name, c->h.code_ea, c->h.entry_pc,
                    c->h.lr, c->h.kernel_image, c->h.spurs_spu, c->h.spu_id, c->h.mxcsr,
                    (c->h.flags & RC_JREC_IRQ) ? 1u : 0u, (double)(c->h.t_open_ns - s_t0) / 1e6,
                    (double)(c->h.t_close_ns - c->h.t_open_ns) / 1e3, c->h.nevents);
            jc_json_dma(f, c, "dma_in", 1);
            jc_json_dma(f, c, "dma_out", 2);
            jc_json_dma(f, c, "atomic", 3);
            fprintf(f, "\n}\n");
            ok &= fclose(f) == 0;
        } else
            ok = 0;
        if (ok) __atomic_add_fetch(&s_written, 1, __ATOMIC_RELAXED);
        fprintf(stderr, "[igjobcap] %s image %d %s call %u: %u records, %.1f us, spu%d -> %s\n", ok ? "wrote" : "FAILED",
                img, c->h.name, c->h.call, c->h.nevents, (double)(c->h.t_close_ns - c->h.t_open_ns) / 1e3,
                c->h.spurs_spu, dir);
    }
    c->on = 0;
    c->evn = 0;
    c->overflow = 0;
    jc_done_one();
}

static void jc_open(spu_context* ctx, uint32_t rp)
{
    struct jc_rec* c = &t_rec;
    if (c->on) return;                                     /* one open record per thread (a nested call: ignored) */
    const uint32_t code_ea = be32(&ctx->ls[JC_HDR_LS + 0x30]);
    const int img = jc_image_of(code_ea);
    if (img <= 0 || img >= JC_MAXIMG || !s_want[img]) return;
    const unsigned seen = __atomic_fetch_add(&s_seen[img], 1, __ATOMIC_RELAXED);
    const uint64_t now = jc_now_ns();
    if (seen < s_skip || (double)(now - s_t0) < s_t * 1e9) return;
    const unsigned k = __atomic_fetch_add(&s_done[img], 1, __ATOMIC_RELAXED);
    if (k >= s_n) return;
    __atomic_add_fetch(&s_live, 1, __ATOMIC_ACQ_REL);
    if (k + 1 == s_n) __atomic_sub_fetch(&s_left, 1, __ATOMIC_ACQ_REL);
    if (!c->ls_in) { c->ls_in = (uint8_t*)malloc(RC_JREC_LS); c->ls_out = (uint8_t*)malloc(RC_JREC_LS); }
    if (!c->ls_in || !c->ls_out) {
        fprintf(stderr, "[igjobcap] image %d call %u: out of memory, dropped\n", img, k);
        jc_done_one();
        return;
    }
    memset(&c->h, 0, sizeof c->h);
    memcpy(c->h.magic, RC_JREC_MAGIC, 8);
    c->h.version = RC_JREC_VERSION;
    c->h.hdr_size = (uint32_t)sizeof c->h;
    c->h.image = (uint32_t)img;
    c->h.kernel_image = (uint32_t)rc_igjob_code_image_at(ctx, rp - 4);   /* the span holding the call site */
    c->h.code_ea = code_ea;
    c->h.name_ea = be32(&ctx->ls[JC_HDR_LS + 0x34]);
    c->h.entry_pc = ctx->pc & (RC_JREC_LS - 1);
    c->h.lr = rp;
    c->h.host_depth = (uint32_t)ctx->host_depth;
    c->h.call = k;
    c->h.seen = seen;
    c->h.spurs_spu = spu_gcmwin_spurs_spu();
    c->h.spu_id = ctx->spu_id;
    c->h.mxcsr = (uint32_t)JC_MXCSR();
    c->h.t_open_ns = now;
    strcpy(c->h.name, "?");
    if (vm_base && c->h.name_ea >= 0x10000u && c->h.name_ea < 0x10000000u - sizeof c->h.name) {
        size_t i = 0;
        for (; i + 1 < sizeof c->h.name; i++) {
            const uint8_t ch = vm_base[c->h.name_ea + i];
            if (!ch || ch < 0x21 || ch > 0x7E) break;
            c->h.name[i] = (char)ch;
        }
        if (i && !vm_base[c->h.name_ea + i]) c->h.name[i] = 0; else strcpy(c->h.name, "?");
    }
    memcpy(c->ls_in, ctx->ls, RC_JREC_LS);
    memcpy(c->regs_in, ctx->gpr, sizeof c->regs_in);
    c->ctx = ctx;
    c->evn = 0;
    c->overflow = 0;
    c->in_irq = 0;
    c->on = 1;
}

static void jc_close(spu_context* ctx, uint32_t rp)
{
    struct jc_rec* c = &t_rec;
    if (!c->on || c->ctx != ctx || rp != c->h.lr || (uint32_t)ctx->host_depth != c->h.host_depth) return;
    if ((ctx->pc & SPU_LS_MASK) != rp) return;
    c->h.t_close_ns = jc_now_ns();
    c->h.flags |= RC_JREC_CLOSED;
    memcpy(c->ls_out, ctx->ls, RC_JREC_LS);
    memcpy(c->regs_out, ctx->gpr, sizeof c->regs_out);
    jc_finish(c);
}

int rc_igjob_code_image_at(const struct spu_context* ctx, uint32_t lsa)
{
    enum { NSPAN = sizeof ctx->resident_code / sizeof ctx->resident_code[0] };
    struct rc_code_span s[NSPAN];
    for (unsigned i = 0; i < NSPAN; i++) {
        s[i].lsa = ctx->resident_code[i].lsa;
        s[i].size = ctx->resident_code[i].size;
        s[i].image_id = ctx->resident_code[i].image_id;
    }
    return rc_igjob_span_image(s, NSPAN, lsa & SPU_LS_MASK, (int)ctx->image_id);
}

/* runtime patch 7128: phase 0 = the framed call is about to dispatch, phase 1 = control may be back at return_pc.
 * The kernel is matched by the resident span holding the call site (rp - 4), not ctx->image_id: in the game the
 * kernel runs inside the igPm policy context, image -1 (2026-12-09: no record in any run before this). */
static void jc_hook(spu_context* ctx, uint32_t rp, int phase)
{
    if (s_prev_hook) s_prev_hook(ctx, rp, phase);          /* RC_IGJOB_PROF may be chained under this one */
    if (rp != s_ret) return;
    if (phase == 0) {
        if (__atomic_load_n(&s_left, __ATOMIC_ACQUIRE) <= 0 || rc_igjob_code_image_at(ctx, rp - 4) != s_kernel) return;
        jc_open(ctx, rp);
    } else if (t_rec.on)
        jc_close(ctx, rp);
}

int rc_igjobcap_install(const char* spec, const char* out_dir, int kernel_image, uint32_t call_ret,
                        const struct rc_igjob_map* map, int nmap)
{
    s_map = map ? map : rc_a4o_igjobs;
    s_nmap = map ? nmap : rc_a4o_igjobs_n;
    s_kernel = kernel_image;
    s_ret = call_ret & SPU_LS_MASK;
    if (out_dir && *out_dir) snprintf(s_out, sizeof s_out, "%s", out_dir);
    const int n = rc_igjobcap_parse(spec);
    if (n <= 0 || !s_n) return n;
    s_t0 = jc_now_ns();
    s_left = n;
    g_spu_jcap_xfer = jc_xfer;
    g_spu_jcap_irq = jc_irq;
    g_spu_jcap_ch = jc_ch;
    if (g_rc_spu_bisl_hook != jc_hook) {
        s_prev_hook = g_rc_spu_bisl_hook;
        g_rc_spu_bisl_hook = jc_hook;
    }
    fprintf(stderr, "[igjobcap] RC_SPU_JOBCAP armed: %d image(s), %u call(s) each after %u, from t=%.1f s, kernel image %d "
                    "return 0x%05X -> %s/ (runtime patches 1141 + 7128)\n", n, s_n, s_skip, s_t, s_kernel, s_ret, s_out);
    return n;
}

int rc_igjobcap_arm(void)
{
    static volatile int s_state = -1;   /* -1 not read, 0 off, 1 on */
    static volatile int s_claim;
    if (__builtin_expect(s_state >= 0, 1)) return s_state;
    if (__atomic_exchange_n(&s_claim, 1, __ATOMIC_ACQ_REL)) return 0;   /* another thread is arming it */
    const char* spec = getenv("RC_SPU_JOBCAP");
    if (!spec || !*spec) { s_state = 0; return 0; }
    const int n = rc_igjobcap_install(spec, getenv("RC_SPU_JOBCAP_OUT"), JC_KERNEL_IMAGE, JC_CALL_RET, NULL, 0);
    if (n < 0) fprintf(stderr, "[igjobcap] RC_SPU_JOBCAP=%s: malformed, off\n", spec);
    else if (n == 0) fprintf(stderr, "[igjobcap] RC_SPU_JOBCAP=%s: no image selected (or n=0), off\n", spec);
    s_state = n > 0;
    return s_state;
}

unsigned rc_igjobcap_written(void) { return s_written; }
