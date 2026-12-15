#!/usr/bin/env python3
"""Put native kernels behind lifted SPU functions (R&C 2026-12-10): a source rewrite of a finished SPU lift.

  python3 -I tools/spu/native_hooks.py LIFT_DIR [--check]
      LIFT_DIR  a title's lift directory (work/spu/<game>/lift); every hook below whose job directory exists there is
                applied to <job>/spu_recomp.c, in place, idempotently (an applied hook is left as it is)
      --check   change nothing; exit 1 when a hook's job is present but not applied (or its function is missing)

tools/spu/spu_lift.py runs it as the lift's last step, so lift_spu.sh output always carries the hooks. For each hook
the lifted definition `SPU_ABI void <job>_spu_func_<ADDR>(spu_context* ctx) {` is renamed `static ... _lifted`, and
right after it come `#include "rc_spu_native_lifted.h"` (port/rc/spu_native: the switch, the verify mode, the kernel)
and a function under the original name: off = a tail call of the lifted code; on = the native kernel + SPU_RET;
verify = both, the lifted result kept. The registration table and every hop keep the original name, so every entry to
the address (brsl, hop, the dispatcher) passes the switch. port/rc/CMakeLists.txt adds port/rc/spu_native to the
include path of the hooked jobs' TUs (RC_SPU_NATIVE_JOBS). Default off: the build's behaviour changes only when the
switch is set. A lift without the job (another title) is left alone.
"""
import os
import re
import sys

# job directory, function address, switch name, kernel call (args: ctx, LS base, gate snapshot, registers), what
HOOKS = [
    {"job": "jobmod_24a6b4a806a9_e1390", "addr": 0x48B8, "switch": "RC_NATIVE_LIGHTSHRUBS",
     "mode": "rcn_lightshrubs_mode", "kernel": "rcn_lightshrubs_48b8", "verify": "rcn_lightshrubs_verify",
     "what": "JobLightShrubs light_shrub_batch 0x48B8-0x4F40 (RC1, RC2, RC3, DLHD: same job, same lift)"},
]
MARK = "/* R&C native hook (tools/spu/native_hooks.py)"


def wrapper(h, name):
    return """
%(mark)s: %(what)s; %(switch)s, port/rc/spu_native */
#include "rc_spu_native_lifted.h"
SPU_ABI void %(name)s(spu_context* ctx) {
    const int rcn_m = %(mode)s();
    if (__builtin_expect(rcn_m == 1, 0)) {
        SPU_LS_LOCALS
        %(kernel)s(ctx, spu__ls, spu__lsdbg, ctx->gpr);
        SPU_RET(ctx);
    }
    if (__builtin_expect(rcn_m == 2, 0)) { %(verify)s(ctx, %(name)s_lifted); return; }
    SPU_HOP_TAIL(%(name)s_lifted(ctx));
}
""" % dict(h, mark=MARK, name=name)


def apply(path, h):
    """0 = applied now, 1 = already applied, 2 = function not found"""
    name = "%s_spu_func_%08X" % (h["job"], h["addr"])
    text = open(path).read()
    if (name + "_lifted(") in text:
        return 1
    head = "SPU_ABI void %s(spu_context* ctx) {\n" % name
    i = text.find(head)
    if i < 0 or not (i == 0 or text[i - 1] == "\n"):
        return 2
    m = re.compile(r"^\}\n", re.M).search(text, i)
    if not m:
        return 2
    body = "static " + head.replace(name + "(", name + "_lifted(", 1) + text[i + len(head):m.end()]
    text = text[:i] + body + wrapper(h, name) + text[m.end():]
    tmp = path + ".tmp"
    with open(tmp, "w") as f:
        f.write(text)
    os.replace(tmp, path)
    return 0


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    check = "--check" in sys.argv[1:]
    if len(args) != 1 or not os.path.isdir(args[0]):
        sys.exit(__doc__)
    lift = args[0]
    rc = 0
    for h in HOOKS:
        src = os.path.join(lift, h["job"], "spu_recomp.c")
        if not os.path.exists(src):
            continue
        name = "%s_spu_func_%08X" % (h["job"], h["addr"])
        if check:
            t = open(src).read()
            ok = (name + "_lifted(") in t and MARK in t
            print("native_hooks: %s %s %s" % (h["job"], "0x%X" % h["addr"], "applied" if ok else "NOT applied"))
            rc |= 0 if ok else 1
            continue
        r = apply(src, h)
        if r == 2:
            print("native_hooks: %s: %s not found" % (src, name), file=sys.stderr)
            rc = 1
        else:
            print("native_hooks: %s 0x%X %s (%s)" % (h["job"], h["addr"], "hooked" if r == 0 else "already hooked", h["switch"]))
    return rc


if __name__ == "__main__":
    sys.exit(main())
