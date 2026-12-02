#!/usr/bin/env python3
"""Check the CPU features enforced at startup by a default player build."""

import argparse
import ctypes
from ctypes import wintypes
from pathlib import Path
import platform
import re
import sys

# Match the launcher tools' import path on embeddable Windows Python.
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import firstrun_check

ROOT = HERE.parent.parent

SSE41 = frozenset({"SSE4.1"})

# Feature names from port/rc/rc_cpu_check.c:19 and their Linux x86 flag names.
LINUX_FLAGS = {
    "SSE4.1": "sse4_1", "SSE4.2": "sse4_2", "POPCNT": "popcnt",
    "AVX": "avx", "AVX2": "avx2", "FMA": "fma", "BMI1": "bmi1",
    "BMI2": "bmi2", "F16C": "f16c",
}

# Microsoft IsProcessorFeaturePresent / winnt.h PF_*_INSTRUCTIONS_AVAILABLE.
# The API has no individual PF values for POPCNT, FMA, BMI1, BMI2 or F16C.
WINDOWS_PF = {"SSE4.1": 37, "SSE4.2": 38, "AVX": 39, "AVX2": 40}


def _cmake_source(path):
    lines = path.read_text(encoding="utf-8").splitlines()
    return "\n".join(command for line in lines if (command := line.partition("#")[0].strip()))


def _spu_requirement(profile, source):
    # cmake/rc_spu_sse41_images.cmake:28-40 selects and configures lifted images.
    default = re.search(r"(?ms)^function\(rc_spu_sse41_default game out\)\n(.*?)\nendfunction\(\)$", source)
    if not default or not re.search(r'(?m)^set\(\$\{opts\} "[^"\n]*;-msse4\.1;[^"\n]*" PARENT_SCOPE\)$', source):
        raise ValueError("unrecognized lifted SPU build settings")
    branch = re.search(rf'(?m)^(?:if|elseif)\(game STREQUAL "{re.escape(profile)}"\)\nset\(list ([^\n]*)\)$',
                       default[1])
    if not branch or branch[1].strip('"') in ("", "NONE"):
        return frozenset()
    variable = re.fullmatch(r'\$\{(\w+)\}', branch[1])
    if variable:
        assignment = re.search(rf'(?m)^set\({variable[1]}\s+([\w;\s]+)\)$', source)
        if not assignment or not assignment[1].strip():
            raise ValueError("unrecognized lifted SPU image list")
    return SSE41


def _runtime_requirement(root, runtime_cmake):
    # firstrun.py:377-390 passes PS3RECOMP_DIR and the player MinGW toolchain.
    # The SDK CMakeLists.txt:335-340 adds -msse4.1 privately to ps3recomp_runtime
    # when PS3RECOMP_HAS_MSSE41 is true. Both default x64 toolchains support it.
    sdk = Path(runtime_cmake) if runtime_cmake is not None else root / "ps3recomp" / "CMakeLists.txt"
    try:
        source = _cmake_source(sdk)
    except FileNotFoundError:
        if runtime_cmake is not None:
            raise
        # A checkout may not have prepared its SDK yet. Use the port's runtime
        # option selector for the pinned default build in that case.
        port = _cmake_source(root / "port" / "rc" / "CMakeLists.txt")
        if 'if("-msse4.1" IN_LIST _rc_runtime_compile_options OR RC_SPU_SSE41_DONE)' not in port.splitlines():
            raise ValueError("unrecognized port runtime CPU check")
        return SSE41
    runtime_options = re.findall(r"target_compile_options\(\s*ps3recomp_runtime\s+(?:PRIVATE|PUBLIC)\s+([^()]*)\)", source)
    return SSE41 if any('-msse4.1' in opts.replace('"', '').split() for opts in runtime_options) else frozenset()


def required_features(title_id, *, root=ROOT, runtime_cmake=None):
    """Return the default startup requirements for a catalogue ID, profile ID, alias or PS3 serial.

    Unknown or ambiguous title IDs raise ValueError. An explicit runtime_cmake
    selects the SDK source. Custom CMake cache settings are outside this lookup.
    """
    root = Path(root)
    key = title_id.strip().lower()
    cat = firstrun_check.catalog.load(root / "data" / "titles" / "catalog.json")
    if re.fullmatch(r"[a-z]{4}[0-9]{5}", key):
        # Use the top-level owners: Collection children share their parent's serials.
        entries = [entry for entry in cat["games"] if key.upper() in firstrun_check.catalog._flat_ids(entry)]
        if len(entries) != 1:
            raise ValueError("unknown or ambiguous PS3 title ID")
        key = entries[0]["id"]
    profile = firstrun_check.resolve_game(root, key, cat)["profile"]["id"]
    images = _cmake_source(root / "cmake" / "rc_spu_sse41_images.cmake")
    return _runtime_requirement(root, runtime_cmake) | _spu_requirement(profile, images)


def _linux_features(cpuinfo):
    # Use whole flag tokens and intersect the per-CPU lists. An absent or empty
    # flags field is not evidence that the kernel checked any of these features.
    processors = []
    for record in re.split(r"\n[ \t]*\n", cpuinfo):
        fields = dict(line.split(":", 1) for line in record.splitlines() if ":" in line)
        fields = {key.strip(): value for key, value in fields.items()}
        if "processor" in fields:
            processors.append(set(fields.get("flags", "").split()))
    if not processors or not all(processors):
        return {}
    common = set.intersection(*processors)
    return {feature: flag in common for feature, flag in LINUX_FLAGS.items()}


def _windows_features():
    probe = ctypes.WinDLL("kernel32", use_last_error=True).IsProcessorFeaturePresent
    probe.argtypes = [wintypes.DWORD]
    probe.restype = wintypes.BOOL
    return {feature: bool(probe(number)) for feature, number in WINDOWS_PF.items()}


def host_features():
    """Return {feature: True (present), False (absent) or None (unknown)}."""
    features = dict.fromkeys(LINUX_FLAGS)
    try:
        if sys.platform == "win32":
            features.update(_windows_features())
        elif sys.platform == "linux" and re.fullmatch(r"x86_64|amd64|i[3-6]86", platform.machine().lower()):
            features.update(_linux_features(Path("/proc/cpuinfo").read_text(encoding="utf-8")))
    except (OSError, AttributeError, UnicodeError):
        # An unavailable OS probe leaves the supported features unknown.
        pass
    return features


def missing(title_id, *, root=ROOT):
    """Return (confirmed missing features, unknown required features)."""
    required = required_features(title_id, root=root)
    if not required:
        return frozenset(), frozenset()
    host = host_features()
    return (frozenset(feature for feature in required if host.get(feature) is False),
            frozenset(feature for feature in required if host.get(feature) is None))


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("title_id")
    title_id = parser.parse_args(argv).title_id
    try:
        absent, unknown = missing(title_id)
    except (OSError, ValueError, KeyError):
        print("CPU check unknown (could not determine this title's build requirements).")
        return 0
    details = []
    if absent:
        details.append("missing " + ", ".join(sorted(absent)))
    if unknown:
        details.append("unknown " + ", ".join(sorted(unknown)))
    print("CPU check " + (", ".join(details) if details else "OK"))
    return 3 if absent else 0


if __name__ == "__main__":
    sys.exit(main())
