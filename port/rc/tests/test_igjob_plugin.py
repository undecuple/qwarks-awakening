#!/usr/bin/env python3
"""Host test of relocatable ig plugin blobs (A4O igFXVis, the RE notes s.44; R&C patches 7152/7153). No game data.

1. Table: data/titles/a4o_igjobs.json "plugins" lists the two blobs seen in Luminopolis (0x00D5D000, 0x00D5E700), every
   plugin EA inside the plugin-format range 0x00D55A00..0x00D7FB80, image ids unique across kernel/jobs/overlays/plugins;
   nexus101/ffa_igjobs.json list their igFXVis's 99 plugin blobs (2026-12-10) with A4O's image ids 91..189.
2. Lift: a synthetic ELF holds a job kernel, an igFXVis-like format-A job and position-independent plugin blobs (four
   `ila $r2`, header quad at +0x10 with w0 hi16 << 2 = code end, w1 hi16 << 2 = DMA size, w2 lo16 << 2 = entry offset;
   code at +0x20 that reads two constants by lqr and calls back into the job between them; a data tail after the code).
   lift_igjobs.py must lift each plugin once with --reloc at the canonical base and register it with
   spu_overlay_register_verified_region_reloc (span = code end, verification = header + code + constants).
3. Runtime (the patched SPU runtime, an image -1 policy context as in the game): the kernel calls the lifted job, which
   loads the buffer address from LS 0x1A480 and calls buffer + 0x20 (igFXVis's `bisl` @0xBC90). Modes:
   lifted   plugin P1 GET to 0x21C80 (the seen buffer) runs lifted, its callback into the job and its second lqr after
            the callback included (r3 = 0x1110: the delta was restored after the callback)
   swap     P1 then P2 GET into the same buffer: P1's slot is dropped, P2 is found and runs lifted (r3 = 0x2120)
   moved    P1 at 0x21C80, then at 0x21D80 (the next heap count): one slot, the new placement runs lifted
   tailget  another EA's GET into the plugin's data tail (past the span) keeps it lifted
   badplug  P1's constant changed after the GET: verification fails, the plugin runs interpreted (negative control)
   off      SPU_RELOC_OFF=1: nothing registered for plugins, interpreted
   slots    kernel + job + 7 plugin placements resident at once (9 slots) and the last one runs lifted; the same binary
            built with -DSPU_RESIDENT_CODE_SLOTS=4u (the old count) runs it interpreted ("no free resident code span")
    python3 port/rc/tests/test_igjob_plugin.py PS3RECOMP_TREE      (run_igjob_plugin_test.sh)"""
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


# ---- 1. the A4O table ----
a4o = json.loads((REPO / "data/titles/a4o_igjobs.json").read_text())
pl = a4o.get("plugins", [])
eas = {h(p["ea"]) for p in pl}
check({0x00D5D000, 0x00D5E700} <= eas, "a4o plugins: the two blobs seen in Luminopolis are listed")
check(all(0x00D55A00 <= e <= 0x00D7FB80 for e in eas) and len(eas) == len(pl),
      f"a4o plugins: {len(pl)} distinct EAs, all in the plugin-format range 0x00D55A00..0x00D7FB80")
ids = [h(a4o["kernel"]["image_id"])] + [h(x["image_id"]) for x in a4o["jobs"] + a4o.get("overlays", []) + pl]
check(len(ids) == len(set(ids)), "a4o: image ids unique across kernel, jobs, overlays and plugins")
check(len(ids) <= 200, f"a4o: {len(ids)} ig sources leave room in the runtime's 255-entry source table (patch 7153)")
# Nexus 1.01 and FFA 1.05 (2026-12-10, the RE notes s.45): igFXVis (Nexus 0x00C41200, FFA 0x00D7EB00) has A4O's carve and
# its 5 plugin call sites; its 99 plugin blobs lie between two jobs as A4O's do (Nexus 0x00CE6300..0x00D10680 between
# 0x00CE3500 and 0x00D10900, FFA 0x00DC5B00..0x00DEFE80 between 0x00DC1D80 and 0x00DF0100), image ids 91..189 as A4O's
PLUG = {"nexus101": (0x00C41200, 0x00CE6300, 0x00D10680), "ffa": (0x00D7EB00, 0x00DC5B00, 0x00DEFE80)}
for title, (fxvis, lo, hi) in PLUG.items():
    t = json.loads((REPO / "data/titles" / f"{title}_igjobs.json").read_text())
    tp = t.get("plugins", [])
    teas = [h(p["ea"]) for p in tp]
    check(len(tp) == 99 and teas == sorted(set(teas)) and teas[0] == lo and teas[-1] == hi and
          all(e % 0x80 == 0 for e in teas), f"{title} plugins: 99 distinct 128-aligned EAs 0x{lo:08X}..0x{hi:08X}")
    check([h(p["image_id"]) for p in tp] == list(range(91, 190)), f"{title} plugins: image ids 91..189 (A4O's)")
    check(any(h(j["ea"]) == fxvis for j in t["jobs"]), f"{title}: igFXVis 0x{fxvis:08X} is a job")
    tids = [h(t["kernel"]["image_id"])] + [h(x["image_id"]) for x in t["jobs"] + t.get("overlays", []) + tp]
    check(len(tids) == len(set(tids)), f"{title}: image ids unique across kernel, jobs, overlays and plugins")
    check(len(tids) <= 200, f"{title}: {len(tids)} ig sources leave room in the runtime's 255-entry source table")


# ---- 2./3. synthetic lift + runtime ----
def ila(rt, imm): return (0x21 << 25) | ((imm & 0x3FFFF) << 7) | rt
def il(rt, imm): return (0x081 << 23) | ((imm & 0xFFFF) << 7) | rt
def ai(rt, ra, imm): return (0x1C << 24) | ((imm & 0x3FF) << 14) | (ra << 7) | rt
def ori(rt, ra, imm): return (0x04 << 24) | ((imm & 0x3FF) << 14) | (ra << 7) | rt
def a(rt, ra, rb): return (0x0C0 << 21) | (rb << 14) | (ra << 7) | rt
def lqa(rt, addr): return (0x061 << 23) | (((addr >> 2) & 0xFFFF) << 7) | rt
def lqr(rt, pc, tgt): return (0x067 << 23) | ((((tgt - pc) >> 2) & 0xFFFF) << 7) | rt
def brasl(rt, tgt): return (0x062 << 23) | (((tgt >> 2) & 0xFFFF) << 7) | rt
def bisl(rt, ra): return (0x1A9 << 21) | (ra << 7) | rt
def stop(code): return code & 0x3FFF
BI_R0, LNOP = 0x35000000, 0x00200000
def words(ws): return b"".join(struct.pack(">I", w) for w in ws)

KLSA, KENTRY = 0x3F580, 0x3F5A0
SLOTW = 0x1A480                       # igFXVis's buffer-0 pointer slot
X, Y = 0x21C80, 0x21D80               # the seen buffer and the next placement (heap count + 1: +0x100)
KERNEL = words([0x12345678, 0x9ABCDEF0, 0xCAFEF00D, 0, 0xFFFFFFFF, 1, 2, 3,   # 0x3F580 data
                ila(15, 0x130), bisl(0, 15), stop(0x1234), LNOP])               # 0x3F5A0 call the job, stop
KEND = KLSA + len(KERNEL)
# format-A job at LS 0x100 (size 0x60, entry 0x130): r70 = LS[0x1A480] + 0x20, r4 = callback 0x150, call r70
JOB = words([ila(2, 0x11), ila(2, 0x22), ila(2, 0x33), ila(2, 0x44),
             (0x100 >> 2) << 16, ((0x60 >> 2) << 16) | (0x180 >> 2), ((0x10 >> 2) << 16) | (0x130 >> 2), 0,
             LNOP, LNOP, LNOP, LNOP,
             lqa(70, SLOTW), ai(70, 70, 0x20), ila(4, 0x150), ori(80, 0, 0),    # 0x130
             bisl(0, 70), ori(0, 80, 0), BI_R0, LNOP,                            # 0x140
             ai(3, 3, 0x100), BI_R0, LNOP, LNOP])                                # 0x150 the callback


def plugin(k1, k2):
    """PIC plugin: size 0xA0, code (+ constants) to 0x80, entry +0x20; r3 += k1; call r4; r3 += k2."""
    return words([ila(2, 0x317B4), ila(2, 0xCBF1), ila(2, 0xEE8A), ila(2, 0x1FAE7),
                  ((0x80 >> 2) << 16) | (0xA0 >> 2), ((0xA0 >> 2) << 16) | (0xA0 >> 2), 0x20 >> 2, 0,
                  lqr(5, 0x20, 0x60), a(3, 3, 5), ori(6, 0, 0), bisl(0, 4),        # 0x20
                  ori(0, 6, 0), lqr(7, 0x34, 0x70), a(3, 3, 7), BI_R0,              # 0x30
                  LNOP, LNOP, LNOP, LNOP, LNOP, LNOP, LNOP, LNOP,                   # 0x40
                  k1, 0, 0, 0, k2, 0, 0, 0,                                         # 0x60 constants
                  0xDEADDEAD, 0xDEADDEAD, 0, 0, 0, 0, 0, 0])                        # 0x80 data tail


P1, P2 = plugin(0x10, 0x1000), plugin(0x20, 0x2000)
SEG_VA = 0x00800000
K_EA, J_EA = SEG_VA + 0x100, SEG_VA + 0x400
P_EAS = [SEG_VA + 0x600 + i * 0x100 for i in range(8)]   # [0] P1, [1] P2, [2..7] copies of P1 (slot test)
P_IMG = [91 + i for i in range(8)]


def elf():
    seg = bytearray(0x1000)
    for ea, b in [(K_EA, KERNEL), (J_EA, JOB)] + [(e, P2 if i == 1 else P1) for i, e in enumerate(P_EAS)]:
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
extern const unsigned char kernel[], job[], p1[], p2[];
extern const unsigned kernel_len, job_len, p1_len, p2_len;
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
static void word(spu_context* c, uint32_t pc, uint32_t w) {
    c->ls[pc] = w >> 24; c->ls[pc + 1] = w >> 16; c->ls[pc + 2] = w >> 8; c->ls[pc + 3] = w;
}
static uint32_t hist[0x10000];
static spu_context ctx;
static const uint32_t P_EA[8] = { P_EAS_INIT };
static void on_alarm(int sig) { (void)sig; fprintf(stderr, "HANG pc=0x%05X\n", ctx.pc); _exit(3); }
static int nslots(const spu_context* c, int img) {
    int n = 0;
    for (unsigned s = 0; s < sizeof c->resident_code / sizeof c->resident_code[0]; ++s) n += c->resident_code[s].image_id == img;
    return n;
}
static int used(const spu_context* c) {
    int n = 0;
    for (unsigned s = 0; s < sizeof c->resident_code / sizeof c->resident_code[0]; ++s) n += c->resident_code[s].image_id != 0;
    return n;
}
static void get(uint32_t ea, uint32_t lsa, const unsigned char* b, unsigned n) {
    memcpy(ctx.ls + lsa, b, n); spu_overlay_note_get(&ctx, ea, ctx.ls + lsa, n);
}
int main(int argc, char** argv)
{
    const char* mode = argc > 1 ? argv[1] : "lifted";
    signal(SIGALRM, on_alarm); alarm(5);
    spu_context_init(&ctx, 0);
    ctx.policy_mode = 1;
    ctx.image_id = -1;
    word(&ctx, 0xA00, IL_R3_0);                        /* the loader (interpreted) */
    word(&ctx, 0xA04, BRASL_KERNEL);
    word(&ctx, 0xA08, STOP_DEAD);
    get(K_EA, KLSA, kernel, kernel_len);
    get(J_EA, 0x100, job, job_len);
    uint32_t buf = BX;
    get(P_EA[0], BX, p1, p1_len);
    if (!strcmp(mode, "swap")) get(P_EA[1], BX, p2, p2_len);
    if (!strcmp(mode, "moved")) { buf = BY; get(P_EA[0], BY, p1, p1_len); }
    if (!strcmp(mode, "tailget")) { memset(ctx.ls + BX + 0x80, 0x5A, 0x20); spu_overlay_note_get(&ctx, 0x00900000u, ctx.ls + BX + 0x80, 0x20); }
    if (!strcmp(mode, "badplug")) word(&ctx, BX + 0x60, 0x11);   /* the constant the plugin was lifted with: 0x10 */
    if (!strcmp(mode, "slots"))
        for (int i = 2; i < 8; ++i) { buf = 0x24000 + (uint32_t)i * 0x200; get(P_EA[i], buf, p1, p1_len); }
    word(&ctx, SLOTW, buf);
    const int nused = used(&ctx), np1 = nslots(&ctx, 91), np2 = nslots(&ctx, 92), nlast = nslots(&ctx, 98);
    g_spu_interp_pc_hist = hist; g_spu_interp_pc_hist_lo = 0; g_spu_interp_pc_hist_n = 0x10000;
    spu_run_with_halt(spurs_pm_interp_entry, &ctx);
    printf("mode=%s status=0x%X r3=0x%X slots=%d p1=%d p2=%d last=%d hist: a00=%u job=%u cb=%u plug=%u plug34=%u\n", mode,
           ctx.status, ctx.gpr[3]._u32[0], nused, np1, np2, nlast, hist[0xA00 >> 2], hist[0x130 >> 2], hist[0x150 >> 2],
           hist[(buf + 0x20) >> 2], hist[(buf + 0x34) >> 2]);
    return 0;
}
'''

with tempfile.TemporaryDirectory(prefix="igjob-plugin-") as tmp:
    tmp = Path(os.environ.get("RC_TEST_KEEP") or tmp)
    tmp.mkdir(parents=True, exist_ok=True)
    (tmp / "game.elf").write_bytes(elf())
    table = {"title": "synthetic",
             "kernel": {"ea": hex(K_EA), "lsa": hex(KLSA), "get_size": hex(len(KERNEL)), "entry": hex(KENTRY),
                        "code_end": hex(KEND), "span": hex(len(KERNEL)), "image_id": 51,
                        "data_ranges": ["0x%x-0x%x" % (KLSA, KENTRY)]},
             "jobs": [{"ea": hex(J_EA), "image_id": 75, "extra_funcs": ["0x150"]}],
             "plugins": [{"ea": hex(e), "image_id": i} for e, i in zip(P_EAS, P_IMG)]}
    (tmp / "table.json").write_text(json.dumps(table))
    out = tmp / "out"
    r = subprocess.run([sys.executable, "-I", str(TOOL), str(tmp / "game.elf"), str(TREE), str(out), str(tmp / "table.json")],
                       capture_output=True, text=True)
    if r.returncode:
        print(r.stdout, r.stderr)
        raise SystemExit("FAIL lift_igjobs.py")
    man = json.loads((out / "igjobs_manifest.json").read_text())
    reg = (out / "igjobs_register.c").read_text()
    calls = re.findall(r"spu_overlay_register_verified_region_reloc\(0x([0-9A-F]+), 0x([0-9A-F]+), 0x([0-9A-F]+), (\d+)", reg)
    check(calls == [("%08X" % e, "80", "3C000", str(i)) for e, i in zip(P_EAS, P_IMG)],
          "plugins registered relocatable: span 0x80 (code + constants, not the data tail), canon 0x3C000, own image ids")
    pm = [m for m in man["regions"] if m["kind"] == "plugin"]
    check(len(pm) == 8 and all(m["entry_off"] == "0x20" and m["size"] == "0xa0" and m["verify"] == ["0x3c000", "0x80"]
                               for m in pm), "manifest: plugin geometry from the header (entry +0x20, size 0xA0, verify 0x80)")
    psrc = (out / ("igplug_%08x" % P_EAS[0]) / "spu_recomp.c").read_text()
    check("spu_func_0003C020(" in psrc and "ctx->reloc_delta" in psrc and "spu_func_0003C000(" not in psrc,
          "plugin lifted --reloc at 0x3C000 from its entry +0x20 (pc-derived addresses add reloc_delta), header skipped")
    arr = re.search(r"static const uint8_t k_igplug_%08x\[(\d+)\]" % P_EAS[0], reg)
    check(arr is not None and int(arr.group(1)) == 0x80, "plugin verification bytes = header + code + constants (0x80)")
    spu = TREE / "runtime/spu"
    consts = {"IL_R3_0": il(3, 0), "BRASL_KERNEL": brasl(0, KENTRY), "STOP_DEAD": stop(0xDEA), "KLSA": KLSA,
              "K_EA": K_EA, "J_EA": J_EA, "BX": X, "BY": Y, "SLOTW": SLOTW}
    src = DRIVER.replace("P_EAS_INIT", ", ".join("0x%Xu" % e for e in P_EAS))
    for k, v in consts.items():
        src = re.sub(r"\b%s\b" % k, "0x%Xu" % v, src)
    (tmp / "driver.c").write_text(src)
    (tmp / "images.c").write_text("".join(
        f"const unsigned char {n}[] = {{{','.join(str(x) for x in raw)}}};\nconst unsigned {n}_len = {len(raw)};\n"
        for n, raw in (("kernel", KERNEL), ("job", JOB), ("p1", P1), ("p2", P2))))
    lifted = [str(out / m["name"] / "spu_recomp.c") for m in man["regions"]]
    sources = ["spu_channels.c", "spu_drain.c", "spu_lockstep.c", "spu_coherency.c", "spu_workload.c", "spurs_policy.c",
               "spurs_job.c", "spu_tsp_weak.c", "spu_vm_pagemap.c", "spurs_policy_blob_weak.c", "spu_interp.c"]
    bins = {}
    for tag, extra in (("main", []), ("slots4", ["-DSPU_RESIDENT_CODE_SLOTS=4u"])):
        binary = tmp / f"plugin_{tag}"
        r = subprocess.run([os.environ.get("CC", "cc"), "-std=gnu17", "-O1", "-UNDEBUG", "-w", *extra, "-I" + str(TREE / "include"),
                            "-I" + str(spu), "-I" + str(TREE / "runtime/platform"), str(tmp / "driver.c"), str(tmp / "images.c"),
                            str(out / "igjobs_register.c"), *lifted, *[str(spu / s) for s in sources],
                            str(TREE / "runtime/platform/win32_compat.c"), str(TREE / "runtime/diag/kz3_wait_acct.c"),
                            "-I" + str(TREE / "runtime/diag"), "-pthread", "-lm", "-rdynamic", "-o", str(binary)],
                           capture_output=True, text=True)
        if r.returncode:
            print(r.stderr[-4000:])
            raise SystemExit("FAIL link against the runtime (%s)" % tag)
        bins[tag] = binary
    base_env = {k: v for k, v in os.environ.items() if not k.startswith(("SPU_", "SPURS_", "YDKJ_", "LBP_", "KZ3_", "RC_"))}

    def run(mode, tag="main", **env):
        r = subprocess.run([str(bins[tag]), mode], capture_output=True, text=True, timeout=20, cwd=tmp, env={**base_env, **env})
        print(f"[{tag}] " + r.stdout.strip())
        if r.returncode:
            print(r.stderr.strip()[-2000:])
        m = re.search(r"status=0x(\w+) r3=0x(\w+) slots=(\d+) p1=(\d+) p2=(\d+) last=(\d+) hist: a00=(\d+) job=(\d+) "
                      r"cb=(\d+) plug=(\d+) plug34=(\d+)", r.stdout)
        v = dict(zip(("status", "r3", "slots", "p1", "p2", "last", "a00", "job", "cb", "plug", "p34"),
                     (int(m.group(1), 16), int(m.group(2), 16), *(int(m.group(i)) for i in range(3, 12))))) if m else {}
        v["stderr"] = r.stderr
        return v

    lifted_ok = lambda v: v.get("a00") == 1 and v.get("job") == 0 and v.get("cb") == 0 and v.get("plug") == 0 and v.get("p34") == 0
    v = run("lifted")
    check(v.get("status") == 2 and v.get("r3") == 0x1110, "lifted: kernel -> job -> plugin -> callback -> plugin ran (r3 0x1110)")
    check(v.get("slots") == 3 and v.get("p1") == 1 and lifted_ok(v),
          "lifted: plugin at 0x21C80 resident and run lifted (entry and the continuation after the callback), job and "
          "callback lifted; only the loader interpreted")
    v = run("swap")
    check(v.get("r3") == 0x2120 and v.get("p1") == 0 and v.get("p2") == 1 and v.get("slots") == 3 and lifted_ok(v),
          "swap: P2 GET into P1's buffer drops P1's slot; P2 is found and runs lifted (r3 0x2120)")
    v = run("moved")
    check(v.get("r3") == 0x1110 and v.get("p1") == 1 and v.get("slots") == 3 and lifted_ok(v),
          "moved: P1 placed again at 0x21D80 takes over its own slot and runs lifted there (reloc_delta)")
    v = run("tailget")
    check(v.get("r3") == 0x1110 and v.get("p1") == 1 and lifted_ok(v),
          "tailget: another EA's GET into the plugin's data tail (past the span) keeps it lifted")
    v = run("badplug")
    check(v.get("r3") == 0x1111 and v.get("plug") == 1 and v.get("job") == 0,
          "badplug (negative control): a changed constant fails verification; the plugin runs interpreted (r3 0x1111)")
    v = run("lifted", SPU_RELOC_OFF="1")
    check(v.get("r3") == 0x1110 and v.get("p1") == 0 and v.get("plug") == 1,
          "SPU_RELOC_OFF=1: plugins not registered, run interpreted")
    v = run("slots")
    check(v.get("r3") == 0x1110 and v.get("slots") == 9 and v.get("last") == 1 and lifted_ok(v),
          "slots: kernel + job + 7 plugin placements resident at once (9 of 12 slots), the last one runs lifted")
    v = run("slots", "slots4")
    check(v.get("r3") == 0x1110 and v.get("slots") == 4 and v.get("last") == 0 and v.get("plug") == 1 and
          "no free resident code span" in v["stderr"],
          "slots control, built with the old 4 slots: the 5th placement finds no slot and runs interpreted")

if failures:
    raise SystemExit("FAILED: " + "; ".join(failures))
print("PASS test_igjob_plugin")
