# Third-party components and credits

| Component | Use | Licence |
|---|---|---|
| [ps3recomp](https://github.com/sp00nznet/ps3recomp) | PPU/SPU recompiler and PS3 runtime (submodule `third_party/ps3recomp`, pinned at v0.19.0, commit ae92407b; our changes are the patches in `port/patches/`) | MIT |
| [RPCS3](https://github.com/RPCS3/rpcs3) | reference for PS3 behaviour and data layouts, read only; no RPCS3 code is included | (GPL-2.0, not used as code) |
| [AMD FidelityFX Super Resolution 1](https://github.com/GPUOpen-Effects/FidelityFX-FSR) | the optional FSR 1 upscaler, off by default (`upscale = fsr1` in display.ini, or `RSX_UPSCALE=fsr1`): `ffx_a.h` and `ffx_fsr1.h` unmodified at commit a21ffb8, added to the renderer by patch 2145 (from the Killzone 3 series) under `libs/video/fsr1/` with their licence text; Copyright (c) 2021 Advanced Micro Devices, Inc. | MIT |
| [Russo One](https://github.com/google/fonts/tree/main/ofl/russoone) (Jovanny Lemonad) | the wordmark in `assets/` (banner, social preview); the font itself is not included | SIL OFL 1.1 |
| [Rajdhani](https://github.com/google/fonts/tree/main/ofl/rajdhani) (Indian Type Foundry) | small text in `assets/`; the font itself is not included | SIL OFL 1.1 |
| [Dear ImGui](https://github.com/ocornut/imgui) (Omar Cornut) | the launcher's interface (submodule `third_party/imgui`, v1.93.0) | MIT |
| [SDL3](https://libsdl.org/) (Sam Lantinga and SDL contributors) | window, input, gamepads and PNG reading/writing in the launcher and the games | zlib |
| [Python](https://www.python.org/) (Python Software Foundation) | the official Windows embeddable package 3.13.16, unmodified, in the launcher download's `python\` folder: it runs the launcher's setup engine (`tools/release/catalog.py`); its `LICENSE.txt` (also covering the libraries CPython bundles) is in the download's `licenses\` | PSF-2.0 |
| [llvm-mingw](https://github.com/mstorsjo/llvm-mingw) (Martin Storsjö; LLVM, MinGW-w64 and winpthreads) | builds the launcher in the release workflow, and builds the games on the player's PC: release 20261006 (Windows x86_64, UCRT), unmodified apart from removed files a build does not use, in the full build download's (and the build kit's) `toolchain/llvm-mingw/`; its licence texts (llvm-mingw, LLVM, MinGW-w64, winpthreads and the LGPL 2.1 text MinGW-w64 refers to) are in `licenses/llvm-mingw/` | Apache-2.0 WITH LLVM-exception (LLVM), ISC (llvm-mingw), ZPL-2.1 with public domain, BSD and LGPL parts (MinGW-w64), MIT and BSD (winpthreads) |
| [CMake](https://cmake.org/) (Kitware) | the same: 4.4.4 for Windows x86_64, unmodified apart from removed HTML documentation, man pages and the help collection, in `toolchain/cmake/`; `licenses/cmake/LICENSE.rst` | BSD-3-Clause (bundled libraries under their own terms, listed in its `doc/cmake/`) |
| [Ninja](https://ninja-build.org/) | the same: 1.13.2 for Windows, unmodified, in `toolchain/ninja/`; `licenses/ninja/COPYING.txt` | Apache-2.0 |
| [ps3recomp](https://github.com/sp00nznet/ps3recomp) (source) | the recompiler and runtime the games are built with on the player's PC: the pinned commit with this port's patches applied, in the full build download's (and the build kit's) and the Linux download's `ps3recomp/`; `licenses/ps3recomp-LICENSE.txt` | MIT |
| [Adwaita Sans and Adwaita Mono](https://gitlab.gnome.org/GNOME/adwaita-fonts) (The Inter Project Authors, Renzhi Li, Jamie Gravendeel, Florian Müllner) | the launcher's text and headings (Sans) and its paths and versions (Mono), from the GNOME release adwaita-fonts 51.0: Adwaita Mono Regular unmodified; Adwaita Sans Regular, SemiBold and Bold are static instances cut from its variable font by `tools/release/font_instances.py` (a Modified Version under the OFL; no Reserved Font Name); the TTF files ship in `launcher/fonts/` with `OFL-adwaita.txt` | SIL OFL 1.1 |
| [Russo One](https://github.com/google/fonts/tree/main/ofl/russoone) (Jovanny Lemonad) | the launcher's wordmark on its About section; the TTF file ships in `launcher/fonts/` with its licence text | SIL OFL 1.1 |
| [Adwaita Sans and Adwaita Mono](https://gitlab.gnome.org/GNOME/adwaita-fonts) (The Inter Project Authors, Renzhi Li, Jamie Gravendeel, Florian Müllner) | the project page's text and headings (Sans Regular, SemiBold and Bold) and code (Mono Regular): WOFF2 files made from the launcher's Adwaita fonts above by `tools/release/site_fonts.py`, subset to Latin (Modified Versions under the OFL; no Reserved Font Name); they ship in `site/fonts/` with `OFL-adwaita.txt` | SIL OFL 1.1 |
| [Inno Setup](https://jrsoftware.org/isinfo.php) (Jordan Russell and Martijn Laan) | builds the installer (`installer/rc.iss`) in the release workflow: version 6.7.3, the official installer pinned by SHA-256 in `tools/release/toolchain.json`; a build tool, never in a download or the repository. The setup exe carries Inno Setup's setup and uninstaller program, which its licence allows to be distributed with the installers built with it | Inno Setup License |
| [GE-Proton](https://github.com/GloriousEggroll/proton-ge-custom) (GloriousEggroll and contributors; built on Valve's Proton, Wine, DXVK, vkd3d-proton and others) | the Linux launcher runs the Windows games through it: release GE-Proton11-7, pinned by SHA-256 in `tools/release/toolchain.json` and downloaded from its own GitHub release to the player's PC only after the player confirms (or a Proton the player already has is used instead); never in a download of ours or the repository, never modified | Proton: BSD-3-Clause; Wine and vkd3d-proton: LGPL-2.1+; DXVK: zlib; other parts under their own licences (its `LICENSE` and each component's) |
| [umu-launcher](https://github.com/Open-Wine-Components/umu-launcher) (Open Wine Components) | when the player has installed it, the Linux launcher starts the games through its `umu-run` program (Steam's runtime container outside Steam); a separate program run as a process, never linked, bundled or modified | GPL-3.0 |
| llvm-mingw, CMake and Ninja for Linux, and SDL3's MinGW package (projects above) | the Linux launcher's build tools: llvm-mingw 20261006 (Linux x86_64), CMake 4.4.4 (Linux x86_64), Ninja 1.13.2 (Linux) and SDL3 3.4.16, each pinned by SHA-256 in `tools/release/toolchain.json` and downloaded from its project's release to the player's PC only after the player confirms; never in a download of ours | as listed above for each |
| [SDL3](https://libsdl.org/) 3.4.16 (source; Sam Lantinga and SDL contributors) | built into the Linux launcher download's program (`qwarks-awakening`) by the release workflow: the source release, pinned by SHA-256 in `tools/release/toolchain.json`, built as a static library without its audio, camera, GPU, haptics, sensor and power parts (configured with the pinned CMake and Ninja for Linux); its licence text is `licenses/SDL3-LICENSE.txt` in that download | zlib |
| [HIDAPI](https://github.com/libusb/hidapi) (Alan Ott, Signal 11 Software) and [yuv2rgb](https://github.com/descampsa/yuv2rgb) (Adrien Descamps), as included in SDL3's source | gamepad access and colour conversion inside SDL3: in the Windows downloads' and the installer's `SDL3.dll` (and the `SDL3.dll` the launcher puts beside each built game) and linked into the Linux launcher; their texts are `licenses/SDL3-hidapi-LICENSE.txt` (HIDAPI is offered under three licences; used under its BSD-style one) and `licenses/SDL3-yuv2rgb-LICENSE.txt` in every launcher download, taken from SDL's source release of the same version | BSD-style (HIDAPI), BSD-3-Clause (yuv2rgb) |
| [AppImage type 2 runtime](https://github.com/AppImage/type2-runtime) (AppImage project) with the libraries it links in statically: musl, [libfuse](https://github.com/libfuse/libfuse), [squashfuse](https://github.com/vasi/squashfuse), [zstd](https://github.com/facebook/zstd), [zlib](https://zlib.net/) and [mimalloc](https://github.com/microsoft/mimalloc) | the first part of the Linux AppImage (`qwarks-awakening-launcher-<version>-x86_64.AppImage`), which mounts or unpacks the rest: [release 20251108](https://github.com/AppImage/type2-runtime/tree/20251108), pinned by SHA-256 in `tools/release/toolchain.json`, unmodified. It links libfuse 3.15.0 ([source](https://github.com/libfuse/libfuse/releases/tag/fuse-3.15.0), with the one patch the runtime's build applies, `patches/libfuse/mount.c.diff` at that tag) under the LGPL 2.1 as a static library; to use a different runtime or libfuse build, re-pack the AppImage with `appimagetool --runtime-file` or `tools/release/pack_appimage.py --runtime` (both take any runtime file). Licence texts in the AppImage's `licenses/`: the runtime's `appimage-runtime-LICENSE.txt`, `lgpl-2.1.txt`, `musl-COPYRIGHT.txt`, `squashfuse-LICENSE.txt`, `zstd-LICENSE.txt`, `zlib-LICENSE.txt`, `mimalloc-LICENSE.txt` | runtime: MIT; libfuse (library): LGPL 2.1 (its source files say "GNU LGPLv2"; its licence file is the 2.1 text); musl: MIT; squashfuse: BSD-2-Clause; zstd: BSD-3-Clause (offered under BSD-3-Clause OR GPL-2.0-only; used under BSD-3-Clause); zlib: Zlib; mimalloc: MIT |
| [appimagetool](https://github.com/AppImage/appimagetool) (AppImage project) | makes the Linux AppImage in the release workflow: release 1.9.1, pinned by SHA-256 in `tools/release/toolchain.json`; a build tool only, never in a download of ours | MIT |
| GCC's C++ and runtime libraries (libstdc++, libgcc; GNU Project) | linked into the Linux launcher's program by the release workflow's GCC (Ubuntu 22.04) | GPL-3.0 with the GCC Runtime Library Exception (no conditions on the program) |
| [IGDB](https://www.igdb.com/) | cover art, only when the player turns "Fetch cover art from the internet" on (not active yet) | their terms |

## Upstream contributors and sister ports

Our ps3recomp patches (`port/patches/`) carry work from other ps3recomp pull requests and forks (MIT) and from the
author's sister ports. Each patch header names its source.

- **Project Helghast** ([undecuple/project-helghast](https://github.com/undecuple/project-helghast), the author's
  Killzone 3 port, MIT): patches `0xxx`-`5xxx`, `9633` and `9933`, carried from that port's patch series, unchanged
  or rebased (2147, 2149 and 2158: render-performance counters and the optional fast GCM method decode); the shader
  translator identity (`port/rc/rsx_translator_id.cmake`, the same hash rule as that port's CMake file) and the
  order-independent PSO template merge (the same canonical-record rule as that port's template tool); and the file logger (`kz3_log.c`, `kz3_log.h`, `kz3_log_redact.h`: levels and tags, crash reports, redaction
  of the user's name), copied into `port/common/log/` with the Ratchet & Clank file names and header block added;
  and its keybinds file and mouse settings, which R&C patch 6011 and `port/rc/rc_settings.*` extend to one settings
  folder and one key table per game; and its first-run build pipeline (`tools/release/firstrun.py`,
  `firstrun_check.py`, their tests, `cmake/llvm-mingw.cmake`), adapted to this port's per-game build profiles
  (header blocks name the source); and its project-page work: the menu script (`tools/release/site.js`), the two-page checker
  (`tools/release/check_site.py`, `test_site.py`) and the divider drawer's renderer and PNG writer
  (`tools/release/draw_dividers.py`, `test_draw_dividers.py`), adapted here to an inline script, the self-hosted fonts and
  this port's own look and drawings (header blocks name the source). Most of the entries below reach this port through that series.
  The native Linux build (`nix develop .#linux` shell, and the Linux/Vulkan patches, build and run scripts carried
  from that port's Linux branch as they land) follows that port's Linux work.
- **Project Pyrrhus** ([undecuple/project-pyrrhus](https://github.com/undecuple/project-pyrrhus), the author's
  Killzone 2 port, MIT), through the Killzone 3 series: patches 1059 (design of the per-waiter `sys_lwcond` FIFO),
  1139 (console `sys_fs_open` flag values), 1143 (kernel wake events under Wine), 2088 and 2089 (`WPOS` and the clear
  scissor on antialiased targets), 2124 (fragment-program source precision modifiers), 2129 (idle wake at a FIFO
  park), 2141 (pipeline keys tied to the shader translator), 1148 (a condition variable on per-thread events, so
  timed waits stay out of ntdll's futex queue under Wine), 1150 (SPURS task ids passed as arguments), 2142 (a texture
  level too large for the upload ring submits the list first instead of being skipped), 2143 (fragment-program DDX/DDY
  derivatives decompiled instead of dropped), 2144 (a draw that samples its own render target reads it when other
  surfaces share the address), 2152 (the present paths skip a back buffer GetBuffer could not return) and 2154 (the
  draw state memo is invalidated after the helper blits); and, directly, the in-play rule of its patch 6046 (the pointer held in the window while a
  look update took mouse counts in the last 300 ms, free otherwise), used by the R&C cursor rule in `port/rc/main.cpp`.
- **Project Helghast**, the installer: `installer/rc.iss` is adapted from its `installer/kz3.iss` (the per-user
  install, the install-folder rules, the shortcuts and the uninstaller that asks before it removes the player's data),
  and the release workflow's Inno Setup steps from its `release.yml` (MIT; the header blocks name the source).
- **J-Stars Victory VS+ port** (MIT): its patch 0004, carried as patch 1145: the HLE fast path stores the caller's
  TOC in the ABI slot as the full path does.
- **Toro Lets Party port** (same author): [PR #387](https://github.com/sp00nznet/ps3recomp/pull/387), the PPU
  lifter's far jump-table bounds compare, carried until it was merged into ps3recomp (v0.16.0).
- **tekulvw:** [PR #304](https://github.com/sp00nznet/ps3recomp/pull/304),
  [#289](https://github.com/sp00nznet/ps3recomp/pull/289), [#434](https://github.com/sp00nznet/ps3recomp/pull/434),
  [#445](https://github.com/sp00nznet/ps3recomp/pull/445), [#449](https://github.com/sp00nznet/ps3recomp/pull/449),
  [#420](https://github.com/sp00nznet/ps3recomp/pull/420), [#481](https://github.com/sp00nznet/ps3recomp/pull/481)
  and [#484](https://github.com/sp00nznet/ps3recomp/pull/484) (patches 2055, 1061, 1120, 1118, 1119, 1123, 1124,
  1125): framebuffer output sRGB for half exports; the interrupt-enable bit in the SPU machine status (opt-in here);
  POSIX `_setjmp`/`_longjmp` for SPU jumps; one gate for the SPU local-store diagnostics; a bounded EA-to-IO lookup
  behind the SPU put hook; one owner order for every lifted-code lookup; the SPU dispatch cache; and a PUT that
  touches a reserved line copying only the reserved lines under the lock.
- **NoahBPeterson:** [PR #287](https://github.com/sp00nznet/ps3recomp/pull/287),
  [PR #213](https://github.com/sp00nznet/ps3recomp/pull/213) and his fork's commits e68e567, b709a08 and e3ab49d
  (patches 1071, 1134, 1074, 1055, 1056): exact per-element code for SPU extended-range single precision and its
  integer `fi` (#287), the per-SPU SPURS kernel with ready-count admission (#213, `libs/spurs/spurs_kernel.c`), and
  the ideas behind the hashed HLE NID lookup, the striped lock-line lock and the seqlock GETLLAR (fork commits).
- **erikomis:** [PR #333](https://github.com/sp00nznet/ps3recomp/pull/333),
  [#334](https://github.com/sp00nznet/ps3recomp/pull/334), [#338](https://github.com/sp00nznet/ps3recomp/pull/338),
  [#372](https://github.com/sp00nznet/ps3recomp/pull/372), [#489](https://github.com/sp00nznet/ps3recomp/pull/489)
  and [#474](https://github.com/sp00nznet/ps3recomp/pull/474), merged into ps3recomp: `PS3_LANG` system-language
  selection, the row-at-a-time unscaled NV3089 blit, `PS3_GAMEDATA_ROOT`, pad rumble that lasts until it changes, a
  guest stack of its own for each host thread's callbacks, and `MUTEX_WATCH`. Patch 9933 builds on #333, patches
  2080, 2083 and 2140 use #334's row-copy idea, patch 5004 adapts `PS3_GAMEDATA_ROOT` to its trophy store, patch 4010
  holds and renews a rumble request as #372 does, patch 1126 carries #489, and patch 1122 takes #474's idea of naming
  the owner of a lock a thread is stuck on.
- **Kurtisone:** [PR #340](https://github.com/sp00nznet/ps3recomp/pull/340) and
  [#243](https://github.com/sp00nznet/ps3recomp/pull/243), merged into ps3recomp: the atomic update of a task's
  signalled bit against SPU commits, which patch 1067 relies on, and reading a diagnostic switch once instead of on
  every call, which patch 1127 applies to the other hot paths.
- **rigaz29:** [PR #633](https://github.com/sp00nznet/ps3recomp/pull/633) (patch 9633, part of it): the wall clock
  on Windows in seconds since 1970.
- **n0madic:** [PR #485](https://github.com/sp00nznet/ps3recomp/pull/485) (patch 2100): vertex-program branches on
  the transform branch bits, and block starts past instruction 512.
- **JonathanDC64:** fork PRs [#38](https://github.com/JonathanDC64/ps3recomp/pull/38) and
  [#47](https://github.com/JonathanDC64/ps3recomp/pull/47) (from the Demon's Souls port), adapted in patches 1111 and
  2085: PPU stores that stay coherent with SPU lock-line reservations, and colour-mask writes with reserved bits.
- **soyjxck:** [soyjxck/ps3recomp](https://github.com/soyjxck/ps3recomp) (from the Drakengard 3 port): patch 1091's
  inline guest loads follow its per-page access byte (`ppu_vm_page.h`); commit 6b371aee reported the fragment
  decoder's saturate-before-abs order that patch 2124 follows (fix written by the Killzone 3 port, no code copied).
- **robbe1912:** [robbe1912/ps3recomp](https://github.com/robbe1912/ps3recomp) commit 0d03c8b5 (patch 2057, from the
  MotorStorm: Monument Valley port): the fragment decoder's third-source absolute modifier.
- **feanor-noldorin:** item E1 of [issue #457](https://github.com/sp00nznet/ps3recomp/issues/457), the report that
  inline-array vertices ignore the frequency divider, which patch 7009 (this port's own) fixes.
- **Re-TeRo17:** [Re-TeRo17/ratchet-tod-recomp](https://github.com/Re-TeRo17/ratchet-tod-recomp) and its runtime
  fork [Re-TeRo17/ps3recomp](https://github.com/Re-TeRo17/ps3recomp) (a separate Tools of Destruction port, MIT): the
  ideas behind patches 7108 (fragment-program WPOS.w as 1/w), 7109 (save list sorted by the game's sort settings),
  7110 (system cache mount relays or clears), 7111 (a second PPU waiter on a SPURS event flag is refused) and 7112
  (normalizing a zero vector gives zero). Each is our own rewrite; no code was copied.
- **Tzeentchnet:** [PR #27](https://github.com/undecuple/qwarks-awakening/pull/27) to this repository, merged
  through PR #41 with the author's commits kept: the native Windows source build (`tools/build-windows.ps1`, the
  patch applier `tools/ps3recomp_patched.py` and its host test), the check that recognises disc images that are
  already decrypted, and the native Windows smoke test in the README's status table.
  [PR #28](https://github.com/undecuple/qwarks-awakening/pull/28): the larger host stack for the SPURS threads that
  run recompiled SPU code (patch 6510, submitted as 1157), the host test of patch 2147's ring-wrap counts
  (`port/rc/tests/run_gcm_r137_test.sh`) and the Windows build of the constant-upload benchmark.

Ratchet & Clank and the names of its games and characters are trademarks of Sony Interactive Entertainment. This
project is not affiliated with or endorsed by Sony Interactive Entertainment, Insomniac Games or the studios that
remastered the PS2 games. The names are used only to say which games the port runs; no logos or other marks are used.

The MIT licence in LICENSE covers this port's own source code, tools and documentation only. It grants no rights to
Ratchet & Clank or any other software, data or trademark of Sony Interactive Entertainment or Insomniac Games.

**No game content is distributed.** This repository contains no part of the games: no disc files, no decrypted or
translated game code, no assets and no keys. Players supply their own copy of each game.

## Rights holders

- **No circumvention tools.** This repository ships no decryption or copy-protection circumvention tools, no keys
  and no instructions for decrypting game files. The port only reads a decrypted executable that players make
  themselves from their own copy of the game.
- **Screenshots.** The images `assets/screen-*.jpg` are screenshots of this port running the games. The game imagery
  in them belongs to Sony Interactive Entertainment and Insomniac Games and is shown only to illustrate the port.
- **Contact.** If you hold rights in material you believe is in this repository, report it privately through this
  repository's *Security* tab (*Report a vulnerability*). Anything identified as infringing is removed while it is
  checked.
- **Formal notices** under the DMCA go to GitHub as described in
  [GitHub's DMCA Takedown Policy](https://docs.github.com/en/site-policy/content-removal-policies/dmca-takedown-policy).

## Reuse and attribution (including AI and automated use)

- **Licence:** the port's own code, tools and documentation are MIT ([LICENSE](LICENSE)), for automated use exactly
  as for any other: copies or substantial portions, including code an AI model reproduces from this repository, must
  include the copyright notice "Copyright (c) 2026 undecuple" and the MIT permission notice.
- **Attribution we ask for:** "Qwark's Awakening by undecuple", with a link to
  <https://github.com/undecuple/qwarks-awakening>.
- **Not covered by any licence here:** the games themselves. Recovered names, numbers and formats are documented for
  interoperability only.
- **Accuracy:** findings are dated and marked as verified or assumed; do not restate an `ASSUMPTION:` as fact.
