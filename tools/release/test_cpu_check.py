#!/usr/bin/env python3
"""Test the CPU precheck without probing the test host or running a build."""

import contextlib
import io
import os
from pathlib import Path
import re
from types import SimpleNamespace
import sys
import unittest
from unittest.mock import Mock, patch

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import cpu_check as cpu  # noqa: E402


ROOT = cpu.ROOT
# Titles whose default lifted SPU image list (cmake/rc_spu_sse41_images.cmake) is not empty: since 2026-12-01
# a4o and dlhd only (A4O only until each other family is measured); the 2026-11-30 lists of the other families are opt-in candidates.
IMAGE_SSE41_TITLES = ("a4o", "dlhd")
SDK_CMAKE = """\
check_c_compiler_flag("-msse4.1" PS3RECOMP_HAS_MSSE41)
if(PS3RECOMP_HAS_MSSE41)
    target_compile_options(ps3recomp_runtime PRIVATE -msse4.1)
endif()
"""


def source(path):
    """Strip CMake or shell comments and normalize whitespace for the source assertions."""
    lines = (ROOT / path).read_text(encoding="utf-8").splitlines()
    return "\n".join(cmd for line in lines if (cmd := " ".join(line.partition("#")[0].split())))


SSE41_GUARD = 'if [[ -n "${RC_SPU_SSE41_IMAGES+x}" ]]; then'


def unguarded_sse41_list_lines(shell):
    """Lines of a comment-stripped shell script that pass RC_SPU_SSE41_IMAGES to cmake (-D or -U) outside an
    `if` block opened by SSE41_GUARD (nesting followed through if/fi lines)."""
    stack, bad = [], []
    for ln in shell.splitlines():
        if re.match(r"if\b", ln) and not re.search(r";\s*fi\b", ln):
            stack.append(ln)
        elif re.match(r"fi\b", ln) and stack:
            stack.pop()
        elif re.search(r"(-D|-U ?)RC_SPU_SSE41_IMAGES\b", ln) and SSE41_GUARD not in stack:
            bad.append(ln)
    return bad


class BuildDefaultsTest(unittest.TestCase):
    def test_runtime_floor_matches_sdk_options(self):
        # Set RC_CPU_RUNTIME_CMAKE to verify the exact SDK used by a source build.
        sdk = os.environ.get("RC_CPU_RUNTIME_CMAKE")
        if sdk or (ROOT / "ps3recomp" / "CMakeLists.txt").is_file():
            self.assertEqual(cpu.required_features("tods", runtime_cmake=sdk), {"SSE4.1"})
        else:
            original = cpu._cmake_source
            with patch.object(cpu, "_cmake_source", side_effect=lambda path: SDK_CMAKE if path.name == "sdk.cmake"
                              else original(path)):
                self.assertEqual(cpu.required_features("tods", runtime_cmake="sdk.cmake"), {"SSE4.1"})

    def test_runtime_and_images_are_independent(self):
        original = cpu._cmake_source
        sdk_without_flag = SDK_CMAKE.replace(" PRIVATE -msse4.1", " PRIVATE -Wall")
        with patch.object(cpu, "_cmake_source", side_effect=lambda path: sdk_without_flag if path.name == "sdk.cmake"
                          else original(path)):
            catalog = cpu.firstrun_check.catalog.load(ROOT / "data" / "titles" / "catalog.json")
            for profile in cpu.firstrun_check.load_profiles(ROOT):
                title = profile["id"]
                if title != "collection":  # the catalogue parent is not a player build
                    # A player title builds its resolved profile (nexus -> nexus101, acit -> acit120).
                    built = cpu.firstrun_check.resolve_game(ROOT, title, catalog)["profile"]["id"]
                    expected = {"SSE4.1"} if built in IMAGE_SSE41_TITLES else set()
                    self.assertEqual(cpu.required_features(title, runtime_cmake="sdk.cmake"), expected, title)

    def test_default_runtime_floor_applies_to_all_player_profiles(self):
        for profile in cpu.firstrun_check.load_profiles(ROOT):
            title = profile["id"]
            if title != "collection":  # the catalogue parent is not a player build
                self.assertEqual(cpu.required_features(title), {"SSE4.1"}, title)

    def test_flags_and_startup_guard(self):
        module = source("cmake/rc_spu_sse41_images.cmake")
        build = source("port/rc/CMakeLists.txt")
        guard = (ROOT / "port/rc/rc_cpu_check.c").read_text(encoding="utf-8")
        launch = source("tools/release/firstrun.py")
        shell = source("tools/build-rc.sh")

        self.assertRegex(module, r'(?m)^set\(\$\{opts\} "[^"\n]*;-msse4\.1;[^"\n]*" PARENT_SCOPE\)$')
        self.assertIn('rc_spu_sse41_default("${RC_GAME}" RC_SPU_SSE41_IMAGES_DEFAULT)', build)
        self.assertIn('set(RC_SPU_SSE41_IMAGES "${RC_SPU_SSE41_IMAGES_DEFAULT}" CACHE STRING\n', build)
        self.assertIn('rc_spu_sse41_selected("${RC_SPU_SSE41_IMAGES}" RC_SPU_SSE41_SELECTED)', build)
        self.assertIn('if(RC_SPU_SSE41_SELECTED STREQUAL "ALL" OR img IN_LIST RC_SPU_SSE41_SELECTED)\n'
                      'rc_spu_sse41_flags(_sse41_opts _sse41_defs)\n'
                      'set_source_files_properties("${src}" PROPERTIES COMPILE_OPTIONS "${_sse41_opts}"\n'
                      'COMPILE_DEFINITIONS "${_sse41_defs}")\n'
                      'list(APPEND RC_SPU_SSE41_DONE "${img}")\nendif()\nendforeach()',
                      build)
        startup_gate = ('get_target_property(_rc_runtime_compile_options ps3recomp_runtime COMPILE_OPTIONS)\n'
                        'if("-msse4.1" IN_LIST _rc_runtime_compile_options OR RC_SPU_SSE41_DONE)\n'
                        'set_source_files_properties(rc_cpu_check.c PROPERTIES COMPILE_DEFINITIONS RC_CPU_REQUIRE_SSE41)\n'
                        'endif()')
        self.assertIn(startup_gate, build)
        self.assertLess(build.index('add_subdirectory("${PS3RECOMP_DIR}"'), build.index(startup_gate))
        self.assertIn('target_link_libraries(${PROJECT_NAME} PRIVATE\nps3recomp_runtime\n)', build)
        self.assertRegex(guard, r'(?m)^#if defined\(__SSE4_1__\) \|\| defined\(RC_CPU_REQUIRE_SSE41\)[^\n]*\n'
                               r'\s*r \|= RC_CPU_SSE41;')
        configure = launch.split("def cmd_configure(c):\n", 1)[1].split("\ndef ", 1)[0]
        self.assertIn('-DRC_GAME={c.pid}', configure)
        self.assertIn('-DRC_GAME="$GAME"', shell)
        # The player kit's configure (firstrun.py) never sets the image list: the player build takes the module's
        # defaults. tools/build-rc.sh is the developer build: it may pass the list (-D or -U), but only inside its
        # `if [[ -n "${RC_SPU_SSE41_IMAGES+x}" ]]` block, i.e. when the developer set RC_SPU_SSE41_IMAGES.
        self.assertNotIn('RC_SPU_SSE41_IMAGES', configure)
        self.assertEqual(unguarded_sse41_list_lines(shell), [])
        self.assertTrue(any('-DRC_SPU_SSE41_IMAGES' in ln for ln in shell.splitlines()))
        # New ISA flags in the default player build warrant reviewing the table.
        isa = re.compile(r'-m(?:arch|cpu|sse|ssse|avx|fma|bmi|popcnt|f16c)[\w.=-]*')
        commands = "\n".join(line for line in (module + "\n" + build).splitlines()
                             if not line.startswith(('"lifted SPU images (', 'message(STATUS "Lifted SPU with ')))
        self.assertEqual(isa.findall(commands), ['-msse4.1', '-msse4.1'])
        for path in ("cmake/mingw-w64.cmake", "cmake/llvm-mingw.cmake", "data/titles/build_profiles.json"):
            self.assertEqual(isa.findall(source(path)), [], path)
        self.assertEqual(isa.findall(configure + shell), [])

    def test_unguarded_list_lines(self):
        guarded = SSE41_GUARD + '\nif [[ x ]]; then\ncmake -U RC_SPU_SSE41_IMAGES\nfi\ncmake "-DRC_SPU_SSE41_IMAGES=$X"\nfi'
        self.assertEqual(unguarded_sse41_list_lines(guarded), [])
        loose = guarded + '\ncmake -S a -B b -DRC_SPU_SSE41_IMAGES=ALL'
        self.assertEqual(unguarded_sse41_list_lines(loose), ['cmake -S a -B b -DRC_SPU_SSE41_IMAGES=ALL'])
        other = 'if [[ -n "$Y" ]]; then\ncmake -U RC_SPU_SSE41_IMAGES\nfi'
        self.assertEqual(unguarded_sse41_list_lines(other), ['cmake -U RC_SPU_SSE41_IMAGES'])

    def test_title_ids_and_aliases(self):
        for title in ("a4o", "a4o103", "BCUS98175", "dlhd", "NPUA80646", "tods", "acit", "rc1"):
            with self.subTest(title=title):
                self.assertEqual(cpu.required_features(title), {"SSE4.1"})
        with self.assertRaises(ValueError):
            cpu.required_features("invalid-title")
        with self.assertRaises(ValueError):
            cpu.required_features("collection")


class HostProbeTest(unittest.TestCase):
    def linux(self, text, machine="x86_64"):
        cpuinfo = Mock(side_effect=text) if isinstance(text, OSError) else Mock(return_value=text)
        with patch.object(cpu.sys, "platform", "linux"), patch.object(cpu.platform, "machine", return_value=machine), \
                patch.object(Path, "read_text", cpuinfo):
            return cpu.host_features()

    def test_linux_flag_tokens_and_all_processors(self):
        flags = "sse4_1 sse4_2 popcnt avx avx2 fma bmi1 bmi2 f16c"
        both = f"processor : 0\nflags\t: {flags}\n\nprocessor : 1\nflags : {flags}\n"
        self.assertEqual(self.linux(both), dict.fromkeys(cpu.LINUX_FLAGS, True))
        mixed = both.replace(f"\nflags : {flags}", "\nflags : sse4_1_extra sse4_2 avx2_extra")
        features = self.linux(mixed)
        self.assertIs(features["SSE4.1"], False)
        self.assertIs(features["SSE4.2"], True)
        self.assertIs(features["AVX2"], False)

    def test_linux_unknown(self):
        for cpuinfo in ("", "processor : 0\nflags : \n", "processor : 0\nflags : sse4_1\n\nprocessor : 1\n",
                        PermissionError("unreadable")):
            with self.subTest(cpuinfo=cpuinfo):
                self.assertEqual(self.linux(cpuinfo), dict.fromkeys(cpu.LINUX_FLAGS))
        self.assertEqual(self.linux("processor : 0\nflags : sse4_1\n", "aarch64"), dict.fromkeys(cpu.LINUX_FLAGS))

    def test_windows_pf_numbers_and_unknown(self):
        probe = Mock(side_effect=lambda pf: pf in (37, 39))
        kernel32 = SimpleNamespace(IsProcessorFeaturePresent=probe)
        with patch.object(cpu.sys, "platform", "win32"), patch.object(cpu.ctypes, "WinDLL", create=True,
                                                                       return_value=kernel32) as dll:
            features = cpu.host_features()
        dll.assert_called_once_with("kernel32", use_last_error=True)
        self.assertEqual([call.args for call in probe.call_args_list], [(37,), (38,), (39,), (40,)])
        self.assertEqual(features, {"SSE4.1": True, "SSE4.2": False, "AVX": True, "AVX2": False,
                                    "POPCNT": None, "FMA": None, "BMI1": None, "BMI2": None, "F16C": None})
        with patch.object(cpu.sys, "platform", "win32"), patch.object(cpu.ctypes, "WinDLL", create=True,
                                                                       side_effect=OSError):
            self.assertEqual(cpu.host_features(), dict.fromkeys(cpu.LINUX_FLAGS))

    def test_missing_unknown_and_no_requirement(self):
        with patch.object(cpu.sys, "platform", "unknown-os"):
            self.assertEqual(cpu.missing("tods"), (set(), {"SSE4.1"}))
        with patch.object(cpu, "host_features", return_value={"SSE4.1": False}):
            self.assertEqual(cpu.missing("tods"), ({"SSE4.1"}, set()))
        with patch.object(cpu, "required_features", return_value=frozenset()), patch.object(cpu, "host_features") as probe:
            self.assertEqual(cpu.missing("tods"), (set(), set()))
            probe.assert_not_called()
        with patch.object(cpu, "required_features", return_value={"SSE4.1", "AVX2", "FMA"}), \
                patch.object(cpu, "host_features", return_value={"SSE4.1": True, "AVX2": False, "FMA": None}):
            self.assertEqual(cpu.missing("a4o"), ({"AVX2"}, {"FMA"}))

    def test_cli_output_and_exit_codes(self):
        for present, status, message in ((True, 0, "OK"), (False, 3, "missing SSE4.1"), (None, 0, "unknown SSE4.1")):
            with self.subTest(present=present), patch.object(cpu, "host_features", return_value={"SSE4.1": present}), \
                    contextlib.redirect_stdout(io.StringIO()) as out:
                self.assertEqual(cpu.main(["a4o"]), status)
                self.assertEqual(out.getvalue(), f"CPU check {message}\n")
        with contextlib.redirect_stdout(io.StringIO()) as out:
            self.assertEqual(cpu.main(["invalid-title"]), 0)
            self.assertEqual(len(out.getvalue().splitlines()), 1)
            self.assertIn("unknown", out.getvalue())


if __name__ == "__main__":
    unittest.main(verbosity=2)
