#!/usr/bin/env python3
"""Lift Insomniac's igPm job kernel and its job blobs, and write their registration TU (igjobs_register.c).

    nix develop .#re --command tools/sandbox.sh -- python3 -I tools/spu/lift_igjobs.py \\
        ELF PS3RECOMP_DIR OUT_DIR TABLE
    (ELF = work/bin/acit120/EBOOT.elf, PS3RECOMP_DIR = work/ps3recomp-patched, OUT_DIR = work/spu/acit120/lift,
     TABLE = data/titles/acit120_igjobs.json)

A Crack in Time, Nexus, A4O and FFA run a SPURS workload "igPm" whose 0x230-byte policy module (a loader; it stays
interpreted, patch 7034) GETs Insomniac's job kernel from the EBOOT to LS 0x3F580 and calls it; the kernel then GETs each
job's code from the job header's code EA to the header's LS destination and calls its entry (the RE notes sections 30-31).
Both come from fixed EBOOT addresses, so they are lifted at their load addresses and registered as verified streamed regions
(spu_overlay_register_verified_region): the GET from the registered EA to the registered LS address makes the span resident,
the first dispatch compares the code bytes, and the interpreted policy module hands over to the lifted code (patch 7039).
A job blob starts with four `ila $r2` words (a signature), then the job header's quad 0 at +0x10: w0 hi16 << 2 = LS
destination, w1 hi16 << 2 = DMA size, w1 lo16 << 2 = bss address, w2 hi16 << 2 = bss size, w2 lo16 << 2 = entry (the
kernel's decode at LS 0x3F838..0x3F860). Blobs whose header holds other words (a layout the PPU relocates) need "lsa",
"size" and "entry" in the table, from a run with RC_SPU_GETLOG (patch 7038).

TABLE: {"kernel": {"ea", "lsa", "get_size", "entry", "code_end", "span", "image_id", "data_ranges"?},
        "jobs": [{"ea", "image_id", "lsa"?, "size"?, "entry"?, "code_end"?, "span"?, "data_ranges"?, "extra_funcs"?,
                  "callback_brsl"?}],
        "overlays": [{"ea", "image_id", "lsa", "size", "entry", "code_end"?, "span"?, "data_ranges"?, ...}],
        "plugins": [{"ea", "image_id", "size"?, "entry_off"?, "code_end_off"?, "span"?, "canon"?, ...}]}
A job's "span" (2026-12-10) is the registered resident span (bytes from its LS address), default its DMA size: a job whose
size holds a data tail the job itself GETs into (A4O igCollBroad 0x00D3C580: code to 0x72C0, a GETL to 0x73C0) gives
span = code_end - lsa, or that GET clears the residency slot (spu_overlay_note_get) and every later hop into the job runs
interpreted. code_end - lsa <= span <= size. "overlays" (2026-12-10): code blobs a job GETs to a fixed LS address (A4O
igCollNarrow's format-B overlays); fields as a job with lsa/size/entry required, lifted as igovl_<ea>_<lsa> (one entry
per observed (EA, LS) pair; the same EA may be listed at several LS addresses with distinct image ids) and registered the
same way; kept out of "jobs" so the per-job lists (RC_A4O_IGJOB_IMAGES, a4o_igjobcap.c) stay the 27 jobs.
An overlay's position-independent jump tables (pic_jump_tables, 2026-12-10: the five format-B overlays switch through a
table after a `bi $r3`, addressed from a `brsl`-captured pc) add their case bodies as extra function entries, else the
lifted `bi` misses in dispatch and every case runs interpreted; "pic_jump_tables": false turns that off for one entry,
the manifest lists what was found ("jump_tables").
"plugins" (2026-12-10, R&C patch 7152): position-independent code blobs a job GETs to an LS address that changes between
loads (A4O igFXVis's per-effect-type plugins: buffers carved from a heap whose base depends on a count the PPU passes,
the RE notes s.44). Each is lifted ONCE with spu_lifter.py --reloc at the canonical base "canon" (default 0x3C000, any
base works: lookups are keyed by image) as igplug_<ea>, and registered with spu_overlay_register_verified_region_reloc:
a GET of the EA to any LS address makes that placement resident, its code bytes are compared at the placement, and the
lifted code adds ctx->reloc_delta to every address it derives from its own pc. Geometry, all offsets from the blob
start, from the header quad at +0x10 unless given: size = w1 hi16 << 2 (the DMA size), entry_off = w2 lo16 << 2 (the
caller enters at buffer + this), code_end_off = roundup16(w0 hi16 << 2) (code and read-only constants; the rest of the
DMA size and the buffer stay outside the span). The 0x20-byte header is a data range.
("framed_bisl" (kernel, default true): patch 7099; "callback_brsl" (kernel and jobs, default true): patch 7106, false
lifts every `brsl $rN` as a host call bracket as before.)
Run-time switches of the generated TU: RC_IGJOBS=0 registers nothing (all interpreted); RC_IGJOBS_INTERP=EA[,EA...] (hex)
leaves only those regions unregistered (interpreted), the rest lifted: a per-job A/B on one exe.
Writes (all derived from game code, never committed): OUT_DIR/<name>/spu_recomp.[ch], OUT_DIR/<name>.log,
OUT_DIR/igjobs_register.c (the lifted code bytes as verification segments, image registration, constructor),
OUT_DIR/igjobs_manifest.json. Never deletes anything else in OUT_DIR, so it runs after tools/spu/spu_lift.py.
"""
import importlib.util, json, os, struct, subprocess, sys


def load(path, name):
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def segments(d):
    phoff, = struct.unpack(">Q", d[0x20:0x28])
    phentsize, phnum = struct.unpack(">HH", d[0x36:0x3A])
    out = []
    for i in range(phnum):
        p = d[phoff + i * phentsize: phoff + (i + 1) * phentsize]
        if struct.unpack(">I", p[0:4])[0] == 1:
            off, va, _pa, filesz = struct.unpack(">QQQQ", p[8:40])
            out.append((va, off, filesz))
    return out


def ea_bytes(d, segs, ea, n):
    for va, off, fsz in segs:
        if va <= ea and ea + n <= va + fsz:
            return d[off + ea - va: off + ea - va + n]
    raise SystemExit("EA 0x%x+0x%x is not inside a PT_LOAD's file bytes" % (ea, n))


def h(v):
    return int(v, 16) if isinstance(v, str) else int(v)


def ila_r2(w):
    return (w >> 25) == 0x21 and (w & 0x7F) == 2


def job_geometry(d, segs, j):
    """(lsa, size, entry) of a job blob: from the table when given, else from the header quad at +0x10."""
    ea = h(j["ea"])
    hdr = ea_bytes(d, segs, ea, 0x20)
    if not all(ila_r2(w) for w in struct.unpack(">4I", hdr[:16])):
        raise SystemExit("job 0x%x: no `ila $r2` x4 signature" % ea)
    w0, w1, w2 = struct.unpack(">3I", hdr[16:28])
    lsa = h(j["lsa"]) if "lsa" in j else (w0 >> 16) << 2
    size = h(j["size"]) if "size" in j else (w1 >> 16) << 2
    entry = h(j["entry"]) if "entry" in j else (w2 & 0xFFFF) << 2
    if not (size >= 0x20 and lsa + size <= 0x3F580 and lsa < entry < lsa + size):
        raise SystemExit("job 0x%x: header does not describe a job (lsa 0x%x size 0x%x entry 0x%x); give lsa/size/entry"
                         % (ea, lsa, size, entry))
    return lsa, size, entry


PLUGIN_CANON = 0x3C000


def plugin_geometry(d, segs, p):
    """(size, entry_off, code_end_off, span, canon) of a relocatable plugin blob (offsets from its start)."""
    ea = h(p["ea"])
    hdr = ea_bytes(d, segs, ea, 0x20)
    if not all(ila_r2(w) for w in struct.unpack(">4I", hdr[:16])):
        raise SystemExit("plugin 0x%x: no `ila $r2` x4 signature" % ea)
    w0, w1, w2 = struct.unpack(">3I", hdr[16:28])
    size = h(p["size"]) if "size" in p else (w1 >> 16) << 2
    entry = h(p["entry_off"]) if "entry_off" in p else (w2 & 0xFFFF) << 2
    cend = h(p["code_end_off"]) if "code_end_off" in p else ((((w0 >> 16) << 2) + 15) & ~15)
    span = h(p["span"]) if "span" in p else cend
    canon = h(p.get("canon", PLUGIN_CANON))
    if not (0x20 <= entry < cend <= size and cend <= span <= size and 0 < canon and canon % 16 == 0 and
            canon + size <= 0x40000):
        raise SystemExit("plugin 0x%x: needs 0x20 <= entry_off < code_end_off <= size, code_end_off <= span <= size, "
                         "canon + size inside LS (size 0x%x entry_off 0x%x code_end_off 0x%x span 0x%x canon 0x%x)"
                         % (ea, size, entry, cend, span, canon))
    return size, entry, cend, span, canon


def pic_jump_tables(img, base, entry, code_end):
    """Position-independent jump tables of an ig overlay blob: [(bi_addr, table_base, [targets])].

    A4O igCollNarrow's format-B overlays switch through a table that sits right after the `bi` and is addressed from a
    pc captured at run time (the RE notes s.43, 0x00EC4A00 at LS 0x11300):
        ila $r19, 0xA0 ; brsl $r126, 0x113C0 (next) ; sf $r126, $r19, $r126   -> r126 = 0x11320
        ila $r61, 0x204 ; a $r53, $r61, $r126                                 -> r53 = 0x11524 (table base)
        clgti $r51, $r57, 4 (5 entries) ; lqx $r54, $r53, $r56 ; rotqby ; a $r3, $r52, $r53 ; brnz $r51 ; bi $r3
        0x11524: 0xA4, 0x194, 0x29C, -0xE8, 0x3B4  (table-relative)  -> 0x115C8, 0x116B8, 0x117C0, 0x1143C, 0x118D8
    find_spu_functions.py's jump-table seeds take only an `ila` of an in-code address, so these targets are never function
    starts: the lifted `bi $r3` misses in dispatch and the case bodies run in the interpreter (A4O run 1210-102007: entries
    0x115C8/0x115E0/0x116B8 and 0x12438/0x12478/0x128E0/0x12928). Constants are tracked linearly (ila/il, brsl's link =
    its next pc, sf, a; any other write forgets its target registers), a table counts only with its `clgti` bound within 24
    instructions before the `bi` and every target 4-aligned inside [entry, code_end)."""
    n = len(img) // 4
    ws = struct.unpack(">%dI" % n, img[:n * 4])
    val, tables = {}, []
    window = []   # (addr, kind, info) of recent lqx / clgti
    for i, w in enumerate(ws):
        a = base + 4 * i
        if a < entry or a >= code_end:
            continue
        rt, ra, rb = w & 0x7F, (w >> 7) & 0x7F, (w >> 14) & 0x7F
        op4, op7, op8, op9, op11 = w >> 28, w >> 25, w >> 24, w >> 23, w >> 21
        if op11 == 0x1A8 and ra != 0:                                    # bi $rA
            lq = [x for x in window if x[1] == "lqx" and a - x[0] <= 24 * 4]
            cl = [x for x in window if x[1] == "clgti" and a - x[0] <= 24 * 4]
            if lq and cl:
                tb, cnt = lq[-1][2], cl[-1][2] + 1
                if entry <= tb and tb + 4 * cnt <= code_end and 1 < cnt <= 64:
                    offs = struct.unpack(">%di" % cnt, img[tb - base:tb - base + 4 * cnt])
                    tg = [(tb + o) & 0x3FFFF for o in offs]
                    if all(t % 4 == 0 and entry <= t < code_end for t in tg):
                        tables.append((a, tb, tg))
            window = []
            continue
        if op7 == 0x21:                                                  # ila
            val[rt] = (w >> 7) & 0x3FFFF
        elif op9 == 0x081:                                               # il
            v = (w >> 7) & 0xFFFF
            val[rt] = (v - 0x10000 if v & 0x8000 else v) & 0xFFFFFFFF
        elif op9 == 0x066:                                               # brsl: link = next pc
            val[rt] = a + 4
        elif op11 == 0x040:                                              # sf rt = rb - ra
            val[rt] = ((val[rb] - val[ra]) & 0xFFFFFFFF) if ra in val and rb in val else None
        elif op11 == 0x0C0:                                              # a rt = ra + rb
            val[rt] = ((val[ra] + val[rb]) & 0xFFFFFFFF) if ra in val and rb in val else None
        elif op11 == 0x1C4:                                              # lqx rt, ra, rb: a table base in code?
            for r in (ra, rb):
                v = val.get(r)
                if v is not None and entry <= v < code_end:
                    window.append((a, "lqx", v))
            val[rt] = None
        elif op8 == 0x5C:                                                # clgti: unsigned bound -> count - 1
            imm = (w >> 14) & 0x3FF
            window.append((a, "clgti", imm - 0x400 if imm & 0x200 else imm))
            val[rt] = None
        else:
            val[rt] = None
            if op4 in (0x8, 0xB, 0xC, 0xD, 0xE, 0xF):                   # RRR forms: the target is in bits 21..27
                val[(w >> 21) & 0x7F] = None
        val = {r: v for r, v in val.items() if v is not None}
    return tables


def code_end_check(what, img, base, entry, code_end):
    """Refuse a code_end that cuts code: the last instruction before it (nop/lnop padding skipped) must end its block
    (br, bra, bi, iret, stop, stopd). spu_lifter.py chains a function that falls through only into the next function
    start; at code_end there is none, so the lifted block returns with ctx->pc still at its own start and the drain
    re-dispatches the same block for ever. A4O igCollNarrow overlay A 0x00EC4580 @0x10E80 (the RE notes s.47): code_end
    0x112C0 cut `br 0x11014` at 0x112C0, so the block 0x112BC (`il $r19, 0`, reached by `brz $r42` @0x11008) spun with
    the lane parked at pc 0x112BC (Luminopolis stall, 3 of 4 runs, 2026-12-10)."""
    for a in range(code_end - 4, entry - 4, -4):
        w = struct.unpack_from(">I", img, a - base)[0]
        op9, op11 = w >> 23, w >> 21
        if op11 in (0x201, 0x001):                                       # nop, lnop
            continue
        if op9 in (0x064, 0x060) or op11 in (0x1A8, 0x1AA, 0x000, 0x140):  # br, bra; bi, iret, stop, stopd
            return
        raise SystemExit("%s: code_end 0x%x cuts code: the last instruction before it (0x%x, word %08x) does not end its "
                         "block, so the lifted block would loop on its own start; move code_end past the block's "
                         "br/bi" % (what, code_end, a, w))
    raise SystemExit("%s: no code between entry 0x%x and code_end 0x%x" % (what, entry, code_end))


def lift(tools, wrap, bsw, out, name, img, base, entry, code_end, data_ranges, extra, framed_bisl=False, callback_brsl=True,
         reloc=False):
    epath = os.path.join(out, "raw", name + ".elf")
    open(epath, "wb").write(wrap(img, base=base, entry=entry))
    cmd = [sys.executable, os.path.join(tools, "spu_lifter.py"), "--auto-functions", epath, "--base", hex(base),
           "--symbol-prefix", name + "_", "-o", os.path.join(out, name), "--report", os.path.join(out, name + ".report.json"),
           "--code-end", hex(code_end)]
    if framed_bisl:
        # patch 7099: the kernel's job call (bisl) is an unwindable frame, so a job leaving through the kernel's
        # job-call return from deeper inside drops its dead host frames (A4O luminopolis host_depth leak)
        cmd += ["--framed-bisl"]
    if callback_brsl:
        # patch 7106: a `brsl $rN` whose callee calls rN back and leaves by `bi $r0` (the jobs' packer idiom) is a
        # branch that loads rN, not a host call (Nexus prison_transport host_depth 2000 halt at pc 0x4D10)
        if "--callback-brsl" not in open(os.path.join(tools, "spu_lifter.py")).read():
            raise SystemExit("%s/spu_lifter.py has no --callback-brsl (patch 7106): rebuild the patched tree" % tools)
        cmd += ["--callback-brsl"]
    if reloc:
        cmd += ["--reloc"]   # position-independent: lifted at base, run at base + ctx->reloc_delta (plugins, patch 7152)
    for r in data_ranges:
        cmd += ["--data-range", r]
    if extra:
        cmd += ["--extra-funcs", ",".join(extra)]
    r = subprocess.run(cmd, capture_output=True, text=True)
    open(os.path.join(out, name + ".log"), "w").write(r.stdout + r.stderr)
    if r.returncode:
        raise SystemExit("lift of %s FAILED:\n%s" % (name, r.stderr[-800:]))
    for f in ("spu_recomp.c", "spu_recomp.h"):
        bsw.debase_includes(os.path.join(out, name, f))
    src = open(os.path.join(out, name, "spu_recomp.c")).read()
    if "%sspu_func_%08X(" % (name + "_", entry) not in src:
        raise SystemExit("%s: the lift has no function at the entry 0x%x" % (name, entry))
    return src.count("\nSPU_ABI void %sspu_func_" % (name + "_"))


def main():
    elf, ps3, out, table_path = sys.argv[1:5]
    table = json.load(open(table_path))
    tools = os.path.join(ps3, "tools")
    sys.path.insert(0, tools)
    bsw = load(os.path.join(tools, "build_spu_workloads.py"), "bsw")
    from wrap_spu_elf import wrap
    d = open(elf, "rb").read()
    segs = segments(d)
    os.makedirs(os.path.join(out, "raw"), exist_ok=True)
    regs, man = [], {"title": table.get("title", ""), "regions": []}
    k = table["kernel"]
    kea, klsa, kget, kentry, kend, kspan, kid = (h(k[x]) for x in ("ea", "lsa", "get_size", "entry", "code_end", "span", "image_id"))
    kimg = ea_bytes(d, segs, kea, kget)
    name = "igkernel_%08x" % kea
    code_end_check(name, kimg, klsa, kentry, kend)
    nf = lift(tools, wrap, bsw, out, name, kimg, klsa, kentry, kend, k.get("data_ranges", []), k.get("extra_funcs", []),
              framed_bisl=k.get("framed_bisl", True), callback_brsl=k.get("callback_brsl", True))
    regs.append((name, kid, kea, klsa, kspan, klsa, kimg[:kend - klsa]))
    man["regions"].append(dict(name=name, kind="kernel", ea=hex(kea), lsa=hex(klsa), span=hex(kspan), entry=hex(kentry),
                               verify=[hex(klsa), hex(kend - klsa)], image_id=kid, functions=nf))
    jobs = [("job", j) for j in table.get("jobs", [])] + [("overlay", j) for j in table.get("overlays", [])]
    for kind, j in jobs:
        ea, iid = h(j["ea"]), int(j["image_id"])
        if kind == "overlay" and not all(x in j for x in ("lsa", "size", "entry")):
            raise SystemExit("overlay 0x%x: lsa, size and entry are required" % ea)
        lsa, size, entry = job_geometry(d, segs, j)
        img = ea_bytes(d, segs, ea, size)
        cend = h(j["code_end"]) if "code_end" in j else lsa + size
        span = h(j["span"]) if "span" in j else size
        if not (lsa < entry < cend <= lsa + size and cend - lsa <= span <= size):
            raise SystemExit("%s 0x%x: needs lsa < entry < code_end <= lsa + size and code_end - lsa <= span <= size "
                             "(lsa 0x%x entry 0x%x code_end 0x%x span 0x%x size 0x%x)" % (kind, ea, lsa, entry, cend, span, size))
        name = ("igjob_%08x" % ea) if kind == "job" else ("igovl_%08x_%05x" % (ea, lsa))
        if "code_end" in j:   # an explicit code_end must end on a block end (the DMA size default may hold data)
            code_end_check(name, img, lsa, entry, cend)
        dranges = j.get("data_ranges", ["0x%x-0x%x" % (lsa, lsa + 0x20)])
        extra = list(j.get("extra_funcs", []))
        jts = pic_jump_tables(img, lsa, entry, cend) if kind == "overlay" and j.get("pic_jump_tables", True) else []
        # the case bodies of a position-independent jump table become function starts, so the lifted `bi` finds them
        for _bi, _tb, tg in jts:
            extra += ["0x%x" % t for t in tg if "0x%x" % t not in extra]
        nf = lift(tools, wrap, bsw, out, name, img, lsa, entry, cend, dranges,
                  extra, callback_brsl=j.get("callback_brsl", True))
        # verify the code part only (the job may keep data after code_end that the PPU or the job itself rewrites); the
        # resident span is "span" (default the DMA size): a GET into the span by another EA drops the residency.
        # An overlay's verification also starts after its header (the data range at lsa): A4O's PPU rewrites every
        # igCollNarrow overlay's 0x30-byte header in memory before the SPU GETs it (func 0x007FE230 from the init loop
        # at 0x00756EEC over the table 0x00EB8D00: +0x00..+0x0C moved to +0x20..+0x2C, +0x00..+0x0C = 0xDEADDEAD), so
        # the file's header bytes never match and every overlay ran interpreted (the RE notes s.43, 2026-12-10).
        vlsa = lsa
        if kind == "overlay":
            hdr = {h(a): h(b) for a, b in (r.split("-") for r in dranges)}
            while vlsa in hdr and hdr[vlsa] > vlsa:
                vlsa = hdr[vlsa]
            if not vlsa <= entry < cend:
                raise SystemExit("overlay 0x%x: its header data ranges reach past the entry 0x%x" % (ea, entry))
        regs.append((name, iid, ea, lsa, span, vlsa, img[vlsa - lsa:cend - lsa]))
        man["regions"].append(dict(name=name, kind=kind, ea=hex(ea), lsa=hex(lsa), span=hex(span), entry=hex(entry),
                                   verify=[hex(vlsa), hex(cend - vlsa)], image_id=iid, functions=nf,
                                   **({"jump_tables": [dict(bi=hex(b), table=hex(tb), targets=[hex(t) for t in tg])
                                                       for b, tb, tg in jts]} if jts else {})))
    plugins = table.get("plugins", [])
    if plugins and "spu_overlay_register_verified_region_reloc" not in open(
            os.path.join(ps3, "runtime", "spu", "spu_overlay_residency.h")).read():
        raise SystemExit("%s has no spu_overlay_register_verified_region_reloc (patch 7152): rebuild the patched tree" % ps3)
    for p in plugins:
        ea, iid = h(p["ea"]), int(p["image_id"])
        size, eoff, cend, span, canon = plugin_geometry(d, segs, p)
        img = ea_bytes(d, segs, ea, size)
        name = "igplug_%08x" % ea
        nf = lift(tools, wrap, bsw, out, name, img, canon, canon + eoff, canon + cend,
                  p.get("data_ranges", ["0x%x-0x%x" % (canon, canon + 0x20)]), p.get("extra_funcs", []),
                  callback_brsl=p.get("callback_brsl", True), reloc=True)
        # lsa None = relocatable: registered at its canonical base, any placement (spu_overlay_register_verified_region_reloc)
        regs.append((name, iid, ea, None, span, canon, img[:cend]))
        man["regions"].append(dict(name=name, kind="plugin", ea=hex(ea), canon=hex(canon), span=hex(span),
                                   entry_off=hex(eoff), size=hex(size), verify=[hex(canon), hex(cend)], image_id=iid,
                                   functions=nf))
    ids = [r[1] for r in regs]
    if len(set(ids)) != len(ids):
        raise SystemExit("image ids are not unique: %s" % sorted(i for i in ids if ids.count(i) > 1))
    L = ["/* igjobs_register.c -- GENERATED by tools/spu/lift_igjobs.py. Do not edit; derived from game code, never committed.",
         " * Insomniac's igPm job kernel and job blobs of \"%s\" as verified streamed regions (patch 7039): a GET from the" % man["title"],
         " * registered EA to the registered LS address makes the span resident; the first dispatch compares these bytes. */",
         "#include <stdint.h>", "#include <stdio.h>", "#include <stdlib.h>", "#include \"spu_overlay_residency.h\"", "", "extern void spu_begin_image(int image_id);"]
    for name, iid, ea, lsa, span, vlsa, vb in regs:
        L.append("extern void %sspu_recomp_register(void);" % (name + "_"))
        L.append("static const uint8_t k_%s[%d] = {" % (name, len(vb)))
        for o in range(0, len(vb), 24):
            L.append("    " + ",".join("0x%02x" % x for x in vb[o:o + 24]) + ",")
        L.append("};")
    L += ["",
          "/* RC_IGJOBS_INTERP=EA[,EA...] (hex, any separator): leave these regions (the kernel or single jobs) unregistered, so",
          " * they run interpreted while everything else stays lifted: a per-job lifted/interpreted A/B on one exe. */",
          "static int rc_igjobs_interp(uint32_t ea)", "{",
          "    const char* e = getenv(\"RC_IGJOBS_INTERP\");",
          "    while (e && *e) {",
          "        char* end; const unsigned long v = strtoul(e, &end, 16);",
          "        if (end == e) { e++; continue; }",
          "        if ((uint32_t)v == ea) return 1;",
          "        e = end;", "    }",
          "    return 0;", "}",
          "", "void rc_igjobs_register_all(void)", "{"]
    for name, iid, ea, lsa, span, vlsa, vb in regs:
        L.append("    if (rc_igjobs_interp(0x%08X)) fprintf(stderr, \"[igjobs] RC_IGJOBS_INTERP: %s (EA 0x%08X, image %d) left interpreted\\n\");"
                 % (ea, name, ea, iid))
        L.append("    else {")
        L.append("    spu_begin_image(%d); %sspu_recomp_register();" % (iid, name + "_"))
        L.append("    { const spu_overlay_code_segment s = { 0x%05X, %d, k_%s };" % (vlsa, len(vb), name))
        if lsa is None:   # a relocatable plugin: vlsa is its canonical base
            L.append("      spu_overlay_register_verified_region_reloc(0x%08X, 0x%X, 0x%05X, %d, &s, 1); }" % (ea, span, vlsa, iid))
        else:
            L.append("      spu_overlay_register_verified_region(0x%08X, 0x%05X, 0x%X, %d, &s, 1); }" % (ea, lsa, span, iid))
        L.append("    }")
    L += ["    spu_begin_image(0);", "}", "",
          "/* RC_IGJOBS=0: register nothing (the kernel and every job run interpreted, as before; an A/B switch on one exe). */",
          "__attribute__((constructor)) static void rc_igjobs_register_ctor(void)", "{",
          "    const char* e = getenv(\"RC_IGJOBS\");", "    if (e && *e == '0') return;",
          "    rc_igjobs_register_all();", "}", ""]
    open(os.path.join(out, "igjobs_register.c"), "w").write("\n".join(L))
    json.dump(man, open(os.path.join(out, "igjobs_manifest.json"), "w"), indent=1)
    print(json.dumps(man, indent=1))


if __name__ == "__main__":
    main()
