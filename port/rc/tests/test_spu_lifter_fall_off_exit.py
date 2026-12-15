#!/usr/bin/env python3
"""Host test of R&C patch 7154 (spu_lifter.py: a function that falls off its lifted range exits to the dispatcher).
No game data.

The A4O Luminopolis stall (the RE notes s.47): overlay 0x00EC4580's code_end cut the block 0x112BC `il $r19, 0` from its
`br 0x11014` at 0x112C0. spu_lifter.py chained a fall-through only into a next function START; there was none, so the
lifted 0x112BC returned with ctx->pc still at its own start and the drain re-dispatched it for ever (status running, no
channel access, the lane parked at pc 0x112BC).

A synthetic ELF holds a job kernel (LS 0x3F580, entry 0x3F5A0: `bisl $r0,$r15` to the job, then `stop 0x1234`) and a
format-A job blob (LS 0x100, entry 0x130): `ai $r3,$r3,1`; `brz $r80, B`; `ai $r3,$r3,0x10`; `bi $r0`; B at 0x16C:
`ai $r3,$r3,0x100`; `il $r19,0`; `br 0x138`. The job's table entry gives it a data range 0x174-0x180, which cuts B from
its `br` exactly like the overlay's code_end did (lift_igjobs.py refuses a cut code_end since 054cdde6, so the run uses a
data range; a direct spu_lifter.py --code-end lift checks the code_end form). lift_igjobs.py lifts both; the test links
them with the patched SPU runtime and runs an image -1 policy context (as test_igjob_callback_brsl).
- With 7154: B ends with `ctx->pc = 0x174; trampoline = spu_indirect_branch`, the lift log has one warning line naming
  the image and 0x16C, and the run finishes: r80 = 0 takes B, the interpreter runs the `br` at 0x174 (pc histogram) and
  the job returns to the kernel's stop, r3 = 0x111; r80 = 1 skips B, r3 = 0x11.
- Negative control: the same lift with the tree's lifter copied and its 7154 call removed (the lift before 7154). B has no
  exit and the r80 = 0 run must hang (SIGALRM after 5 s, the pc still at 0x16C); the runner fails when it does not.
- The rest of the lifted output is unchanged: the kernel's spu_recomp.c is byte-identical and the job's differs only by
  the two inserted lines.
    python3 -I port/rc/tests/test_spu_lifter_fall_off_exit.py PS3RECOMP_TREE      (run_spu_lifter_fall_off_exit_test.sh)"""
import difflib, json, os, re, shutil, struct, subprocess, sys, tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
TREE = Path(sys.argv[1]).resolve()
TOOL = REPO / "tools/spu/lift_igjobs.py"


def ri16(op9, rt, imm): return (op9 << 23) | ((imm & 0xFFFF) << 7) | rt
def ila(rt, imm): return (0x21 << 25) | ((imm & 0x3FFFF) << 7) | rt
def il(rt, imm): return ri16(0x081, rt, imm)
def ai(rt, ra, imm): return (0x1C << 24) | ((imm & 0x3FF) << 14) | (ra << 7) | rt
def br(pc, tgt): return ri16(0x064, 0, (tgt - pc) >> 2)
def brz(rt, pc, tgt): return ri16(0x040, rt, (tgt - pc) >> 2)
def brasl(rt, tgt): return ri16(0x062, rt, tgt >> 2)
def bi(ra): return (0x1A8 << 21) | (ra << 7)
def bisl(rt, ra): return (0x1A9 << 21) | (ra << 7) | rt
def stop(code): return code & 0x3FFF
LNOP = 0x00200000


def words(ws): return b"".join(struct.pack(">I", w) for w in ws)


KLSA, KENTRY = 0x3F580, 0x3F5A0
KERNEL = words([0x12345678, 0x9ABCDEF0, 0xCAFEF00D, 0, 0xFFFFFFFF, 1, 2, 3,   # 0x3F580 data
                ila(15, 0x130), bisl(0, 15), stop(0x1234), LNOP])               # 0x3F5A0 call the job, stop
KEND = KLSA + len(KERNEL)
CUT = 0x174                                     # the data range starts here: B loses its `br`
JOB_CODE = [  # (LS address, word, disassembly the test expects)
    (0x130, ai(3, 3, 1), "ai"),
    (0x134, brz(80, 0x134, 0x16C), "brz"),     # r80 == 0: to B (the overlay's `brz $r42, 0x112BC`)
    (0x138, ai(3, 3, 0x10), "ai"),
    (0x13C, bi(0), "bi"),                      # back to the kernel
] + [(a, LNOP, "lnop") for a in range(0x140, 0x16C, 4)] + [
    (0x16C, ai(3, 3, 0x100), "ai"),            # B
    (0x170, il(19, 0), "il"),                  # the overlay's 0x112BC `il $r19, 0`
    (0x174, br(0x174, 0x138), "br"),           # its `br`, outside the lifted range
    (0x178, LNOP, "lnop"),
    (0x17C, LNOP, "lnop"),
]
JOB = words([ila(2, 0x11), ila(2, 0x22), ila(2, 0x33), ila(2, 0x44),
             (0x100 >> 2) << 16, ((0x80 >> 2) << 16) | (0x180 >> 2), ((0x10 >> 2) << 16) | (0x130 >> 2), 0,
             LNOP, LNOP, LNOP, LNOP] + [w for _, w, _ in JOB_CODE])
assert len(JOB) == 0x80
SEG_VA = 0x00800000
K_EA, J_EA = SEG_VA + 0x100, SEG_VA + 0x400
JNAME = "igjob_%08x" % J_EA


def elf():
    seg = bytearray(0x800)
    seg[K_EA - SEG_VA:K_EA - SEG_VA + len(KERNEL)] = KERNEL
    seg[J_EA - SEG_VA:J_EA - SEG_VA + len(JOB)] = JOB
    phoff, data_off = 0x40, 0x100
    eh = b"\x7fELF" + bytes([2, 2, 1]) + bytes(9)
    eh += struct.pack(">HHIQQQIHHHHHH", 2, 21, 1, 0, phoff, 0, 0, 0x40, 0x38, 1, 0x40, 0, 0)
    ph = struct.pack(">IIQQQQQQ", 1, 5, data_off, SEG_VA, SEG_VA, len(seg), len(seg), 0x10)
    out = bytearray(eh + ph)
    out += bytes(data_off - len(out)) + seg
    return bytes(out)


failures = []
def check(ok, what):
    print(("PASS " if ok else "FAIL ") + what)
    if not ok:
        failures.append(what)


DRIVER = r'''
#include "spu_interp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
extern void spu_overlay_note_get(spu_context*, uint32_t, const uint8_t*, uint32_t);
extern int spu_run_with_halt(void (SPU_ABI *)(spu_context*), spu_context*);
extern void SPU_ABI spurs_pm_interp_entry(spu_context*);
extern const unsigned char kernel[], job[];
extern const unsigned kernel_len, job_len;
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
static spu_context ctx;
static uint32_t hist[0x10000];
extern _Thread_local uint32_t* g_spu_interp_pc_hist;
extern _Thread_local uint32_t g_spu_interp_pc_hist_lo, g_spu_interp_pc_hist_n;
static void on_alarm(int sig) {
    (void)sig;
    char b[96];
    const int n = snprintf(b, sizeof b, "HANG pc=0x%05X r3=0x%X status=0x%X\n", ctx.pc, ctx.gpr[3]._u32[0], ctx.status);
    (void)!write(1, b, (size_t)n);
    _exit(3);
}
int main(int argc, char** argv)
{
    const unsigned r80 = argc > 1 ? (unsigned)strtoul(argv[1], 0, 0) : 0;
    signal(SIGALRM, on_alarm); alarm(5);              /* the bound: a run that has not stopped by then loops */
    spu_context_init(&ctx, 0);
    ctx.policy_mode = 1;
    ctx.image_id = -1;                                /* patch 7034: an unlifted policy module */
    word(&ctx, 0xA00, IL_R3_0);                       /* the loader (interpreted) */
    word(&ctx, 0xA04, BRASL_KERNEL);
    word(&ctx, 0xA08, STOP_DEAD);
    memcpy(ctx.ls + KLSA, kernel, kernel_len);
    spu_overlay_note_get(&ctx, K_EA, ctx.ls + KLSA, kernel_len);
    memcpy(ctx.ls + 0x100, job, job_len);
    spu_overlay_note_get(&ctx, J_EA, ctx.ls + 0x100, job_len);
    ctx.gpr[80]._u32[0] = r80;                        /* 0: the job takes the cut block B */
    g_spu_interp_pc_hist = hist; g_spu_interp_pc_hist_lo = 0; g_spu_interp_pc_hist_n = 0x10000;   /* KZ3 1070 */
    spu_run_with_halt(spurs_pm_interp_entry, &ctx);
    printf("r80=%u status=0x%X stop=0x%X r3=0x%X depth=%d interp_cut=%u interp_job_entry=%u\n", r80, ctx.status,
           ctx.stop_code, ctx.gpr[3]._u32[0], ctx.host_depth, hist[CUT >> 2], hist[0x130 >> 2]);
    return 0;
}
'''


def control_tree(tmp):
    """A copy of the tree's tools/ with the 7154 call removed (the lifter before 7154); runtime/ is the tree's own."""
    t = tmp / "tree-control"
    shutil.copytree(TREE / "tools", t / "tools")
    (t / "runtime").symlink_to(TREE / "runtime")
    lp = t / "tools/spu_lifter.py"
    s = lp.read_text()
    call = "            self._fall_off_exit(func, insns, start, end, _TERMINATORS)\n"
    assert s.count(call) == 1, "the tree's spu_lifter.py has no single 7154 call to remove"
    lp.write_text(s.replace(call, "            pass\n"))
    return t


def lift_and_build(tmp, tag, tree):
    d = tmp / tag
    d.mkdir()
    (d / "game.elf").write_bytes(elf())
    table = {"title": "synthetic",
             "kernel": {"ea": hex(K_EA), "lsa": hex(KLSA), "get_size": hex(len(KERNEL)), "entry": hex(KENTRY),
                        "code_end": hex(KEND), "span": hex(len(KERNEL)), "image_id": 51,
                        "data_ranges": ["0x%x-0x%x" % (KLSA, KENTRY)]},
             "jobs": [{"ea": hex(J_EA), "image_id": 60, "data_ranges": ["0x100-0x130", "0x%x-0x180" % CUT]}]}
    (d / "table.json").write_text(json.dumps(table))
    r = subprocess.run([sys.executable, "-I", str(TOOL), str(d / "game.elf"), str(tree), str(d / "out"),
                        str(d / "table.json")], capture_output=True, text=True)
    if r.returncode:
        print(r.stdout, r.stderr)
        raise SystemExit("FAIL lift_igjobs.py (%s)" % tag)
    man = json.loads((d / "out/igjobs_manifest.json").read_text())
    spu = TREE / "runtime/spu"
    consts = {"IL_R3_0": il(3, 0), "BRASL_KERNEL": brasl(0, KENTRY), "STOP_DEAD": stop(0xDEA),
              "KLSA": KLSA, "K_EA": K_EA, "J_EA": J_EA, "CUT": CUT}
    src = DRIVER
    for k, v in consts.items():
        src = re.sub(r"\b%s\b" % k, "0x%Xu" % v, src)
    (d / "driver.c").write_text(src)
    (d / "images.c").write_text("".join(
        f"const unsigned char {n}[] = {{{','.join(str(x) for x in raw)}}};\nconst unsigned {n}_len = {len(raw)};\n"
        for n, raw in (("kernel", KERNEL), ("job", JOB))))
    sources = ["spu_channels.c", "spu_drain.c", "spu_lockstep.c", "spu_coherency.c", "spu_workload.c", "spurs_policy.c",
               "spurs_job.c", "spu_tsp_weak.c", "spu_vm_pagemap.c", "spurs_policy_blob_weak.c", "spu_interp.c"]
    lifted = [str(d / "out" / m["name"] / "spu_recomp.c") for m in man["regions"]]
    binary = d / "falloff"
    r = subprocess.run([os.environ.get("CC", "cc"), "-std=gnu17", "-O1", "-UNDEBUG", "-w", "-I" + str(TREE / "include"),
                        "-I" + str(spu), "-I" + str(TREE / "runtime/platform"), "-I" + str(TREE / "runtime/diag"),
                        str(d / "driver.c"), str(d / "images.c"), str(d / "out/igjobs_register.c"), *lifted,
                        *[str(spu / s) for s in sources], str(TREE / "runtime/platform/win32_compat.c"),
                        str(TREE / "runtime/diag/kz3_wait_acct.c"), "-pthread", "-lm", "-rdynamic", "-o", str(binary)],
                       capture_output=True, text=True)
    if r.returncode:
        print(r.stderr[-4000:])
        raise SystemExit("FAIL link against the runtime (%s)" % tag)
    out = d / "out"
    return dict(binary=binary, jsrc=(out / JNAME / "spu_recomp.c").read_text(), jlog=(out / (JNAME + ".log")).read_text(),
                ksrc=(out / ("igkernel_%08x" % K_EA) / "spu_recomp.c").read_text(), raw=out / "raw" / (JNAME + ".elf"))


env = {k: v for k, v in os.environ.items() if not k.startswith(("SPU_", "SPURS_", "YDKJ_", "LBP_", "KZ3_", "RC_"))}


def run(binary, r80):
    r = subprocess.run([str(binary), str(r80)], capture_output=True, text=True, timeout=30, cwd=binary.parent, env=env)
    m = re.search(r"status=0x(\w+) stop=0x(\w+) r3=0x(\w+) depth=(-?\d+) interp_cut=(\d+)", r.stdout)
    h = re.search(r"HANG pc=0x(\w+) r3=0x(\w+)", r.stdout)
    v = dict(rc=r.returncode, hang=bool(h), hang_pc=int(h.group(1), 16) if h else -1)
    if m:
        v.update(status=int(m.group(1), 16), stop=int(m.group(2), 16), r3=int(m.group(3), 16), depth=int(m.group(4)),
                 interp_cut=int(m.group(5)))
    print("  r80=%d -> %s" % (r80, v))
    return v


def finished(v, r3, via_cut):
    return v["rc"] == 0 and not v["hang"] and v.get("status") == 2 and v.get("stop") == 0x1234 and v.get("r3") == r3 \
        and v.get("depth") == 0 and (v.get("interp_cut", 0) > 0) == via_cut


def func_body(src, addr):
    m = re.search(r"SPU_ABI void %s_spu_func_%08X\(spu_context\* ctx\) \{\n(.*?)\n\}\n" % (JNAME, addr), src, re.S)
    return m.group(1) if m else ""


# the encodings above are what they claim to be (the tree's own disassembler)
sys.path.insert(0, str(TREE / "tools"))
from spu_disasm import disassemble_spu
dis = {i.addr: i for i in disassemble_spu(words([w for _, w, _ in JOB_CODE]), 0x130)}
check(all(dis[a].mnemonic == mn for a, _, mn in JOB_CODE), "synthetic job decodes as written")
check(dis[0x134].operands.replace(" ", "").endswith("0x16C") and dis[0x174].operands.replace(" ", "").endswith("0x138"),
      "synthetic job: `brz $r80` -> B 0x16C, B's `br` at 0x174 -> 0x138")
check("R&C patch 7154" in (TREE / "tools/spu_lifter.py").read_text(), "the tree's spu_lifter.py carries patch 7154")

with tempfile.TemporaryDirectory(prefix="spu-falloff-") as tmp:
    tmp = Path(os.environ.get("RC_TEST_KEEP") or tmp).resolve()   # RC_TEST_KEEP=DIR keeps the lifts and binaries there
    tmp.mkdir(parents=True, exist_ok=True)
    fixed = lift_and_build(tmp, "fixed", TREE)
    ctrl = lift_and_build(tmp, "control", control_tree(tmp))

    exit_line = "{ ctx->pc = 0x174; g_spu_trampoline_fn = spu_indirect_branch; return; }"
    fb, cb = func_body(fixed["jsrc"], 0x16C), func_body(ctrl["jsrc"], 0x16C)
    check(bool(fb) and fb.rstrip().endswith(exit_line), "fixed lift: B (0x16C) ends with the dispatcher exit at 0x174")
    warn = [l for l in fixed["jlog"].splitlines() if l.startswith("[spu_lifter] warning:")]
    check(len(warn) == 1 and ("%s: function 0x16C" % JNAME) in warn[0] and "at 0x174" in warn[0],
          "fixed lift: one warning line naming the image and 0x16C -> 0x174")
    check(bool(cb) and "spu_indirect_branch" not in cb and "SPU_HOP" not in cb and "g_spu_trampoline_fn" not in cb,
          "control lift: B has no exit (the lift before 7154)")
    check(fixed["ksrc"] == ctrl["ksrc"], "kernel spu_recomp.c byte-identical with and without 7154")
    delta = [l for l in difflib.unified_diff(ctrl["jsrc"].splitlines(), fixed["jsrc"].splitlines(), lineterm="", n=0)
             if l[:1] in "+-" and not l.startswith(("+++", "---"))]
    check(len(delta) == 2 and all(l.startswith("+") for l in delta) and "R&C patch 7154" in delta[0] and exit_line in delta[1],
          "job spu_recomp.c: the only difference is the two inserted lines (%d changed)" % len(delta))

    # the code_end form (the overlay's own shape): spu_lifter.py directly, --code-end at the cut and past the br
    for ce, want in ((CUT, True), (0x178, False)):
        o = tmp / ("codeend_%x" % ce)
        r = subprocess.run([sys.executable, "-I", str(TREE / "tools/spu_lifter.py"), "--auto-functions", str(fixed["raw"]),
                            "--base", "0x100", "--symbol-prefix", "ce_", "-o", str(o), "--code-end", hex(ce),
                            "--data-range", "0x100-0x130"], capture_output=True, text=True)
        s = (o / "spu_recomp.c").read_text() if r.returncode == 0 else ""
        has = "ctx->pc = 0x%X; g_spu_trampoline_fn = spu_indirect_branch;" % ce in s
        w = "[spu_lifter] warning: ce: function 0x16C" in r.stderr
        check(r.returncode == 0 and has == want and w == want,
              "--code-end 0x%X: %s" % (ce, "exit + warning (the cut overlay's shape)" if want else
                                        "no exit, no warning (the range ends after the `br`)"))

    print("fixed:")
    check(finished(run(fixed["binary"], 0), 0x111, True),
          "fixed r80=0: B's exit reaches the interpreter at 0x174, its `br` rejoins, the job returns: stop 0x1234, r3 = 0x111")
    check(finished(run(fixed["binary"], 1), 0x11, False), "fixed r80=1: B skipped, stop 0x1234, r3 = 0x11")
    print("negative control (the lift before 7154):")
    v0 = run(ctrl["binary"], 0)
    v1 = run(ctrl["binary"], 1)
    ctrl_fails = v0["hang"]
    print(("PASS " if ctrl_fails else "FAIL ") + "negative control loops: r80=0 still running after 5 s at pc 0x%X" % v0["hang_pc"])
    if not ctrl_fails:
        failures.append("negative control did not loop: the test does not see the bug")
    check(v0["hang"] and v0["hang_pc"] == 0x16C, "control r80=0: the lane loops on B's own start 0x16C (the A4O 0x112BC shape)")
    check(finished(v1, 0x11, False), "control r80=1: B not taken, the job finishes (data-dependent, as the stall was)")

if failures:
    raise SystemExit("FAILED: " + "; ".join(failures))
print("PASS test_spu_lifter_fall_off_exit")
