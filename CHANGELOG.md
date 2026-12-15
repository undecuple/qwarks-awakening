# Changelog

All notable user-facing changes, newest first, in the style of [Keep a Changelog](https://keepachangelog.com/). The
project is early work, not playable yet: see [RELEASE-CRITERIA.md](docs/RELEASE-CRITERIA.md).

## [0.4.3] - 2026-12-17 (pre-release)

Summary: the launcher accepts a disc folder under any name and says why it skips a disc image, a game that cannot load its program now says why, and the games carry 39 new patches (SPU and Vulkan draw work).

This is a pre-release. Every game was tested with scripted runs only (a script presses the pad's buttons at set times); the one exception is *Tools of Destruction*'s first level, which was also played by hand. Testing was done only under Proton on Linux, with three NVIDIA GPUs. Native Windows is known from one contributor's report only. No AMD or Intel GPU was run by us. The binaries are unsigned: check every download against `SHA256SUMS`. The games use a new Vulkan pipeline cache on disk, so the first start after the update builds it again. The port needs the decrypted program made from your own copy of the game; the project ships no decryption tools or instructions. Launcher check, from a build kit made for this release: a build kit made for this release found all ten games' files and built each of them from a fresh install, and each game, started from the launcher in a scripted run, reached its first level (*Ratchet & Clank* after the trophy fix in this release); a real decrypted game disc image was not tested. *Ratchet: Deadlocked HD*: the launcher builds and starts it; the game shows a content error message at start, because this release cannot pass its start-up licence check, then reaches its first level in a scripted run; later effects are untested. Patch numbers name this repository's own fixes on top of ps3recomp, the files in [`port/patches/`](port/patches/). All known issues: [docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md).

### [Launcher]
- A folder holding the contents of a disc's `PS3_GAME` folder (`PARAM.SFO`, `USRDIR`, ...) is accepted as the game files
  under any folder name, not only when it is called `PS3_GAME`. Before, such a folder named for example after the game
  was taken for an update ("The disc you chose is an update, not a game") or not found at all
  ([#58](https://github.com/undecuple/qwarks-awakening/issues/58)). Updates are recognised as before.
- A scan no longer leaves out an ISO it cannot read without a word: the Library page lists each skipped image with the
  reason (cannot be opened, not a readable disc image, no `PS3_GAME/PARAM.SFO`, still encrypted). Choosing such an
  image by hand also says why.
- *Ratchet: Deadlocked HD*: its Library card now says "Shows a content error message at start: the release cannot pass its start-up licence check. A scripted run reached the first level after it; later effects are untested."
- The texts for the Collection's games name each game's own program, `RC1.ppu.elf`, `RC2.ppu.elf` and `RC3.ppu.elf`,
  instead of `EBOOT.elf` (the Add drawer, the game details, the Files page and the program checks).

### [All games]
- When a game cannot load its program it now says why: the file cannot be opened (with its path), it is still
  encrypted, or it is not a PS3 game program. Before, every cause showed "could not load the game program (the build
  may be incomplete: see the log)" ([#59](https://github.com/undecuple/qwarks-awakening/issues/59)).
- Started without the launcher, a game finds its files next to a program in `<folder>/USRDIR/` as well as in
  `<folder>/PS3_GAME/USRDIR/`; from anywhere else it uses the program's own folder and writes a warning to its log.
  Checked with host tests only; not yet confirmed in a game run.
- A game started from a folder holding the contents of `PS3_GAME` under another name now finds its trophy list (`TROPDIR`) there. Before, it did not, and *Ratchet & Clank* stayed on a black screen after the start (patch 8095). Checked with host tests and a scripted run of *Ratchet & Clank* from such a folder, which reached its first level.
- 39 new patches since 0.4.2 (SPU and Vulkan draw work). An SPU recompiler fix: code that runs past the end of a recompiled range now continues in the interpreter instead of repeating itself. Corrected code ranges in the SPU tables of several games.
- The build kit ships the SPU recompile step's hook tool; without it the kit's SPU step would stop.
- The games use a new on-disk Vulkan pipeline cache, so the first start after the update builds it again.

### [A4O] *All 4 One*: scripted progress
- *All 4 One*, Luminopolis: a stall is fixed. Four scripted runs on the fixed build ran without a stall; three of four stalled on the build before.

### [R&C 2] *Going Commando*
- *Going Commando*: span reuse is on by default (same output, checked).

### Test setup
- The 0.4.3 runs used the Windows programs under Proton on Linux, with three NVIDIA GPUs. No AMD or Intel GPU was used.

## [0.4.2] - 2026-12-02 (early-work release)

Summary: *All 4 One* runs faster and draws its fourth location without ghost frames, scripted runs from saves reach its first eight locations, and the games move to ps3recomp 0.19.0; the launcher handles the Collection's discs and follows your desktop's scale.

The launcher is a full GitHub release marked Latest. It keeps the art of 0.4.1. The games' code is new since 0.4.1 and is now built on ps3recomp 0.19.0. No game
was played through by hand. Patch numbers name this repository's own fixes on top of ps3recomp, the files in
[`port/patches/`](port/patches/). Known issue new in this release: in *All 4 One*'s location 1 (Aldaros Plains) a dark
smear shows near the hero and the glass in the light shaft is dark violet; the PS3 and the RPCS3 emulator do not show
them. All known issues: [docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md).

### [All games]
- Start a built game directly by adding `--play ID` to RecompLauncher's launch options. The launcher reports the first game process's exit code and shows a general game error when that code cannot be used.
- Build stops before recompiling if the processor lacks SSE4.1 and shows which game needs it.
- Redact recognised home folders and account names in `firstrun.log`.
- Document the SSE4.1 requirement of every game, game exit codes, the Linux headless GLX startup issue, and which logs redact paths.
- The release's Windows downloads have new names: the full download (launcher and build kit) is now
  `Qwarks-Awakening-<version>-Windows-x64.zip` (was `...-build-windows-x64.zip`) and the launcher-only zip is
  `Qwarks-Awakening-<version>-launcher-only.zip` (was `...-launcher-windows-x64.zip`), so that RecompLauncher installs
  the full download. The setup `.exe` and the Linux downloads keep their names.
- The SPURS threads that run recompiled SPU code (kernel, policy-module worker and job-chain threads) reserve the same
  host stack as ordinary SPU threads, 16 MiB instead of 1 MiB (patch 6510, contributed by Tzeentchnet in
  [PR #28](https://github.com/undecuple/qwarks-awakening/pull/28)). The contributor reports that this stops a stack
  overflow in *Tools of Destruction*'s Metropolis physics jobs on native Windows. Checked here with a host test only;
  not yet confirmed in a game run.
- The games are built on ps3recomp 0.19.0 (0.4.1 used 0.18.0), with this repository's patches carried over. Scripted
  new-game runs passed their checks for nine games (all but *Deadlocked HD*) on a laptop with a GeForce GTX 1050
  Mobile (2026-11-27). Eight reached their first level. *Into the Nexus* reached its lobby in that series and
  reached its first level on an earlier build (2026-11-20).
- Two graphics fixes found by comparing the port's graphics commands with the PS3's: the second blend colour, used with
  half-float render targets, was read from the wrong command (patch 2006), and a clear now clears every colour target
  bound at the time, not only the first (patch 2177). Neither changed the picture in the *All 4 One* runs that
  included them (2026-11-25 and 2026-11-26).
- When a game unlocks two trophies at the same moment, both are saved. The two unlocks wrote the same file at once, so
  one could be lost and the platinum check could miscount; the trophy calls now take turns (patch 7130). Checked with a
  host test (eight threads at once; it fails without the fix); not yet checked across two game runs.

### [A4O] *All 4 One*: scripted progress
- Faster: the game's own jobs on the SPU co-processors (its 27 job programs and their kernel) are built with SSE4.1,
  with the multiply-add results bit for bit those of the plain build (patch 7127; checked with a host test over every
  SPU helper and its edge cases). In three pairs of scripted runs from the same Luminopolis save with the same input
  (720 seconds each, 2026-11-25), the average frame rate went from 17.3 to 22.5 frames per second (+30 %), higher in
  every pair; frames with 6,000 draws or more went from 8.8 to 10.4 frames per second. The third SSE4.1 run shared
  the machine with a build.
- Location 4, Octonok Cay (seaside), no longer shows several frames drawn over each other. A texture that starts where a
  large shadow surface starts was taken from that surface although their rows have different lengths; a surface now
  serves a texture only when the row lengths match (patch 7129). In a scripted run from a save (2026-11-26) every
  screenshot was clean and matched the RPCS3 emulator's picture of the same point.
- Scripted runs that load saves reached each of the campaign's locations 1 to 8 (crumbler, rootworm, nest, seaside,
  terawatt, phonica_moon, polar_sea, creature_collector) by 2026-11-30 and recorded movement in locations 1–7.
  In one of the runs the pause menu and its Options page opened and closed (2026-11-30).
- Known issue: in location 1, Aldaros Plains (crumbler), a dark smear shows near the hero and the glass in the light
  shaft is dark violet; the PS3 and the RPCS3 emulator do not show them (scripted runs, 2026-11-25 to 2026-12-01).

### [Launcher]
- *Ratchet & Clank Collection*: a disc folder or ISO chosen on the Collection's card (Add game or the Files page) is
  now used by each of its three games; before, the games ignored it and Build stopped with "No game inside this entry
  can be built yet" ([#52](https://github.com/undecuple/qwarks-awakening/issues/52)). A game's decrypted program chosen
  there goes to the game it belongs to (matched by its hash), so the three programs can be chosen one after another;
  the Collection's menu program, or a file that is none of its games, is named as such.
- Build in the Add game panel follows the launcher's check of the game files, so it is never offered when the build
  would be refused; the Collection says what each game is still missing (for example "Ratchet & Clank 2: decrypted
  program not found").
- The launcher's text and controls follow your desktop's display scale instead of the window's height, so a maximised
  window on a large screen no longer draws everything oversized: it shows more game cards per row instead. Settings >
  Appearance > Interface size (Small, Normal, Large) makes them smaller or larger; on Windows the launcher is
  per-monitor DPI aware and follows the scale of the monitor it is on.
- `recomplauncher.json` lists each game as its own entry, with the game files and saves of that game, so RecompLauncher
  asks for each game's own copy. Checked against RecompLauncher's published format with a test; not yet tried in
  RecompLauncher by hand.

### Test setup
- The 0.4.2 development runs (2026-11-25 to 2026-12-01) used the Windows programs under Proton on Linux, built from
  development versions of this release's source with the patches each line names: on the main test PC and, where a
  line says so, on a laptop with a GeForce GTX 1050 Mobile. A contributor reported a native Windows source build
  and *Tools of Destruction* boot (see the [README status table](README.md#status)).

## [0.4.1] - 2026-11-25 (pre-release)

Summary: The builds that stopped with a missing file in 0.4.0 have their files again, and the games' code moves on: *All 4 One* runs on in its first level past the point where it froze and draws its busiest scenes faster, *Into the Nexus* reaches its first level and Ratchet stands in it, *Full Frontal Assault* reaches its first level and keeps drawing there, and two levels of *Tools of Destruction* that stopped drawing now run on.

A fix release on top of 0.4.0. The 0.4.0 downloads lacked files that the builds of *A Crack in Time*, *All 4 One*,
*Full Frontal Assault*, *Into the Nexus* and *Deadlocked HD* need, so their Build stopped with a file-not-found error.
This release carries them, and its game code is new since 0.3.1 (0.4.0 shipped 0.3.1's game code). Each game's line
gives its playability state in this release (the states are defined in [RELEASE-CRITERIA.md](docs/RELEASE-CRITERIA.md));
no game was played through by hand. Known issues of this release: [docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md).
Patch numbers name this repository's own fixes on top of ps3recomp, the files in [`port/patches/`](port/patches/).

### [All games]
- The build files are complete again (issues [#45](https://github.com/undecuple/qwarks-awakening/issues/45) and
  [#23](https://github.com/undecuple/qwarks-awakening/issues/23)): 0.4.0's downloads lacked the SPU tables
  `tools/spu/<game>_raw_spu.json` of *A Crack in Time* 1.20, *All 4 One*, *Full Frontal Assault* and *Into the Nexus*
  and every table *Deadlocked HD* reads, so Build stopped at the step that recompiles the game's SPU code. The list of
  build files is now taken from each released game's own build description instead of a hand-kept list, and the
  release is refused when one of them is missing. Checked with a test that compares the downloads' build files with
  what each game's build reads (against 0.4.0's file list it names exactly the missing files). A build from the new
  downloads on a player's machine has not been confirmed yet.
- In an install folder whose name holds an apostrophe, such as the installer's default folder *Qwark's Awakening*,
  Build stopped at the link step with "no such file or directory" for pairs of object files (issue
  [#44](https://github.com/undecuple/qwarks-awakening/issues/44)). The link step's file list was read with the wrong
  quoting rules, so the apostrophe was taken as the start of a quoted name. It is now read with the Windows rules it
  is written with. Checked with a host test and confirmed on a Windows 11 PC: *Quest for Booty* builds in the default
  folder.
- On a Windows PC where Control Flow Guard is enforced for every program, the games closed at start-up with the error
  0xc0000409 (issue [#22](https://github.com/undecuple/qwarks-awakening/issues/22); turning Control Flow Guard off for
  the game's program was the way round it). The games now use their own form of the jump they make while starting
  (patch 7066), which that check does not stop. Checked with a test under Wine and in scripted runs under Proton; not
  yet confirmed on a Windows PC with Control Flow Guard on.
- A game that cannot open its window or start Direct3D 12, or that fails while it boots, now shows an error box that
  names its log file and ends with an error code. Before, it could keep running with no window. Not yet seen in a
  failing start.
- Fixes found by comparing with another port of *Tools of Destruction* (credited in [NOTICE.md](NOTICE.md)), each with
  a test outside the game; none is checked for a visible change in a game yet: shaders that read the pixel position's
  w get 1/w as on the PS3 (patch 7108) and normalising a zero vector gives zero instead of an invalid value (patch
  7112); a game's save list comes in the order the game asks for, such as newest first (patch 7109); the system cache
  is kept for the same game after a clean exit and emptied otherwise (patch 7110); a second wait on the same SPU event
  flag is refused as on the PS3 instead of sleeping for good (patch 7111).
- With the pipeline look-ahead switched on (`LD_PSO_AHEAD=1`; off by default since 0.3.1), a draw whose graphics
  pipeline was not built yet waited for another pipeline, and the graphics device could be lost. It now waits for its
  own (patch 7082). Checked with a test outside the game; the look-ahead stays off by default.
- The shader translator handles six more fragment-program instructions (STR, SFL, DST, LIT, DP2A, RFL; patch 7067), and
  inline vertex arrays larger than the old buffer are drawn whole (patch 7068). Checked with tests outside the game and
  scripted runs of *Tools of Destruction*.

### [ToD] *Tools of Destruction*: in game
- Zordoom Prison and Meridian City, the two levels that stopped drawing when started directly with the game's developer
  level option (a known issue of earlier releases), now run on. A collision job on the SPUs calls code that the port runs in its
  SPU interpreter instead of as recompiled code; on the way back the port did not stop at the return address, so each
  pass of the job's loop went one call deeper until the SPU halted (patch 7120). With the fix, both levels drew frames
  to the end of 300-second scripted runs with no input, and so did Kerchu City and a scripted new game in Metropolis
  (420 seconds), where the same kind of stop had shown in one earlier run each (2026-11-24). With the fix switched
  off, Zordoom Prison stopped again after 113 seconds. On the build with all of this release's patches, a scripted new
  game and the levels from Metropolis to Kerchu City, each started directly, reached their levels and drew to the end
  of their runs (2026-11-24). Loading and drawing only, not play.

### [A4O] *All 4 One*: boots
- Luminopolis runs on past the freeze about 468 seconds in. The game's sound job list on the SPUs checks the interrupt state
  and stops when interrupts are on; the port reported them on while the jobs ran, which the PS3 never does (patch
  7105). A scripted new game now runs in Luminopolis to the end of a 600-second run (2026-11-19 and 2026-11-20), and
  scripted runs that load saves from later points reached their levels (creature_collector and Luminopolis,
  2026-11-20). The scripted runs do not move the
  characters, so whether they still fall through the floor (see [docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md)) is not
  checked yet.
- The busiest scenes draw faster. The game keeps an occlusion query (a count of the pixels that pass the depth test,
  made by the GPU for the game) open over thousands of draws, and while one was open the port could not hand the
  frame's draws to the GPU in parts: the GPU got most of a frame in one piece and the game waited for it. The port now
  ends such a query where it hands a part over, begins it again in the next part and adds the parts' counts, so the
  game gets the same results as before (patch 2173; checked with a host test, not yet against the GPU's own counts in
  the game). In two scripted runs from the same Luminopolis save with the same input, one with the change switched
  off (2026-11-24), frames with 6,000 draws or more went from 6.6 to 8.6 frames per second over seconds 400 to 720,
  and frames with under 4,000 draws from 10.3 to 11.6; both runs had the port's frame profiler on. Both figures are
  still low.

### [FFA] *Full Frontal Assault*: boots
- The title screen (PRESS START) is drawn: the game asks for the current user's details at start-up, and the port now
  answers with the signed-in user (patch 7083), so the game's save-data check runs and the front end continues
  (scripted run, 2026-11-18). A scripted new game then reaches the level phoenix_ph1, where the picture almost stops
  about four minutes after start (4 of 4 scripted runs, 2026-11-19 and 2026-11-20).
- The picture no longer almost stops in phoenix_ph1. Once a frame the game writes a jump into its graphics command
  buffer at the point the GPU is reading, moves the buffer's write position and soon puts the old command back. The
  port's command reader looks at the write position only every few milliseconds, so it could find the old command
  already back and read on into data that holds no commands. The game's stores to the write position now reach the
  port's graphics library, which keeps the word the reader is about to read until it has read it (patch 7116). In 4
  of 4 scripted runs (two new games and two from a campaign save, 420 seconds each, 2026-11-24) the game stays in
  phoenix_ph1 and keeps drawing to the end of the run, at no less than 7 frames per second in any minute after the
  level opened. The change is in code every game uses; scripted runs of *All 4 One*, *Into the Nexus* and *Tools of
  Destruction* on the same build reached their levels as before.

### [Nexus] *Into the Nexus*: boots
- A scripted new game now gets past the lobby, which stayed black in 0.3.1, to its first level, prison_transport. There
  a job on the SPUs stopped after about six minutes, because one call form in its code was recompiled
  as a call that never returns (patch 7106); a scripted run then stayed in the level for its full 960 seconds
  (2026-11-19).
- Ratchet stands in the prison transport instead of falling through its floor. The game's collision job reads data from another
  SPU's memory through the address window the PS3 gives each SPU thread; the port served that window from main memory,
  so every ground check missed (patch 7115). In a scripted run (2026-11-20) Ratchet stands and walks in the prison
  transport to the end of the 600-second run. The script does not leave the first room yet.

### [Launcher]
- The Windows downloads and the Linux tar.gz now carry `recomplauncher.json` beside the launcher, so RecompLauncher can install the port from this release page, ask for your own copy of a game (the `PS3_GAME` folder or a disc image) and start the launcher (on Linux the program or the AppImage). It also offers the display settings the games already read (window mode, window size, picture shape, FSR 1 upscaler, VSync), written to the same shared `display.ini` the launcher uses. It ships no game files.
- The launcher recognises more regional and digital releases of *Tools of Destruction*, *Quest for Booty*, *A Crack in Time*, the Collection and *Deadlocked HD*, marked as not tested: it names them as known releases and offers no build for them.
- Digital copies (PSN) of a game are found and named as such: the game's card says "Digital copy: not yet supported"
  and names the disc (with its update) to use for now; digital copies are added one game at a time, once each has been
  checked. A game update given as a PKG file is no longer offered as an update: the launcher asks for the installed
  update folder instead. A disc copy with its update and a digital copy of the same game can sit side by side.
  Checked with tests outside the launcher.
- The build check gives a reason instead of starting a build that ends in a black screen: an incomplete update, a PKG
  file, a partial disc folder, a missing disc, a damaged ISO, or build files that could not be installed. Checked with
  tests outside the launcher.
- Add game files: the paths picked in the drawer now reach the build check (before, the drawer did not pass them on), a
  path the check refuses keeps Build off, and a game that needs attention cannot be built until it is fixed. When the
  launcher's engine cannot start, a box says so. Checked with tests outside the launcher.
- A native Windows source build: `tools\build-windows.ps1` fetches the pinned llvm-mingw, CMake, Ninja and SDL3
  archives (checked against their SHA-256), prepares the patched ps3recomp copy, lifts and builds a game and stages
  it, with PowerShell and Python only (no WSL, Bash or Nix); see [docs/BUILDING.md](docs/BUILDING.md). A contributor
  reports that this path builds and boots the game natively on Windows (their own hardware); the project has not run
  it on Windows itself. The patched ps3recomp copy is now made by `tools/ps3recomp_patched.py` on every platform
  (`tools/ps3recomp-patched.sh` calls it); on Linux its tree is byte-identical to the old script's.
- The build check accepts an ISO that was decrypted in place and still starts with the disc's table of clear
  regions: when the game program inside it is readable, the image counts as decrypted. Before, such an image was
  refused as encrypted. Checked with synthetic images only.
- The launcher, the README banner, the GitHub preview image and the installer's pictures and icons now follow the same new look as the project page (dark navy, purple, cyan, a little gold; bolted panels, a holo grid and a progress dial), all drawn for this project.
- The controller test in Settings is now a test you start and stop. While it runs, the controller no longer moves
  through the launcher, so every button can be pressed safely. It ends with Stop test, Esc, holding B for two seconds,
  or leaving the page, and the controller works the launcher again once all its buttons are released.

### [Site and README]
- The project's current focus is now *All 4 One*; the roadmap and the README follow it, and the *Tools of Destruction* results stay recorded as earlier work.
- A new look for the project page and the README, drawn for this project: dark navy space, purple, cyan and a little
  gold, bevelled and bolted panels, a holo grid and a progress dial counted from the roadmap. The page works like a
  game's front-end menu: Up and Down (or a game pad, or a tap) pick a section on the left and it shows on the right;
  every section is still readable without the menu, and `plain.html` carries the same sections as one plain page with no
  script at all. The screenshots open in the page's own viewer, as before. The page still makes no request to any other
  site, keeps its strict content security policy, and respects reduced motion.
- The README's badges and divider strips follow the same colours; the three dividers (a bolt-and-plate strip, a holo-grid
  rule and a ring-and-orbit rule) are original drawings made by `tools/release/draw_dividers.py`.
- No game art, logo, font or screenshot is used as decoration, and no part of a game's own menu is copied.
- Checked offline (the generated pages equal the generator's output, both pages agree, no outside request, contrast of
  every text colour pair) and viewed in a Firefox-based browser in both colour schemes at desktop and phone width.

### Test setup
- The game runs named above (2026-11-18 to 2026-11-24) used the Windows programs under Proton on Linux, built from
  development versions of this release's source with the patches each line names. None of them was made on Windows
  itself; only the install-folder build fix (issue #44) was checked on a Windows 11 PC.

## [0.4.0] - 2026-11-18 (pre-release)

Summary: A new look for the launcher and the site, and a Linux launcher (tar.gz and AppImage) that builds the games and starts them through Proton.

A launcher release: a new look for the launcher and the project site, and a Linux launcher that starts the games
through Proton. The games' code is the same as in 0.3.1, so this version has no game notes; each game's state is in
its 0.3.1 notes and the [status table](README.md#status). Known issues of this release:
[docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md).

### [Launcher]
- New look for the launcher: navy, orange and steel colours, one accent colour per game, a top bar with Add game files
  and Menu, full-width library cards and a details panel with the game's tile. A game without art of your own shows a
  drawn strip on its card (the game's accent, a planet, stars, its series line and year), grey until the game is built.
  Checked in the Linux launcher with test libraries (light and dark, three window widths); the Windows launcher with
  the new look has not been started yet.
- The launcher on Linux: it runs natively and starts each Windows game through Proton, with one Wine prefix per game
  and saves kept outside the prefix. Settings > Proton chooses between the GE-Proton release the port is tested with
  (GE-Proton11-7, downloaded from its own release only after you confirm, about 564 MB, checked against a pinned
  SHA-256) and a Proton you already have. With umu-launcher installed, games start through it; without it, through
  Proton directly. Steam is not needed. Run once on NixOS with a launcher built from source (2026-11-16, GE-Proton11-7,
  without Steam or umu-launcher): the launcher's Play path started *Tools of Destruction* up to its "Press the START
  button" screen.
- A Linux download: `qwarks-awakening-launcher-0.4.0-linux-x86_64.tar.gz` holds the launcher (SDL 3 built in, so it
  needs only the C library: glibc 2.34 or newer), its Python engine (Python 3.10 or newer must be installed) and the
  build files, so Build needs no other download from this project. Unpack it and run `./install.sh`: it installs the
  launcher for your user under `~/.local/share/qwarks-awakening/launcher/`, with a menu entry and
  `~/.local/bin/qwarks-awakening`; `install.sh --uninstall` removes them and keeps your library, games and settings.
  Checked on 2026-11-16 with a tarball made the way the release workflow makes it, in a fresh Ubuntu 22.04
  container under Xvfb: install, a first start whose scan listed the eight games, uninstall. On 2026-11-17, on NixOS
  under Xvfb, the release workflow's tarball installed into an empty home folder built *Tools of Destruction* with the
  Linux build tools in about 5 minutes and started it through GE-Proton to its "Press the START button" screen. The
  tarball also holds [docs/LINUX.md](docs/LINUX.md). On NixOS the launcher starts with `steam-run qwarks-awakening`,
  and the build tools need it or nix-ld; Build says so when they cannot start. Building the launcher from source stays
  possible ([docs/LINUX.md](docs/LINUX.md)).
- On Linux, the Proton log (`logs/proton-<game>.log`) starts with the folder of the game's own log, and the game's
  page has "Open game log folder". A game built from a download names that release's version and public commit in its
  log, never the commit of a folder it was unpacked into. The build check names the disc version (known build) and
  the app version (your game files' PARAM.SFO) as such, so the two numbers no longer read as a contradiction.
- A Linux AppImage: `qwarks-awakening-launcher-0.4.0-x86_64.AppImage` holds the same launcher, engine and build
  files as the tarball in one file that runs where you keep it (`chmod +x`, then start it; without FUSE add
  `--appimage-extract-and-run`; on NixOS use `appimage-run`). It keeps the library, games and settings in the same
  folders as the tarball install and writes nothing inside itself. Checked on 2026-11-17 in a fresh Ubuntu 22.04
  container under Xvfb (started without FUSE, first start listed the eight games); building and playing from it
  have not been tried yet.
- Stop on a running game's page ends the game, on both systems. On Linux it ends every Windows process in that game's
  prefix (checked in the same run); on Windows it has not been tried yet.
- Linux build tools: Settings > Building > "Linux build tools" downloads llvm-mingw, CMake, Ninja and SDL3's package,
  each at a pinned version and SHA-256, after you confirm, so that Build works on Linux (see above for the build that
  was run). The build estimate for *Tools of Destruction* is now the measured one (about 5 minutes with 16 parallel
  jobs, about 0.7 GB).
- The build check knows more regions (issue [#23](https://github.com/undecuple/qwarks-awakening/issues/23)).
  *All 4 One* 1.03 EU (BCES01141, BCES01142), JP (BCJS30081) and Asia (BCAS20200), *Full Frontal Assault* 1.05 EU
  (BCES01594, BCES01626) and *Into the Nexus* 1.01 EU (BCES01908, BCES01949) decrypt to the same program as the US
  update and are accepted as known builds. When it refuses an `EBOOT.elf` it knows, it names the version it found:
  *Full Frontal Assault*'s EU disc and EU 1.04 update get "Wrong version", and *A Crack in Time*'s EU (BCES00511,
  BCES00726, BCES00748) and JP (BCJS30038) 1.20 updates, one program that differs from the US one, and *Tools of
  Destruction*'s EU disc (BCES00052), also a different program, get "Not supported yet". Digital (PSN) versions were
  not checked.
- The project has a Discord server, linked from the top of the README, with a forum where each release gets its own
  thread.
- After the update, a game built with 0.3.1 shows "Update available: rebuild". Only the version number in the port's
  build file changed; the games' code and the patches are the same as in 0.3.1, and Play stays available, so the
  rebuild can wait.
- The project site has the same look: a brand bar, a section rail and grouped panels. The README links the new
  [docs/LINUX.md](docs/LINUX.md) page and has a Linux row in its requirements table; its launcher screenshot shows
  the new look.

## [0.3.1] - 2026-11-16 (pre-release)

A fix release on top of 0.3.0: *Tools of Destruction*'s pause menu opens and closes again, *All 4 One*'s first
level is drawn in colour, the mouse pointer is a wrench, no console window opens with a game, and the launcher comes as
a single setup file. Known issues of this release: [docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md).

### [All games]
- The mouse pointer over a game's window is a wrench (patch 7065). In 0.3.0 it was an arrow taken over from another
  port.
- A game no longer opens a console window beside its own: the games are now Windows programs instead of console
  programs. The log file is written as before.
- Fixed the decoding of one-dimensional textures (patch 7045): they were read as two-dimensional images. This made the
  world of *All 4 One* white and *Into the Nexus*'s screen white after its post-processing pass.

### [ToD] *Tools of Destruction*: in game
- Fixed a hang when the pause menu opens, new in 0.3.0. The cause is the look-ahead that starts building the graphics
  pipelines of upcoming draws (patch 7050); it is now off unless `LD_PSO_AHEAD=1` is set. Without it the pause menu
  opened and closed in two scripted runs and in hand play of a development build (2026-11-13 and 2026-11-14); with it,
  four of four scripted runs hung. The cause inside the look-ahead is not found yet. With the look-ahead off, a
  level's first load builds its pipelines one after another again.
- With mouse look on, the pointer is hidden and held in the window while you play and shown in menus, the pause menu
  and cinematics. Not yet checked by hand.

### [A4O] *All 4 One*: boots
- The first level, Luminopolis, is drawn in colour (see [All games]). In hand play of a development build
  (2026-11-14) a new game reached the first fight in Luminopolis; the characters then fell through the floor (see
  [docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md)).

### [Launcher]
- A single setup file, `Qwarks-Awakening-<version>-setup-windows-x64.exe`, installs the launcher with everything a
  build needs, per user and without administrator rights, with Start menu and desktop entries and an uninstaller that
  asks before it removes your games and settings. The zips stay as the portable option. Checked under Proton on
  Linux: install, install over an earlier install (your games, logs and settings stay), install into a folder whose
  path has spaces and apostrophes, uninstall (2026-11-13 and 2026-11-14). Not tried on Windows.
- Checksums: one `SHA256SUMS` file per release instead of a SHA-256 file for each download.
- The launcher's release is the one marked Latest on the releases page.

## [0.3.0] - 2026-11-13 (pre-release)

Since 0.2.1 the launcher builds games, *Deadlocked HD* builds and boots, every other game was run again with scripted
input, the window and display settings are new, and the stall while a level's graphics pipelines are built is
shorter. Each game's line gives its playability state in this release (the states are defined in
[RELEASE-CRITERIA.md](docs/RELEASE-CRITERIA.md)); no game was played through by hand. Known issues of this release:
[docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md).
Patch numbers name this repository's own fixes on top of ps3recomp, the files in
[`port/patches/`](port/patches/); they are not ps3recomp's numbering. Frame rates are frames presented to the screen
per second, in every game's line.

### [All games]
- Window placement: each game's window remembers its place and size, and the game keeps drawing and running while the
  window is dragged or resized. Checked in scripted runs of *Tools of Destruction*, 2026-11-10 (Windows program under
  Proton on Linux).
- FSR 1 upscaling as a setting: `upscale = fsr1` (with `upscale_sharpness` 0 to 2) in `display.ini`; off by default.
  Checked in a scripted run of *Tools of Destruction*, 2026-11-10.
- Shared settings: display and control keys in `shared/display.ini` and `shared/keybinds.ini` apply to every game, and a
  key in a game's own file wins. Tested on the host only, not yet in a game run.
- Fixed a lost fence in the runtime's graphics fence queue (patch 7042): the queue published a slot before its
  value had landed, so a game could wait for a fence that never arrived and the renderer timed out. This was why
  *Ratchet & Clank 1* froze after its intro. It is a general fix and is not specific to that game.
- Fixed false downloadable-content ownership: a game's check for a file that is not installed now answers "not
  installed", as the console does, instead of "licensed" (patch 7046). This removed the unlock of *A Crack in
  Time*'s pre-order content (a scripted run, 2026-11-10). The check reads the file's type, so a folder, pipe or socket
  with the file's name also counts as not installed (host test). *All 4 One* and *Full Frontal Assault* make the same
  call and get the new answer; what it changes in those two games was not checked.
- Shorter stalls while a level's graphics pipelines are built (patches 7050, 7051, 7052, 7054 and 7061): the
  renderer builds the pipeline a draw is waiting for first, starts building pipelines of draws it sees coming, sizes
  its build threads from the PC's processor count, and stores every pipeline it built in its cache file, so the next
  start can build them before they are needed. Measured on *Tools of Destruction* only, scripted, from a new game with
  an empty shader cache: the longest stall, at Metropolis's first frame, was about 26 to 32 s without these changes (single
  runs of earlier builds, 2026-11-10/11) and 12.6 and 15.8 s with them (two runs of a build of this release's code, 2026-11-12). With the cache
  of an earlier start it was 1.3 s (one run, 2026-11-11, before the changes). At exit the renderer now waits for
  builds still running before it frees the pipeline store (found in code review; the exit path was checked in one
  scripted run). Shorter stalls remain after the level starts.
- Two voice-chat event functions that games call were missing and now answer as on the console (patch 7048;
  host test only, no game run with it).
- Host tests in CI: every push and pull request runs the runtime's host tests against the patched recompiler tree (no
  game data and no GPU needed; a skipped test counts as a failure) and the release tools' tests.
- Playability badges in the README: one per game, each a dated, measured run, with the six states defined in
  [RELEASE-CRITERIA.md](docs/RELEASE-CRITERIA.md). The badges are written from the game catalogue, so they cannot drift
  from it.
- [AGENTS.md](AGENTS.md): rules for AI coding agents that work on this repository.
- New guide: [docs/ONLINE.md](docs/ONLINE.md), on online play (it does not work yet in any game) and how the port will
  connect to re-psn.

### [ToD] *Tools of Destruction*: in game
- Fixed the washed-out glow: a texture's gamma setting that decodes the alpha channel was ignored, so the environment
  cube's alpha stayed undecoded and glow came out too strong (patch 7049). The mean brightness of a
  Metropolis frame fell from 118 to 80 (one scripted run, 2026-11-10), and a 16-minute scripted run after the change
  behaved as before.
- A scripted new game from an empty install installs its data, plays the intro and reaches Metropolis; the player then
  moves, jumps, swings the wrench and fires for about 11 minutes. Two runs of 16 minutes each, 2026-11-10; no crash.
  Not played through, not played by hand in this release.
- Each level started directly, as a test: the game's own developer start option opens a level without the story
  before it. Started that way with no input and left for 300 seconds, 17 of the game's 19 level ids (Metropolis,
  Cobalia, Stratus City, Fastoon, the first space combat, the Imperial Fight Festival, Apogee Space Station, the pirate
  base, the second space combat, Rykan V, Sargasso, Iris, the third space combat, Kerchu City, Slag's fleet, the
  Cragmite ruins and the return to Fastoon) loaded, drew frames to the end of the run and did not crash, at about 12 to
  59 frames per second over the last two minutes, 11 of the 17 under 30 (scripted, 2026-11-12 and 2026-11-13). Zordoom
  Prison and Meridian City drew their first frames and then stopped drawing (see
  [docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md)). This shows that those levels load and draw; it does not show that
  they can be played, and the game was not played through.

### [QfB] *Quest for Booty*: in game
- A scripted new game from a fresh install installs its data, plays the intro and reaches the ship deck, with about 90
  seconds of scripted play without errors (one run, 2026-11-10).

### [ACiT] *A Crack in Time*: boots
- A scripted new game (1.20 update) now gets past its first save and reaches its first level, `great_clock_a`, where
  the opening cutscenes play: 4 of 4 scripted runs, 2026-11-10 (patch 7053; the save dialog now takes the
  time the console's takes, which the game's menu waits for). In one run Clank is on screen in the level's corridor
  under scripted stick input; player control is not confirmed and the game is not playable.
- The false unlock of pre-order content is gone (see [All games]).

### [A4O] *All 4 One*: boots
- Scripted menus reach the first level (Luminopolis), shown with a white 3D view. The game then stops drawing: its
  sound job list does not finish. Not fixed.

### [FFA] *Full Frontal Assault*: boots
- Builds and installs its data; the screen stays black (a black frame is the game's own output). Not fixed.

### [Nexus] *Into the Nexus*: boots
- Builds, installs its data and shows its intro movie; the lobby stays black. Not fixed.

### [R&C 1], [R&C 2], [R&C 3] *Ratchet & Clank Collection*: in game
- Each game builds into its own program and a scripted new game reaches its first level with Ratchet under scripted
  control (2026-11-10, one build of each): *Ratchet & Clank 1* reaches Veldin (about three minutes, about 8 frames per
  second); *Ratchet & Clank 2* reaches Aranos (about a minute at 41 to 65 frames per second); *Ratchet & Clank 3*
  reaches Veldin (about three minutes at about 23 frames per second). No crash. These are scripted figures.

### [DLHD] *Ratchet: Deadlocked HD*: builds, boots to its main menu
- Builds for the first time and, from an installed copy of the game, shows its warning screen and main menu at 62 to
  98 frames per second (one scripted run); a scripted new game then plays its in-engine intro and stops before the
  first level (2026-11-10). Not playable.

### [Launcher]
- The launcher builds games: Build, Rebuild, Play and Cancel per game, with the build's stage and progress, the last
  build's result and the game's log. The first-run engine finds your copy and the EBOOT, lifts the game and compiles
  it on your PC. Checked on Linux, 2026-11-10: *Tools of Destruction* and *Ratchet & Clank 2* built from a decrypted
  EBOOT; the programs equal those of the manual build except for build paths. Not tried on Windows.
- Every game the launcher can build offers Build, with a note on how far that game gets in this release.
- Release tags per part: the launcher's release, `launcher-v0.3.0`, carries the downloads; each game with an entry
  above has its own release with notes only (`tods-v0.3.0`, `qfb-v0.3.0`, `acit-v0.3.0`, `a4o-v0.3.0`, `ffa-v0.3.0`,
  `nexus-v0.3.0`, `rc1-v0.3.0`, `rc2-v0.3.0`, `rc3-v0.3.0`, `dlhd-v0.3.0`). Earlier releases were tagged `v0.1.0` to
  `v0.2.1`.
- Two downloads per launcher release, with a SHA-256 file for each and a `SHA256SUMS` list: the bare launcher
  (`Qwarks-Awakening-<version>-launcher-windows-x64.zip`), which asks before it fetches the build files on your first
  Build, and the full build zip (`Qwarks-Awakening-<version>-build-windows-x64.zip`), which holds the same files for an
  offline build. A third file, `Qwarks-Awakening-<version>-launcher-symbols.zip`, holds the launcher's own debug
  information; the launcher fetches it only when you press its button in Settings.
- A game built from an older release shows "Rebuild" only when its build inputs changed; saves and settings are never
  touched.
- Online settings (method, server and online name) in the launcher. They only write a settings file; no game reads it
  yet.

### Test setup
- The runs of 2026-11-12 and 2026-11-13 named above used the Windows program under GE-Proton11-7 on Linux, an NVIDIA
  GeForce RTX 4060 with driver 595.112.07 and an Intel Core i7-12700KF, and a build of this release's source (the same
  code apart from the version number). No run was made on Windows itself.

## [0.2.1] - 2026-11-04 (pre-release)

### Added
- [docs/FEATURE-PARITY.md](docs/FEATURE-PARITY.md): for each game, the console version's features and whether each
  works in the port, with an estimate per game.
- *Tools of Destruction*: mouse look, off by default (`[mouse] look = on` in the game's `keybinds.ini`). Moving the
  mouse turns the camera left and right and tilts it up and down within the game's own limits; the pointer is hidden in
  play and shown in menus. Checked in scripted runs only; not tried by hand yet.

### Changed
- *Tools of Destruction*: too-strong glow and reflections are fixed. A texture no longer reads from the picture being
  drawn (this also removes the HUD prompt mirrored into the scene at Fastoon's spaceport), and reflection maps are
  read with the right layout (the white sheen on floors and pillars is gone). Checked in scripted runs; not tried by
  hand yet.
- The later games run their SPU job code translated instead of interpreted, and an SPU task scheduler that is not
  translated yet no longer keeps processor cores busy while it waits. Scripted runs, 2026-11-04, frames per second
  over the same part of each run: *A Crack in Time* about 3 to 17, now past its intro to a loading screen; *Into the
  Nexus* about 2 to 28, but its screen is black; *All 4 One* about 3 to 13, title screen.
- *Quest for Booty* is built for the first time. On a first start it installs its game data; a new game writes its
  save and plays the prologue's opening cutscene (scripted run). The game-data check now tells a game whether its data
  is new, and the web-browser functions it calls at start answer as on the console.
- *All 4 One* and *Full Frontal Assault* are built for the first time: *All 4 One* shows its title screen; *Full
  Frontal Assault* installs its data, but its screen stays black.
- *Tools of Destruction* was checked with these changes on 2026-11-04, five minutes each under GE-Proton11-7 on an
  NVIDIA GeForce RTX 4060 (driver 595.112.07), scripted: a first start on an empty drive installs the game data and
  shows "Setup complete"; a new game reaches Metropolis and goes on to Cobalia; a saved game loads into Fastoon. None
  of the runs crashed.

## [0.2.0] - 2026-11-03 (pre-release)

### Added
- A log file per game: each game writes `logs/<game>/` beside its program, with a header (port version, game and
  title ID, Windows or Wine/Proton version, CPU, memory, settings in use) and the reason the game ended; a crash also
  leaves a crash report and a minidump there. Your user name and home folder are removed from
  them. Checked with *Tools of Destruction* under Proton on 2026-11-03: a five-minute run and a forced crash.
- A launcher preview in `launcher/` (SDL3 and Dear ImGui): it lists all eight games with their state, shows which of your
  files it found, and has screens for choosing the folders by hand (seen in screenshots on Linux; not tried on Windows
  yet). It does not build or start a game yet.
- The launcher preview as a Windows x64 download: the release page carries
  `Qwarks-Awakening-0.2.0-launcher-windows-x64.zip`, built from this repository by the release workflow on GitHub. It
  holds the launcher, SDL3, its fonts, the file-finding tool with the Python that runs it (nothing else to install)
  and the licences; no game files and no game program. On the first start it looks in RPCS3's usual folders and
  writes its game list.
- Offline behaviour for the network and PlayStation Network functions the later games import (HTTP, SSL, network
  sockets and status, PSN sign-in, friends, scores, matching, store): they answer as a console with no network
  connection does. Host-tested; no game has run with them yet.
- Issue forms ask which game a report is about.
- Keyboard controls for *Tools of Destruction*, with default keys for every pad button, played by hand under Proton on
  2026-11-03. Mouse look is in the code but off by default until it has been tested.
- Settings per game: each game keeps its own `keybinds.ini`, `display.ini` and `settings.ini` in its own folder, so
  keys and display choices for one game do not change another.
- *Tools of Destruction*: QUIT TO DESKTOP and QUIT TO MAIN MENU entries at the end of the pause menu's OPTIONS page,
  off unless `RC_PAUSE_QUIT=1` is set. Quitting to the desktop works in a scripted run. Known problems, which are why it
  is off: the two entries are drawn below the menu's box and the label shown can name the other entry, and QUIT TO MAIN
  MENU loads the last save again instead of stopping at the title screen.

### Changed
- *A Crack in Time* (1.20 update) now starts and shows its intro: Qwark's cinematic is drawn on screen. It runs very
  slowly (about one frame per second) and is not playable. Three changes got it there: a lock-free queue push between
  the main processor and the SPU tasks now wakes the waiting task; an error raised inside the game's Lua scripts now
  returns to the script's error handler instead of ending the game after seven seconds; and an SPU task scheduler
  that the game ships as SPU code, and that is not translated yet, now runs in the runtime's SPU interpreter.
- *Into the Nexus* (1.01 update) is built for the first time and shows its intro, the Polaris News broadcast with
  subtitles, at the same slow speed; not playable.
- *Tools of Destruction* was checked with these changes: a new game and a saved game, five minutes each, without a
  crash.
- The PPU code of *Quest for Booty*, *Ratchet: Deadlocked HD* and the *Ratchet & Clank Collection*'s programs is
  lifted, and *Quest for Booty*'s SPU programs are found and translated; none of these is built yet.

## [0.1.0] - 2026-11-03 (pre-release)

### Added
- First public pre-release, source code only: the port of *Ratchet & Clank Future: Tools of Destruction* (US disc,
  BCUS98127) by static recompilation on ps3recomp v0.18.0, with this port's patches in `port/patches/`, built on Linux
  with Nix from your own copy of the game ([docs/BUILDING.md](docs/BUILDING.md)). No game files and no game program
  are included.
- *Tools of Destruction* starts as a Windows program and can be played by hand with a controller: a new game starts in
  its first level, Metropolis, and from a saved game the ship flies on to later planets such as Cobalia. Checked under
  GE-Proton11-7 on Linux with an NVIDIA GeForce RTX 4060 (driver 595.104.2) on 2026-10-22; hand play in
  Fastoon averaged about 37 frames per second over one 147-second session; scripted frame rate not measured.
  The source as released (ps3recomp v0.18.0) was checked on 2026-11-03 under GE-Proton11-7 with the same GPU (driver
  595.112.07): a new game reaches Metropolis and a saved game loads into Fastoon, five minutes each without a crash.
- A DualShock 4 pad (through SDL3), Alt+Enter fullscreen and in-game saving work under Proton.
- The PPU code of *A Crack in Time* and *Into the Nexus* is lifted with the same tools; neither game is linked or
  running yet.

