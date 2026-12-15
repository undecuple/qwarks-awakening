#!/usr/bin/env python3
"""Host test of lift_igjobs.py's code-only job spans and fixed-LS overlays (2026-12-10, the RE notes s.43). No game data.

1. Tables: in data/titles/{a4o,ffa,nexus101,acit120}_igjobs.json the igCollBroad job (A4O 0x00D3C580, FFA 0x00DAC680,
   Nexus 0x00C21400, ACiT 0x00B9B100) registers span = code_end - 0x100 and its GETL target (0x73C0, ACiT 0x7740) lies
   past the span; the "overlays" of A4O, Nexus 1.01 and FFA 1.05 are exactly the 10 (EA, LS) pairs of each title's
   igCollNarrow overlay table (A at 0x10E80, B at 0x10E80 + roundup128(A size); 2026-12-10 for Nexus/FFA), entry =
   lsa + 0x30, the header a data range, code inside the DMA size, A4O's image id per table index, the image ids unique.
2. Lift: a synthetic ELF holds a job kernel, a format-A job whose header size (0x80) holds a 0x40-byte data tail after its
   code, and a relative-header overlay blob (four `ila $r2`, +0x10 = 0x10, DEADDEAD, entry +0x30) whose code is the B
   overlays' position-independent switch (a `brsl $r126`-captured pc addresses a 3-entry table after `bi $r5`). The table
   gives the job code_end/span (code only) and lists the overlay at two LS addresses (0x10E80 and 0x11300, A and B
   slots). lift_igjobs.py must register the job with span 0x40 (not 0x80), both overlay placements with span = code, find
   the jump table at both placements and lift its case bodies as functions; with "pic_jump_tables": false (the "nojt"
   table, the lift before 2026-12-10) they are no functions and case 1 runs interpreted (A4O run 1210-102007).
3. Runtime: linked with the patched SPU runtime, an image -1 policy context runs the kernel, which calls the job and both
   overlays. With every region resident all three run lifted (4 slots: kernel, job, A, B). A GET from another EA into
   the job's data tail (the 0x21F4 GETL's shape) keeps the job lifted; the same GET into its code (negative control)
   drops it to the interpreter; with the old span (the header size, lifted from a table without "span") the tail GET
   drops it too (the A4O bug). An overlay whose code bytes differ fails verification and runs interpreted; one whose
   header is rewritten as A4O's PPU leaves it (func 0x007FE230: DEADDEAD x4, the ila words at +0x20) runs lifted, and
   lift_igjobs.py verifies an overlay from its entry (after the header data range), not its LS address. Last, the real
   A4O numbers: a region registered as 0x00D3C580 at LS 0x100 with the table's span survives a GETL to 0x73C0 and is
   cleared by a GET to 0x21F0; with span 0xC300 the 0x73C0 GETL clears it.
    python3 port/rc/tests/test_igjob_span.py PS3RECOMP_TREE      (run_igjob_span_test.sh)"""
import json, os, re, struct, subprocess, sys, tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
TREE = Path(sys.argv[1]).resolve()
TOOL = REPO / "tools/spu/lift_igjobs.py"

failures = []
def check(ok, what):
    print(("PASS " if ok else "FAIL ") + what)
    if not ok:
        failures.append(what)


def h(v): return int(v, 16) if isinstance(v, str) else int(v)


# ---- 1. the tables ----
BROAD = {"a4o": ("0x00D3C580", 0x73C0), "ffa": ("0x00DAC680", 0x73C0), "nexus101": ("0x00C21400", 0x73C0),
         "acit120": ("0x00B9B100", 0x7740)}
for title, (ea, getl) in BROAD.items():
    t = json.loads((REPO / "data/titles" / f"{title}_igjobs.json").read_text())
    j = [x for x in t["jobs"] if h(x["ea"]) == h(ea)]
    ok = len(j) == 1 and "span" in j[0] and "code_end" in j[0]
    check(ok and h(j[0]["span"]) == h(j[0]["code_end"]) - 0x100 and 0x100 + h(j[0]["span"]) <= getl,
          f"{title}: igCollBroad {ea} span = code only (0x100..{j[0].get('code_end') if j else '?'}), "
          f"its GETL at LS 0x{getl:X} past it")
    ids = [h(t["kernel"]["image_id"])] + [h(x["image_id"]) for x in t["jobs"] + (t.get("overlays") or t.get("overlays_disabled", []))]
    check(len(ids) == len(set(ids)), f"{title}: image ids unique")
a4o = json.loads((REPO / "data/titles/a4o_igjobs.json").read_text())
ov = (a4o.get("overlays") or a4o.get("overlays_disabled", []))
want = {(0x00EC1480, 0x10E80), (0x00EC2680, 0x12080), (0x00EC4A00, 0x11300)}
check(want <= {(h(o["ea"]), h(o["lsa"])) for o in ov}, "a4o overlays: the three seen (EA, LS) pairs are listed")
check(all(h(o["entry"]) == h(o["lsa"]) + 0x30 and h(o["lsa"]) < h(o["code_end"]) <= h(o["lsa"]) + h(o["size"]) and
          h(o["span"]) == h(o["code_end"]) - h(o["lsa"]) for o in ov), "a4o overlays: entry = lsa + 0x30, span = code")
# each title's igCollNarrow overlay table ({EA, DMA size} x10, read 2026-12-10): five (A, B) pairs, A at 0x10E80, B after
# A. A4O 0x00EB8D00 (PPU init loop 0x00756EEC), Nexus 1.01 0x00E4AF00 (0x006B375C), FFA 1.05 0x00F2E980 (0x007B765C); the
# sizes are equal in all three, and so are the code bytes except the B of pair 1 (Nexus/FFA: other register allocation).
SIZES = [0x550, 0xDF0, 0x11C0, 0x1EC0, 0x470, 0x1560, 0x820, 0x1B80, 0xF00, 0x2E20]
OVT = {"a4o": ([0x00EC0100, 0x00EC0680, 0x00EC1480, 0x00EC2680, 0x00EC4580, 0x00EC4A00, 0x00EC5F80, 0x00EC6800,
                0x00EC8380, 0x00EC9280], 0x00D2B800),
       "nexus101": ([0x00E52300, 0x00E52880, 0x00E53680, 0x00E54880, 0x00E56780, 0x00E56C00, 0x00E58180, 0x00E58A00,
                     0x00E5A580, 0x00E5B480], 0x00C2D800),
       "ffa": ([0x00F35D00, 0x00F36280, 0x00F37080, 0x00F38280, 0x00F3A180, 0x00F3A600, 0x00F3BB80, 0x00F3C400,
                0x00F3DF80, 0x00F3EE80], 0x00D9B900)}
a4o_ids = {h(o["ea"]): h(o["image_id"]) for o in ov}
for title, (eas, narrow_ea) in OVT.items():
    t = json.loads((REPO / "data/titles" / f"{title}_igjobs.json").read_text())
    tov = (t.get("overlays") or t.get("overlays_disabled", []))
    pairs = {(eas[i], 0x10E80) for i in range(0, 10, 2)} | \
            {(eas[i + 1], 0x10E80 + ((SIZES[i] + 0x7F) & ~0x7F)) for i in range(0, 10, 2)}
    check(len(tov) == 10 and {(h(o["ea"]), h(o["lsa"])) for o in tov} == pairs,
          f"{title} overlays: exactly the 10 (EA, LS) pairs of its overlay table (A at 0x10E80, B at 0x10E80 + "
          "roundup128(A size))")
    check(all(h(o["entry"]) == h(o["lsa"]) + 0x30 and h(o["lsa"]) < h(o["code_end"]) <= h(o["lsa"]) + h(o["size"]) and
              h(o["span"]) == h(o["code_end"]) - h(o["lsa"]) and
              [r.upper() for r in o["data_ranges"]] == ["0X%05X-0X%05X" % (h(o["lsa"]), h(o["lsa"]) + 0x30)] for o in tov),
          f"{title} overlays: entry = lsa + 0x30, span = code, the 0x30-byte header is the data range")
    size = dict(zip(eas, SIZES))
    check(all(h(o["code_end"]) - h(o["lsa"]) <= size[h(o["ea"])] <= h(o["size"]) for o in tov),
          f"{title} overlays: each overlay's code fits its DMA size")
    check([h(o["image_id"]) for o in sorted(tov, key=lambda o: eas.index(h(o["ea"])))] ==
          [a4o_ids[e] for e in OVT["a4o"][0]], f"{title} overlays: A4O's image id per table index")
    check(len([x for x in t["jobs"] if h(x["ea"]) == narrow_ea]) == 1, f"{title}: igCollNarrow 0x{narrow_ea:08X} is a job")
    # pair 3's A (index 4, 0x470 bytes): code runs to 0x112C8 (`il $r19, 0` @0x112BC, `br 0x11014` @0x112C0, lnop);
    # code_end 0x112C0 cut the br and parked a lane at pc 0x112BC (Luminopolis stall 2026-12-10, the RE notes s.47)
    a3 = [o for o in tov if h(o["ea"]) == eas[4]]
    check(len(a3) == 1 and h(a3[0]["code_end"]) == 0x112C8 and h(a3[0]["span"]) == 0x448,
          f"{title} overlays: pair 3's A 0x{eas[4]:08X} code_end 0x112C8 (past its last br), span 0x448")
# A overlays at 0x10E80 (one slot, replaced on each load), B overlays elsewhere (one slot): kernel + narrow + A + B = 4
check({h(o["lsa"]) for o in ov if h(o["lsa"]) != 0x10E80} <= {0x10E80 + ((h(a["size"]) + 0x7F) & ~0x7F) for a in ov
      if h(a["lsa"]) == 0x10E80}, "a4o overlays: every B LS address = 0x10E80 + roundup128(size of a listed A)")


# ---- 2./3. synthetic lift + runtime ----
def ila(rt, imm): return (0x21 << 25) | ((imm & 0x3FFFF) << 7) | rt
def il(rt, imm): return (0x081 << 23) | ((imm & 0xFFFF) << 7) | rt
def ai(rt, ra, imm): return (0x1C << 24) | ((imm & 0x3FF) << 14) | (ra << 7) | rt
def brasl(rt, tgt): return (0x062 << 23) | (((tgt >> 2) & 0xFFFF) << 7) | rt
def bisl(rt, ra): return (0x1A9 << 21) | (ra << 7) | rt
def stop(code): return code & 0x3FFF
BI_R0, LNOP = 0x35000000, 0x00200000
def words(ws): return b"".join(struct.pack(">I", w) for w in ws)

KLSA, KENTRY = 0x3F580, 0x3F5A0
OA, OB = 0x10E80, 0x11300                                                       # the overlay's two placements
KERNEL = words([0x12345678, 0x9ABCDEF0, 0xCAFEF00D, 0, 0xFFFFFFFF, 1, 2, 3,   # 0x3F580 data
                ila(15, 0x130), bisl(0, 15), ai(3, 3, 0x10),                    # 0x3F5A0 call the job
                ila(15, OA + 0x30), bisl(0, 15), ai(3, 3, 0x20),                # 0x3F5AC overlay at A
                ila(15, OB + 0x30), bisl(0, 15), ai(3, 3, 0x40),                # 0x3F5B8 overlay at B
                stop(0x1234), LNOP])                                            # 0x3F5C4
KEND = KLSA + len(KERNEL)
# format-A job: LS 0x100, DMA size 0x80 (code 0x100..0x140, data tail 0x140..0x180), entry 0x130
JOB = words([ila(2, 0x11), ila(2, 0x22), ila(2, 0x33), ila(2, 0x44),
             (0x100 >> 2) << 16, ((0x80 >> 2) << 16) | (0x180 >> 2), ((0x10 >> 2) << 16) | (0x130 >> 2), 0,
             LNOP, LNOP, LNOP, LNOP,
             ai(3, 3, 1), BI_R0, LNOP, LNOP] +                                  # entry 0x130, code ends 0x140
            [0xDEADDEAD] * 4 + [0x41535345, 0x52542046, 0, 0] + [0] * 8)        # data tail 0x140..0x180
def rr(op, rt, ra, rb): return (op << 21) | (rb << 14) | (ra << 7) | rt
def sf(rt, ra, rb): return rr(0x040, rt, ra, rb)
def a(rt, ra, rb): return rr(0x0C0, rt, ra, rb)
def lqx(rt, ra, rb): return rr(0x1C4, rt, ra, rb)
def rotqby(rt, ra, rb): return rr(0x1DC, rt, ra, rb)
def shli(rt, ra, imm): return (0x07B << 21) | ((imm & 0x7F) << 14) | (ra << 7) | rt
def clgti(rt, ra, imm): return (0x5C << 24) | ((imm & 0x3FF) << 14) | (ra << 7) | rt
def brsl_rel(rt, off): return (0x066 << 23) | (((off >> 2) & 0xFFFF) << 7) | rt
def brnz_rel(rt, off): return (0x042 << 23) | (((off >> 2) & 0xFFFF) << 7) | rt
def bi(ra): return (0x1A8 << 21) | (ra << 7)
# relative-header overlay: four `ila $r2`, +0x10 = 0x10, DEADDEAD, entry +0x30; code to +0xA0; read-only tail to +0xC0.
# The code is igCollNarrow's B-overlay switch (A4O 0x00EC4A00 @0x113B8..0x11520, the RE notes s.45): a pc captured by
# `brsl $r126` (minus an ila) addresses a table right after `bi $r5`, 3 table-relative entries (clgti 2); case 1 (+0x88)
# adds 2 to r3, the other cases 0x100 / 0x200. Position-independent, so it runs at both placements.
OVL = words([ila(2, 0x55), ila(2, 0x66), ila(2, 0x77), ila(2, 0x88),
             0x10, 0, 0, 0x10, 0xFFFFFFEF, 0, 0xDEADDEAD, 0xDEADDEAD,
             ila(19, 0x38), brsl_rel(126, 4), sf(126, 19, 126), ila(61, 0x70),        # +0x30 r126 = base
             a(53, 61, 126), il(57, 1), shli(56, 57, 2), clgti(51, 57, 2),            # +0x40 r53 = table, case 1
             a(55, 56, 53), lqx(54, 53, 56), rotqby(52, 54, 55), a(5, 52, 53),       # +0x50 r5 = table + entry
             brnz_rel(51, 0x20), LNOP, LNOP, bi(5),                                   # +0x60 out of range: case 0
             0x10, 0x18, 0x20, LNOP,                                                  # +0x70 the table
             ai(3, 3, 0x100), BI_R0, ai(3, 3, 2), BI_R0,                              # +0x80 case 0, case 1
             ai(3, 3, 0x200), BI_R0, LNOP, LNOP,                                      # +0x90 case 2; code ends +0xA0
             0x41535345, 0x52542046, 0x41494C45, 0, 0x04050607, 0x08090A0B, 0x00010203, 0x00010203])
OCODE = 0xA0                                                                    # code end offset in the overlay
CASE1 = 0x88                                                                    # the case the switch takes
SEG_VA = 0x00800000
K_EA, J_EA, O_EA = SEG_VA + 0x100, SEG_VA + 0x400, SEG_VA + 0x600


def elf():
    seg = bytearray(0x800)
    for ea, b in ((K_EA, KERNEL), (J_EA, JOB), (O_EA, OVL)):
        seg[ea - SEG_VA:ea - SEG_VA + len(b)] = b
    phoff, data_off = 0x40, 0x100
    eh = b"\x7fELF" + bytes([2, 2, 1]) + bytes(9)
    eh += struct.pack(">HHIQQQIHHHHHH", 2, 21, 1, 0, phoff, 0, 0, 0x40, 0x38, 1, 0x40, 0, 0)
    ph = struct.pack(">IIQQQQQQ", 1, 5, data_off, SEG_VA, SEG_VA, len(seg), len(seg), 0x10)
    out = bytearray(eh + ph)
    out += bytes(data_off - len(out)) + seg
    return bytes(out)


DRIVER = r'''
#include "spu_interp.h"
#include "spu_overlay_residency.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
extern void spu_overlay_note_get(spu_context*, uint32_t, const uint8_t*, uint32_t);
extern int spu_run_with_halt(void (SPU_ABI *)(spu_context*), spu_context*);
extern void SPU_ABI spurs_pm_interp_entry(spu_context*);
extern _Thread_local uint32_t* g_spu_interp_pc_hist;
extern _Thread_local uint32_t g_spu_interp_pc_hist_lo, g_spu_interp_pc_hist_n;
extern const unsigned char kernel[], job[], ovl[];
extern const unsigned kernel_len, job_len, ovl_len;
uint8_t* vm_base;
uint32_t ppu_vm_size;
void spu_thread_publish_ctx(uint32_t tid, void* c) { (void)tid; (void)c; abort(); }
void ppu_resv_break_store(uint64_t ea) { (void)ea; abort(); }
void ps3_ww_report_inline(uint32_t a, uint64_t v, int w) { (void)a; (void)v; (void)w; abort(); }
unsigned long long ps3_ms_now(void) { return 0; }
uint32_t g_ww_lo = 0xFFFFFFFFu, g_ww_hi;
int g_resv_store_active;
uint32_t g_barrier_sync_watch;
uint32_t g_ydkj_real_spurs_ea, g_ydkj_real_taskset_ea, g_ydkj_real_taskid;
void spurs_ef_set_from_spu(uint32_t ea, uint16_t bits) { (void)ea; (void)bits; abort(); }
void ydkj_wake_all_event_flags(void) { abort(); }
void spurs_pm_build_context(spu_context* c, uint32_t a, uint32_t b, uint32_t d) { (void)c; (void)a; (void)b; (void)d; abort(); }
uint32_t g_spu_image_src_ea, g_spu_image_ls_start, g_spu_image_span;
static spu_context ctx;
static void word(spu_context* c, uint32_t pc, uint32_t w) {
    c->ls[pc] = w >> 24; c->ls[pc + 1] = w >> 16; c->ls[pc + 2] = w >> 8; c->ls[pc + 3] = w;
}
/* A4O's PPU rewrites every igCollNarrow overlay's header in main memory before the SPU GETs it (func 0x007FE230,
 * called by the init loop at 0x00756EEC over the 10-entry table 0x00EB8D00): words +0x00..+0x0C move to +0x20..+0x2C
 * and +0x00..+0x0C become 0xDEADDEAD. The code from +0x30 is untouched. */
static void ppu_header(uint32_t base) {
    memcpy(ctx.ls + base + 0x20, ctx.ls + base, 16);
    for (uint32_t o = 0; o < 16; o += 4) word(&ctx, base + o, 0xDEADDEADu);
}
static uint32_t hist[0x10000];
static void on_alarm(int sig) { (void)sig; fprintf(stderr, "HANG pc=0x%05X\n", ctx.pc); _exit(3); }
static int slots(const spu_context* c, int img) {   /* 1 when image img holds a resident code slot */
    for (unsigned s = 0; s < 4; ++s) if (c->resident_code[s].image_id == img) return 1;
    return 0;
}
static int used(const spu_context* c) { int n = 0; for (unsigned s = 0; s < 4; ++s) n += c->resident_code[s].image_id != 0; return n; }
int main(int argc, char** argv)
{
    const char* mode = argc > 1 ? argv[1] : "lifted";
    signal(SIGALRM, on_alarm); alarm(5);
    spu_context_init(&ctx, 0);
    ctx.policy_mode = 1;
    ctx.image_id = -1;
    if (!strcmp(mode, "real") || !strcmp(mode, "realold")) {
        /* the A4O numbers: igCollBroad 0x00D3C580 at LS 0x100, span from the table (or the old 0xC300) */
        const uint32_t span = (uint32_t)strtoul(argv[2], 0, 0);
        static uint8_t code[0x40];
        for (unsigned i = 0; i < sizeof code; i += 4) { code[i] = 0x40; code[i + 1] = 0x20; code[i + 3] = 0x7F; }  /* nop */
        const spu_overlay_code_segment s = { 0x100, sizeof code, code };
        int ok = spu_overlay_register_verified_region(0x00D3C580u, 0x100, span, 79, &s, 1);
        memcpy(ctx.ls + 0x100, code, sizeof code);
        spu_overlay_note_get(&ctx, 0x00D3C580u, ctx.ls + 0x100, 0x4000);         /* the kernel's first 16 KB piece */
        int r0 = slots(&ctx, 79);
        spu_overlay_note_get(&ctx, 0x00D3C580u + 0x4000, ctx.ls + 0x4100, 0x4000); /* its own continuation */
        int r1 = slots(&ctx, 79);
        spu_overlay_note_get(&ctx, 0x30001000u, ctx.ls + 0x73C0, 0x80);            /* GETL element to 0x73C0 */
        int r2 = slots(&ctx, 79);
        spu_overlay_note_get(&ctx, 0x30002000u, ctx.ls + 0x21F0, 0x10);            /* another EA into the code */
        int r3 = slots(&ctx, 79);
        printf("mode=%s reg=%d resident: get=%d cont=%d getl73c0=%d codeget=%d\n", mode, ok, r0, r1, r2, r3);
        return 0;
    }
    word(&ctx, 0xA00, IL_R3_0);                        /* the loader (interpreted) */
    word(&ctx, 0xA04, BRASL_KERNEL);
    word(&ctx, 0xA08, STOP_DEAD);
    memcpy(ctx.ls + KLSA, kernel, kernel_len);
    spu_overlay_note_get(&ctx, K_EA, ctx.ls + KLSA, kernel_len);
    memcpy(ctx.ls + 0x100, job, job_len);
    spu_overlay_note_get(&ctx, J_EA, ctx.ls + 0x100, job_len);
    memcpy(ctx.ls + OA, ovl, ovl_len);
    if (!strcmp(mode, "badovl")) word(&ctx, OA + CASE1, AI_R3_4);  /* other bytes at A: verification fails */
    if (!strcmp(mode, "ppuhdr")) ppu_header(OA);       /* the header as A4O's PPU leaves it in memory */
    spu_overlay_note_get(&ctx, O_EA, ctx.ls + OA, ovl_len);
    memcpy(ctx.ls + OB, ovl, ovl_len);
    if (!strcmp(mode, "ppuhdr")) ppu_header(OB);
    spu_overlay_note_get(&ctx, O_EA, ctx.ls + OB, ovl_len);
    if (!strcmp(mode, "tailget")) {                    /* another EA into the job's data tail (0x140..0x180) */
        memset(ctx.ls + 0x150, 0x5A, 0x20); spu_overlay_note_get(&ctx, 0x00900000u, ctx.ls + 0x150, 0x20);
    }
    if (!strcmp(mode, "codeget")) {                    /* the negative control: the same GET into the job's code */
        spu_overlay_note_get(&ctx, 0x00900000u, ctx.ls + 0x110, 0x10);
    }
    const int nused = used(&ctx), job_res = slots(&ctx, 60), a_res = slots(&ctx, 87), b_res = slots(&ctx, 89);
    g_spu_interp_pc_hist = hist; g_spu_interp_pc_hist_lo = 0; g_spu_interp_pc_hist_n = 0x10000;
    spu_run_with_halt(spurs_pm_interp_entry, &ctx);
    printf("mode=%s status=0x%X r3=0x%X slots=%d job=%d a=%d b=%d hist: a00=%u 130=%u ovlA=%u ovlB=%u 3f5a0=%u "
           "caseA=%u caseB=%u\n", mode,
           ctx.status, ctx.gpr[3]._u32[0], nused, job_res, a_res, b_res, hist[0xA00 >> 2], hist[0x130 >> 2],
           hist[(OA + 0x30) >> 2], hist[(OB + 0x30) >> 2], hist[0x3F5A0 >> 2], hist[(OA + CASE1) >> 2],
           hist[(OB + CASE1) >> 2]);
    return 0;
}
'''

with tempfile.TemporaryDirectory(prefix="igjob-span-") as tmp:
    tmp = Path(os.environ.get("RC_TEST_KEEP") or tmp)
    tmp.mkdir(parents=True, exist_ok=True)
    (tmp / "game.elf").write_bytes(elf())
    kernel = {"ea": hex(K_EA), "lsa": hex(KLSA), "get_size": hex(len(KERNEL)), "entry": hex(KENTRY), "code_end": hex(KEND),
              "span": hex(len(KERNEL)), "image_id": 51, "data_ranges": ["0x%x-0x%x" % (KLSA, KENTRY)]}
    ovls = [{"ea": hex(O_EA), "image_id": iid, "lsa": hex(lsa), "size": hex(len(OVL)), "entry": hex(lsa + 0x30),
             "code_end": hex(lsa + OCODE), "span": hex(OCODE), "data_ranges": ["0x%x-0x%x" % (lsa, lsa + 0x30)]}
            for iid, lsa in ((87, OA), (89, OB))]
    tables = {"new": {"title": "synthetic", "kernel": kernel,
                      "jobs": [{"ea": hex(J_EA), "image_id": 60, "code_end": "0x140", "span": "0x40"}], "overlays": ovls},
              "old": {"title": "synthetic", "kernel": kernel, "jobs": [{"ea": hex(J_EA), "image_id": 60}], "overlays": ovls},
              # the lift before 2026-12-10: no jump-table entries, the switch's `bi` misses in dispatch
              "nojt": {"title": "synthetic", "kernel": kernel,
                       "jobs": [{"ea": hex(J_EA), "image_id": 60, "code_end": "0x140", "span": "0x40"}],
                       "overlays": [dict(o, pic_jump_tables=False) for o in ovls]}}
    # a code_end that cuts the last block (the overlay's bi at +0x94, the kernel's stop; A4O 0x00EC4580's code_end
    # 0x112C0 before 2026-12-10 cut its `br`): lift_igjobs.py refuses it
    for what, cut in (("overlay", {"title": "synthetic", "kernel": kernel,
                                   "overlays": [dict(ovls[0], code_end=hex(OA + 0x94), span="0x94")]}),
                      ("kernel", {"title": "synthetic", "kernel": dict(kernel, code_end=hex(KEND - 8))})):
        (tmp / "table_cut.json").write_text(json.dumps(cut))
        r = subprocess.run([sys.executable, "-I", str(TOOL), str(tmp / "game.elf"), str(TREE), str(tmp / "out_cut"),
                            str(tmp / "table_cut.json")], capture_output=True, text=True)
        check(r.returncode != 0 and "cuts code" in r.stderr,
              f"cut table: a {what} code_end that cuts its last block is refused (its lift would loop on its own start)")
    bins = {}
    spu = TREE / "runtime/spu"
    consts = {"IL_R3_0": il(3, 0), "BRASL_KERNEL": brasl(0, KENTRY), "STOP_DEAD": stop(0xDEA), "AI_R3_4": ai(3, 3, 4),
              "KLSA": KLSA, "K_EA": K_EA, "J_EA": J_EA, "O_EA": O_EA, "OA": OA, "OB": OB, "CASE1": CASE1}
    src = DRIVER
    for k, v in consts.items():
        src = re.sub(r"\b%s\b" % k, "0x%Xu" % v, src)
    (tmp / "driver.c").write_text(src)
    (tmp / "images.c").write_text("".join(
        f"const unsigned char {n}[] = {{{','.join(str(x) for x in raw)}}};\nconst unsigned {n}_len = {len(raw)};\n"
        for n, raw in (("kernel", KERNEL), ("job", JOB), ("ovl", OVL))))
    for tag, table in tables.items():
        (tmp / f"table_{tag}.json").write_text(json.dumps(table))
        out = tmp / f"out_{tag}"
        r = subprocess.run([sys.executable, "-I", str(TOOL), str(tmp / "game.elf"), str(TREE), str(out),
                            str(tmp / f"table_{tag}.json")], capture_output=True, text=True)
        if r.returncode:
            print(r.stdout, r.stderr)
            raise SystemExit(f"FAIL lift_igjobs.py ({tag} table)")
        man = json.loads((out / "igjobs_manifest.json").read_text())
        reg = (out / "igjobs_register.c").read_text()
        calls = re.findall(r"spu_overlay_register_verified_region\(0x([0-9A-F]+), 0x([0-9A-F]+), 0x([0-9A-F]+), (\d+)", reg)
        jspan = "80" if tag == "old" else "40"
        check(calls == [("%08X" % K_EA, "%05X" % KLSA, "%X" % len(KERNEL), "51"), ("%08X" % J_EA, "00100", jspan, "60"),
                        ("%08X" % O_EA, "%05X" % OA, "%X" % OCODE, "87"), ("%08X" % O_EA, "%05X" % OB, "%X" % OCODE, "89")],
              f"{tag} table: job span 0x{jspan} ({'the header size' if tag == 'old' else 'code only'}), the overlay at both "
              "LS addresses with span = code")
        for lsa in (OA, OB):
            m = [x for x in man["regions"] if x["name"] == "igovl_%08x_%05x" % (O_EA, lsa)][0]
            osrc = (out / m["name"] / "spu_recomp.c").read_text()
            cases = [lsa + 0x80, lsa + CASE1, lsa + 0x90]
            if tag == "nojt":
                check("jump_tables" not in m and "spu_func_%08X(spu_context* ctx) {\n    ctx->pc" % (lsa + CASE1) not in osrc
                      and "SPU_ABI void %sspu_func_%08X(spu_context* ctx) {" % (m["name"] + "_", lsa + CASE1) not in osrc,
                      f"nojt: overlay at 0x{lsa:X} has no jump table entries, case 0x{lsa + CASE1:X} is no function")
            else:
                check(m.get("jump_tables") == [{"bi": hex(lsa + 0x6C), "table": hex(lsa + 0x70),
                                                 "targets": [hex(c) for c in cases]}],
                      f"{tag}: overlay at 0x{lsa:X}: the position-independent jump table (bi 0x{lsa + 0x6C:X}, table "
                      f"0x{lsa + 0x70:X}, 3 cases) found from its brsl-captured pc")
                check(all("SPU_ABI void %sspu_func_%08X(spu_context* ctx) {" % (m["name"] + "_", c) in osrc for c in cases),
                      f"{tag}: overlay at 0x{lsa:X}: the three case bodies are lifted functions")
        if tag == "new":
            check([(m["kind"], m["name"]) for m in man["regions"]][2:] ==
                  [("overlay", "igovl_%08x_%05x" % (O_EA, OA)), ("overlay", "igovl_%08x_%05x" % (O_EA, OB))],
                  "overlays named igovl_<ea>_<lsa>, kind overlay")
            arr = re.search(r"static const uint8_t k_igjob_%08x\[(\d+)\]" % J_EA, reg)
            check(arr is not None and int(arr.group(1)) == 0x40, "job verification bytes = its code (0x40), not the tail")
            for lsa in (OA, OB):
                seg = re.search(r"spu_overlay_code_segment s = \{ 0x([0-9A-F]+), (\d+), k_igovl_%08x_%05x \}" % (O_EA, lsa), reg)
                check(seg is not None and int(seg.group(1), 16) == lsa + 0x30 and int(seg.group(2)) == OCODE - 0x30,
                      f"overlay at 0x{lsa:X}: verification bytes = its code 0x{lsa + 0x30:X}..0x{lsa + OCODE:X}, not the "
                      "0x30-byte header (data_ranges) the PPU rewrites")
            for lsa in (OA, OB):
                osrc = (out / ("igovl_%08x_%05x" % (O_EA, lsa)) / "spu_recomp.c").read_text()
                check("spu_func_%08X(" % (lsa + 0x30) in osrc and "spu_func_%08X(" % lsa not in osrc,
                      f"overlay at 0x{lsa:X} lifted from its entry 0x{lsa + 0x30:X}, the header skipped")
        lifted = [str(out / m["name"] / "spu_recomp.c") for m in man["regions"]]
        sources = ["spu_channels.c", "spu_drain.c", "spu_lockstep.c", "spu_coherency.c", "spu_workload.c", "spurs_policy.c",
                   "spurs_job.c", "spu_tsp_weak.c", "spu_vm_pagemap.c", "spurs_policy_blob_weak.c", "spu_interp.c"]
        binary = tmp / f"span_{tag}"
        r = subprocess.run([os.environ.get("CC", "cc"), "-std=gnu17", "-O1", "-UNDEBUG", "-w", "-I" + str(TREE / "include"),
                            "-I" + str(spu), "-I" + str(TREE / "runtime/platform"), str(tmp / "driver.c"), str(tmp / "images.c"),
                            str(out / "igjobs_register.c"), *lifted, *[str(spu / s) for s in sources],
                            str(TREE / "runtime/platform/win32_compat.c"), str(TREE / "runtime/diag/kz3_wait_acct.c"),
                            "-I" + str(TREE / "runtime/diag"), "-pthread", "-lm", "-rdynamic", "-o", str(binary)],
                           capture_output=True, text=True)
        if r.returncode:
            print(r.stderr[-4000:])
            raise SystemExit("FAIL link against the runtime")
        bins[tag] = binary
    env = {k: v for k, v in os.environ.items() if not k.startswith(("SPU_", "SPURS_", "YDKJ_", "LBP_", "KZ3_", "RC_"))}

    def run(tag, mode, *args):
        r = subprocess.run([str(bins[tag]), mode, *args], capture_output=True, text=True, timeout=20, cwd=tmp, env=env)
        print(f"[{tag}] " + r.stdout.strip())
        if r.returncode:
            print(r.stderr.strip()[-2000:])
        return r.stdout

    def parse(s):
        m = re.search(r"status=0x(\w+) r3=0x(\w+) slots=(\d+) job=(\d) a=(\d) b=(\d) hist: a00=(\d+) 130=(\d+) "
                      r"ovlA=(\d+) ovlB=(\d+) 3f5a0=(\d+) caseA=(\d+) caseB=(\d+)", s)
        return dict(zip(("status", "r3", "slots", "job", "a", "b", "a00", "j", "oa", "ob", "k", "ca", "cb"),
                        (int(m.group(1), 16), int(m.group(2), 16), *(int(m.group(i)) for i in range(3, 14))))) if m else {}

    v = parse(run("new", "lifted"))
    check(v.get("status") == 2 and v.get("r3") == 0x75, "lifted: kernel, job and both overlays ran (r3 0x75)")
    check(v.get("slots") == 4 and v.get("job") == 1 and v.get("a") == 1 and v.get("b") == 1,
          "lifted: kernel + job + overlay A + overlay B hold the 4 resident code slots")
    check(v.get("a00") == 1 and v.get("k") == 0 and v.get("j") == 0 and v.get("oa") == 0 and v.get("ob") == 0,
          "lifted: only the loader ran interpreted; job and both overlay placements ran lifted (verified)")
    check(v.get("ca") == 0 and v.get("cb") == 0,
          "lifted: the switch's case 1 (reached through the jump table's `bi`) ran lifted at both placements")
    v = parse(run("nojt", "lifted"))
    check(v.get("r3") == 0x75 and v.get("oa") == 0 and v.get("ca") == 1 and v.get("cb") == 1,
          "nojt (the lift without jump-table entries, the A4O 1210-102007 case): the entries run lifted, the case body "
          "runs interpreted at both placements")
    v = parse(run("new", "tailget"))
    check(v.get("job") == 1 and v.get("j") == 0 and v.get("r3") == 0x75,
          "tailget (span = code): a GET from another EA into the job's data tail keeps it resident and lifted")
    v = parse(run("new", "codeget"))
    check(v.get("job") == 0 and v.get("j") == 1 and v.get("r3") == 0x75,
          "codeget (negative control): the same GET into the job's code drops it; the job runs interpreted")
    v = parse(run("old", "tailget"))
    check(v.get("job") == 0 and v.get("j") == 1 and v.get("r3") == 0x75,
          "tailget with the old span (header size): the tail GET drops the job to the interpreter (the A4O bug)")
    v = parse(run("new", "badovl"))
    check(v.get("oa") == 1 and v.get("ob") == 0 and v.get("r3") == 0x77,
          "badovl: other bytes at overlay A fail verification and run interpreted; B stays lifted")
    v = parse(run("new", "ppuhdr"))
    check(v.get("a") == 1 and v.get("b") == 1 and v.get("oa") == 0 and v.get("ob") == 0 and v.get("r3") == 0x75,
          "ppuhdr: both overlays with the header A4O's PPU leaves in memory (DEADDEAD x4, ila words at +0x20) run lifted")
    span = h([x for x in a4o["jobs"] if h(x["ea"]) == 0x00D3C580][0]["span"])
    s = run("new", "real", hex(span))
    check("reg=1 resident: get=1 cont=1 getl73c0=1 codeget=0" in s,
          f"A4O 0x00D3C580 span 0x{span:X}: resident after the GET, kept by its continuation and by the GETL to "
          "0x73C0, cleared by another EA's GET into the code")
    s = run("new", "realold", "0xC300")
    check("reg=1 resident: get=1 cont=1 getl73c0=0" in s,
          "A4O 0x00D3C580 old span 0xC300: the GETL to 0x73C0 cleared the slot (the measured interpreter fallback)")

if failures:
    raise SystemExit("FAILED: " + "; ".join(failures))
print("PASS test_igjob_span")
