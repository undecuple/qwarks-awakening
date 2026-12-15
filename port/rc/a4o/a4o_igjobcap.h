/* a4o_igjobcap.h -- SPU job record format and capture glue of the ig job kernel (R&C 2026-11-25, record/replay checker).
 *
 * Ported from Killzone 3's port/spu/kz3_jobhook.h (KZ3 SPU pass 120, runtime patch 1141; read, not copied: the
 * KZ3 core brackets WWS job calls through patch 1141's g_spu_jhook_open/close, which open only for image_id == 2 with
 * a jump into LS >= 0x4000, so they never fire for the ig kernel). This one brackets the ig kernel's framed job call
 * (`bisl $r0,$r13` @0x3F8F0, return 0x3F8F4, kernel image 51) through R&C runtime patch 7128's g_rc_spu_bisl_hook, and
 * records with patch 1141's event hooks (g_spu_jcap_ch / g_spu_jcap_xfer / g_spu_jcap_irq), unchanged.
 *
 * Record file rec.bin (little-endian host order for the header, the registers and the event headers; LS bytes as the
 * guest has them, big-endian):
 *   struct rc_jrec_hdr (128 bytes)
 *   LS at entry (256 KiB) | 128 registers at entry (16 bytes each, the runtime's u128 layout: _u32[0] = preferred slot)
 *   LS at exit  (256 KiB) | 128 registers at exit
 *   nevents records: struct rc_jrec_ev (40 bytes) followed by `size` data bytes padded to 8
 *     RD/CNT/WR: channel op (value in v[]; CNT: count in v[0]); XFER: one DMA element, the bytes moved (read from LS
 *     after the transfer); ATOM: an atomic command and the 128-byte LS line after it; IRQ_ENTER/IRQ_LS: an SPU
 *     interrupt taken inside the call and, at its iret, the handler's LS change as runs of {u32 lsa, u32 len, bytes
 *     padded to 4}; KERN: a SPURS kernel service the runtime answered (pc in lsa, link in cmd, r3 in v).
 * Entry state = what the kernel left at the call (pc = the job entry from r13, r0 = 0x3F8F4); exit state = control back
 * at 0x3F8F4 at the same host depth. index.json beside it repeats the header and lists the DMA in/out.
 */
#ifndef RC_A4O_IGJOBCAP_H
#define RC_A4O_IGJOBCAP_H
#include <stdint.h>

#define RC_JREC_MAGIC "RCSPUJR1"
#define RC_JREC_VERSION 1u
#define RC_JREC_LS 0x40000u

enum { RC_JEV_RD = 1, RC_JEV_CNT = 2, RC_JEV_WR = 3, RC_JEV_XFER = 4, RC_JEV_ATOM = 5, RC_JEV_KERN = 6,
       RC_JEV_IRQ_ENTER = 7, RC_JEV_IRQ_LS = 8 };
/* phases: JOB = the job's own work; IRQ = an interrupt handler running inside the job call (ctx->irq_saved) */
enum { RC_JPH_JOB = 0, RC_JPH_IRQ = 2 };
/* flags */
enum { RC_JREC_CLOSED = 1u,        /* the call came back at lr (the exit state is real) */
       RC_JREC_IRQ = 2u };         /* an interrupt record is in the stream */

struct rc_jrec_hdr {
    char magic[8];                 /* "RCSPUJR1" */
    uint32_t version;              /* 1 */
    uint32_t hdr_size;             /* sizeof(struct rc_jrec_hdr) = 128 */
    uint32_t image;                /* the job's lifted image id (data/titles/a4o_igjobs.json; 63 = IndexTrim) */
    uint32_t kernel_image;         /* the image the call was made from (51) */
    uint32_t code_ea;              /* the job's code EA (job entry LS 0x3FA30) */
    uint32_t name_ea;              /* the job's name pointer (LS 0x3FA34) */
    uint32_t entry_pc;             /* LS address the call entered (r13) */
    uint32_t lr;                   /* return pc of the call (0x3F8F4) */
    uint32_t host_depth;           /* the runtime's host_depth inside the call (the close is matched on it) */
    uint32_t call;                 /* this image's record index since the capture started */
    int32_t spurs_spu;             /* SPURS SPU number of the thread (runtime patch 7128; -1 = outside a SPURS run) */
    uint32_t spu_id;               /* the SPU context's spu_id */
    uint32_t nevents;              /* event records after the fixed part */
    uint32_t flags;                /* RC_JREC_* */
    uint32_t mxcsr;                /* the SPU host thread's MXCSR at entry (FTZ/DAZ/rounding: KZ3_SPU_FTZ, RC_SPU_XFLOAT) */
    uint32_t seen;                 /* calls of this image seen before this one (skip + earlier records) */
    uint64_t t_open_ns, t_close_ns;/* monotonic host clock */
    char name[40];                 /* the job's name string (guest memory at name_ea), NUL-terminated, "?" if none */
};

struct rc_jrec_ev {
    uint8_t kind, phase;
    uint16_t ch;                   /* channel (RD/CNT/WR) */
    uint32_t cmd;                  /* XFER/ATOM: the MFC command; KERN: the link */
    uint32_t lsa;                  /* XFER/ATOM: LS address; IRQ_*: the resume pc; KERN: the service pc */
    uint32_t size;                 /* data bytes after the record */
    uint64_t ea;                   /* XFER/ATOM */
    uint32_t v[4];                 /* RD/WR/KERN: the 16-byte value; CNT: count in v[0] */
};
#if defined(__cplusplus)
static_assert(sizeof(struct rc_jrec_hdr) == 128, "rc_jrec_hdr layout");
static_assert(sizeof(struct rc_jrec_ev) == 40, "rc_jrec_ev layout");
#else
_Static_assert(sizeof(struct rc_jrec_hdr) == 128, "rc_jrec_hdr layout");
_Static_assert(sizeof(struct rc_jrec_ev) == 40, "rc_jrec_ev layout");
#endif

#ifdef __cplusplus
extern "C" {
#endif
/* One job table entry: code EA -> lifted image id (the A4O table is data/titles/a4o_igjobs.json, built in). */
struct rc_igjob_map { uint32_t code_ea; int image; };
/* Install from RC_SPU_JOBCAP (and RC_SPU_JOBCAP_OUT); idempotent, cheap when unset (nothing installed). Called from
 * the a4o job-wait wrapper (port/rc/a4o/a4o_ppu_overrides.cpp). Returns 1 when the capture is on. */
int rc_igjobcap_arm(void);
/* For a host harness: the same with an explicit spec, output directory, kernel image, call return pc and job table
 * (null map = the A4O table). Returns the number of images selected, -1 = malformed spec. */
int rc_igjobcap_install(const char* spec, const char* out_dir, int kernel_image, uint32_t call_ret,
                        const struct rc_igjob_map* map, int nmap);
/* Parse only (host test): images selected, -1 = malformed. */
int rc_igjobcap_parse(const char* spec);
/* The built-in A4O table (host test compares it with data/titles/a4o_igjobs.json). */
extern const struct rc_igjob_map rc_a4o_igjobs[];
extern const int rc_a4o_igjobs_n;
/* Records written so far (host test). */
unsigned rc_igjobcap_written(void);
/* The image whose code is at LS address lsa: the owner of the context's resident code span (ctx->resident_code[],
 * spu_context.h) holding lsa, else ctx->image_id. The ig kernel runs as such a span (image 51, LS 0x3F580..0x3FA00,
 * patches 7038/7039) inside the igPm policy context, whose ctx->image_id is -1 (patch 7034): the job call's site
 * (return pc - 4 = 0x3F8F0) names the kernel, ctx->image_id does not. RC_SPU_JOBCAP and RC_IGJOB_PROF filter on it. */
struct spu_context;
int rc_igjob_code_image_at(const struct spu_context* ctx, uint32_t lsa);
/* The lookup itself, over a plain span list (rc_igjob_code_image_at copies ctx->resident_code[] into one; the host
 * test drives it directly): the image_id of the first span with image_id != 0 that holds lsa, else fallback. */
struct rc_code_span { uint32_t lsa, size; int image_id; };
static inline int rc_igjob_span_image(const struct rc_code_span* s, unsigned n, uint32_t lsa, int fallback)
{
    for (unsigned i = 0; i < n; i++)
        if (s[i].image_id && lsa >= s[i].lsa && lsa - s[i].lsa < s[i].size) return s[i].image_id;
    return fallback;
}
#ifdef __cplusplus
}
#endif
#endif
