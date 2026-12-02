#!/usr/bin/env python3
"""Run the two production D3D12 chooser calls with fake DXGI adapters on the host."""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile


def chooser_call(path):
    pattern = r"(?m)^\s*if\s*\((rsx_d3d12_create_device\([^;]+?\))\s*<\s*0\s*\)"
    (call,) = re.findall(pattern, path.read_text(encoding="utf-8"))
    return " ".join(call.split())


def main():
    here = Path(__file__).resolve().parent
    default = here.parents[2] / "work/ps3recomp-patched"
    tree = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(os.environ.get("RC_P3R_TREE", default))
    video = tree / "libs/video"
    calls = (
        ("LIVE_CALL", "rsx_live_draw.c"),
        ("BACKEND_CALL", "rsx_d3d12_backend.c"),
    )
    cases = (
        ("default", None, None, "high-performance adapter", "00000011:00001234", 0, False),
        ("low-power", "1", None, "minimum-power adapter", "00000022:00005678", 0, False),
        ("forced-warp", "1", "1", "WARP, RSX_D3D12_WARP=1", "00000033:0000008C", 1, False),
        ("fake-warp", None, "1", "WARP, RSX_D3D12_WARP=1", "00000022:00005678", 0, True),
        ("factory4", "1", None, "DXGI adapter order", "00000011:00001234", 0, False),
    )
    good = True
    with tempfile.TemporaryDirectory(prefix="rc-d3d12-selection-") as tmp:
        tmp = Path(tmp)
        (tmp / "dxgi1_6.h").touch()
        (tmp / "d3d12_calls.h").write_text(
            "".join(f"#define {name} ({chooser_call(video / file)})\n" for name, file in calls),
            encoding="utf-8",
        )
        exe = tmp / "d3d12_selection"
        subprocess.run(
            [os.environ.get("CC", "cc"), "-std=gnu17", "-Wall", "-Wextra", "-Werror",
             f"-I{tmp}", f"-I{video}", str(here / "test_d3d12_selection.c"), "-o", str(exe)],
            check=True,
        )
        for renderer, who in (("live", "live renderer"), ("backend", "d3d12 backend")):
            for case, igpu, warp, route, luid, software, warn in cases:
                env = {k: v for k, v in os.environ.items() if k not in {"CELLMARK_IGPU", "RSX_D3D12_WARP"}}
                if igpu is not None:
                    env["CELLMARK_IGPU"] = igpu
                if warp is not None:
                    env["RSX_D3D12_WARP"] = warp
                result = subprocess.run(
                    [str(exe), renderer, case, luid.split(":")[1]],
                    capture_output=True, text=True, env=env,
                )
                prefix = re.escape(f"[D3D12] device ({who}, {route}):")
                device = re.search(rf"^{prefix}.*$", result.stdout, re.M)
                warned = "WARNING: EnumWarpAdapter returned hardware" in result.stderr
                errors = []
                if result.returncode:
                    errors.append("wrong selection")
                if not device or f"LUID={luid}" not in device[0] or f"software={software} " not in device[0]:
                    errors.append("missing device log fields")
                if warned != warn:
                    errors.append("wrong hardware WARP warning")
                if errors:
                    print(f"FAIL {renderer} {case}: {', '.join(errors)}")
                    print(result.stdout + result.stderr, end="")
                    good = False
                else:
                    print(f"PASS {renderer} {case}")
    return 0 if good else 1


if __name__ == "__main__":
    sys.exit(main())
