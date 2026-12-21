> [!IMPORTANT]
> **This build is frozen.** Launcher 0.4.3 is the last release: there will be no more releases or fixes for it.
> Work goes on as a new native port: the games' code recompiled to run in the Godot engine, built on your PC from your own disc, with no emulation. It is not public yet and has no date.
> Every existing release stays downloadable. Issues stay open for help with the current build. Details: [#64](https://github.com/undecuple/qwarks-awakening/issues/64).

<div align="center">

<picture>
  <source media="(prefers-reduced-motion: reduce)" srcset="assets/banner.png, assets/banner@2x.png 2x">
  <img src="assets/banner.webp" srcset="assets/banner@2x.webp 2x" width="1280"
       alt="Qwark's Awakening. Ratchet &amp; Clank (PS3) // Unofficial PC Port (moving to Godot), built on your PC from your own game">
</picture>

# Qwark's Awakening

**Ratchet & Clank (PS3) // Unofficial PC Port (moving to Godot): an unofficial fan port that is moving to the Godot engine, where the PS3 games' recompiled code will run, built on your PC from your own copy; the design goal is no emulation.**

[![Release](https://img.shields.io/github/v/release/undecuple/qwarks-awakening?include_prereleases&filter=launcher-v*&style=flat-square&label=release&labelColor=0C101A&color=EAB75C)](https://github.com/undecuple/qwarks-awakening/releases)
[![Discord](https://img.shields.io/badge/discord-join-5865F2?style=flat-square&logo=discord&logoColor=white&labelColor=0C101A)](https://discord.gg/W8fMT78Q7k)
[![Downloads](https://img.shields.io/github/downloads/undecuple/qwarks-awakening/total?style=flat-square&label=downloads&labelColor=0C101A&color=A78BFA)](https://github.com/undecuple/qwarks-awakening/releases)
[![Stars](https://img.shields.io/github/stars/undecuple/qwarks-awakening?style=flat-square&label=stars&labelColor=0C101A&color=A78BFA)](https://github.com/undecuple/qwarks-awakening/stargazers)
[![Licence: MIT](https://img.shields.io/badge/licence-MIT-64DCE8?style=flat-square&labelColor=0C101A)](LICENSE)
[![Last commit](https://img.shields.io/github/last-commit/undecuple/qwarks-awakening?style=flat-square&label=last%20commit&labelColor=0C101A&color=A78BFA)](https://github.com/undecuple/qwarks-awakening/commits/main)
[![Issues](https://img.shields.io/github/issues/undecuple/qwarks-awakening?style=flat-square&label=issues&labelColor=0C101A&color=A78BFA)](https://github.com/undecuple/qwarks-awakening/issues)
<br>
[![Status: early work](https://img.shields.io/badge/status-early%20work-EAB75C?style=flat-square&labelColor=0C101A)](#status)
[![Earlier builds: Windows x64](https://img.shields.io/badge/earlier%20builds-Windows%20x64-64DCE8?style=flat-square&labelColor=0C101A)](#what-you-need)
[![Earlier builds' renderer: Direct3D 12](https://img.shields.io/badge/earlier%20builds%20renderer-Direct3D%2012-64DCE8?style=flat-square&labelColor=0C101A)](#how-it-works)
[![CI](https://img.shields.io/github/actions/workflow/status/undecuple/qwarks-awakening/ci.yml?branch=main&style=flat-square&label=CI&labelColor=0C101A&color=64DCE8)](https://github.com/undecuple/qwarks-awakening/actions/workflows/ci.yml)

**[Download](https://github.com/undecuple/qwarks-awakening/releases/latest)** · **[Installing](#install)** · **[Known issues](docs/KNOWN_ISSUES.md)** · **[Report an issue](https://github.com/undecuple/qwarks-awakening/issues/new/choose)** · **[Building](docs/BUILDING.md)** · **[Linux](docs/LINUX.md)**

</div>

> **Bring your own game.** This repository holds only the port: source code, patches to the recompiler, tools and
> documentation. It contains no game files (game code, game data or game assets), keys or firmware, and it never will; the screenshots
> are of the port running ([NOTICE](NOTICE.md#rights-holders)). To build a game you
> need your own copy of it and the decrypted `EBOOT.elf` made from that copy ([What you need](#what-you-need)).

*Qwark's Awakening* is a fan project's name, after a character from the series. It is not official and not
affiliated with or endorsed by Sony Interactive Entertainment or Insomniac Games.

**Status: early work, not playable yet.** The port is moving to a new route: the games' recompiled code will run in
the Godot engine, built on your PC from your own disc dump and your own decrypted executable; the design goal is no
emulation.
*Ratchet & Clank*, the first game of the PS3 *Ratchet & Clank Collection*, comes first. Its main-CPU code is lifted,
and the library built from it loads in Godot. No level boots in Godot yet; the new route is work in progress, not
public yet, and has no release or date ([ROADMAP](docs/ROADMAP.md)). The earlier Windows builds, made with the previous
approach, are frozen: launcher <!-- version -->0.4.3<!-- /version --> was the last release ([CHANGELOG](CHANGELOG.md)),
and there will be no more releases or fixes for them. Every existing release stays downloadable.
How far each game got with them is in the [status table](#status); nobody played a game through. No game is online yet
([ONLINE.md](docs/ONLINE.md)).

<div align="center">

<!-- badges:start -->
[![ToD: in game](assets/badges/tods.svg)](docs/FEATURE-PARITY.md#ratchet--clank-future-tools-of-destruction) [![QfB: in game](assets/badges/qfb.svg)](docs/FEATURE-PARITY.md#ratchet--clank-future-quest-for-booty) [![ACiT: boots](assets/badges/acit.svg)](docs/FEATURE-PARITY.md#ratchet--clank-future-a-crack-in-time) [![A4O: boots](assets/badges/a4o.svg)](docs/FEATURE-PARITY.md#ratchet--clank-all-4-one) [![FFA: boots](assets/badges/ffa.svg)](docs/FEATURE-PARITY.md#ratchet--clank-full-frontal-assault) [![Nexus: boots](assets/badges/nexus.svg)](docs/FEATURE-PARITY.md#ratchet--clank-into-the-nexus) [![R&C 1: in game](assets/badges/rc1.svg)](docs/FEATURE-PARITY.md#ratchet--clank-collection-ratchet--clank-1-2-and-3) [![R&C 2: in game](assets/badges/rc2.svg)](docs/FEATURE-PARITY.md#ratchet--clank-collection-ratchet--clank-1-2-and-3) [![R&C 3: in game](assets/badges/rc3.svg)](docs/FEATURE-PARITY.md#ratchet--clank-collection-ratchet--clank-1-2-and-3) [![Deadlocked HD: menus](assets/badges/dlhd.svg)](docs/FEATURE-PARITY.md#ratchet-deadlocked-hd)

*Each state is a measured run (last checked 2026-11-24, the Windows programs under Proton on Linux). "In game" means reached with scripted input, not played through by hand. The six states are defined in [RELEASE-CRITERIA.md](docs/RELEASE-CRITERIA.md).*
<!-- badges:end -->

</div>

Contents: [Install](#install) · [Status](#status) · [Settings, controllers and known issues](#settings-and-known-issues) · [How it works](#how-it-works) · [Credits](#credits-licence-related-projects)

<p align="center"><img src="assets/divider-plate.png" width="900" alt=""></p>

## Install

The Godot route is not public yet and has no release. What you can install today is the earlier Windows builds'
launcher: launcher 0.4.3 was the last release, and there will be no more releases or fixes for it. Every existing
release stays downloadable.

The launcher lists the games, finds your files, builds a game from your own copy and starts it. The full Windows
setup includes Python and the compiler. On Linux you need system Python and a Vulkan driver for games. The launcher
can download the compiler tools and Proton with your confirmation.

<p align="center"><img src="assets/launcher-library.png" width="720"
  alt="The launcher's library on its first start: eight game cards with drawn strips in each game's colour, all marked Not added"></p>

*The launcher on its first start, before any game was added (version 0.4.0, the Linux launcher's own screenshot mode on a new, empty library, 2026-11-16). The Windows launcher is built from the same code.*

### What you need

| | Needed | Notes |
|---|---|---|
| **Your game** | Your own copy of each game, as a decrypted folder or ISO | Title IDs and updates per game: the table below |
| **Decrypted EBOOT** | `EBOOT.elf` (the Collection: `RC1.ppu.elf`, `RC2.ppu.elf`, `RC3.ppu.elf`, one per game), made from your own copy | This project gives no decryption tools or instructions. [RPCS3](https://rpcs3.net) and its documentation are the place to start. |
| **Collection programs** | One decrypted program per game: Ratchet & Clank 1, 2 and 3 | The *Ratchet & Clank Collection* needs one for each of its three games; the disc's own `EBOOT` is only the Collection's menu and builds nothing. |
| **Windows** | Windows 10 or 11, 64-bit | Project game tests ran under Proton on Linux. A contributor reported a native Windows source build and ToD boot (see [Status](#status)) |
| **Linux** | x86-64 with glibc 2.35 or newer, Python 3.10 or newer and a 64-bit Vulkan driver | The launcher runs natively (Linux download, or built from source) and starts each game through Proton. The download was installed, started and removed in an Ubuntu 22.04 container (2026-11-16); on NixOS the download built *Tools of Destruction* and started it to its title screen (2026-11-17): [docs/LINUX.md](docs/LINUX.md) |
| **GPU** | Direct3D 12 | Project runs include an NVIDIA GeForce RTX 4060. See the [changelog](CHANGELOG.md) for the laptop runs and [Status](#status) for the contributor's Windows smoke test |
| **CPU and memory** | x86-64 with SSE4.1 for every game; 16 GB of memory to build | Tested only on an Intel Core i7-12700KF. If SSE4.1 is missing, the Windows program shows a processor warning and exits with code 3 before starting the game. |
| **Disk** | The install, plus several GB for each game you build | The setup download is about 100 MB. One Linux launcher build of *Tools of Destruction* used about 0.7 GB ([Linux builds](docs/LINUX.md#building-games-on-linux)) |

| Game | Title IDs whose program the launcher accepts (region) | Update |
|---|---|---|
| *Tools of Destruction* | BCUS98127 (US disc) | none (disc 02.00) |
| *Quest for Booty* | BCES00301 (EU disc) | none |
| *A Crack in Time* | BCUS98124 (US) | 1.20 |
| *All 4 One* | BCUS98175 (US), BCES01141, BCES01142 (EU), BCAS20200 (Asia), BCJS30081 (JP) | 1.03 |
| *Full Frontal Assault* | BCUS98380 (US), BCES01594, BCES01626 (EU) | 1.05 |
| *Into the Nexus* | BCUS99245 (US), BCES01908, BCES01949 (EU) | 1.01 |
| *Ratchet & Clank Collection* (1, 2 and 3) | BCUS98282 (US disc) | none |
| *Deadlocked HD* | NPUA80646 (US digital) | none |

The launcher checks your `EBOOT.elf` against the programs it knows. For a game with an update it needs the program
from that update; a disc or older update program it knows is refused by name ("Wrong version"). The regions
listed for one game share one program: their decrypted `EBOOT.elf` files are identical. *A Crack in Time*'s EU
(BCES00511, BCES00726, BCES00748) and JP (BCJS30038) 1.20 updates and the EU disc of *Tools of Destruction*
(BCES00052) are different programs from the US ones, so the launcher refuses them by name ("Not supported yet"). Digital (PSN) versions are untested, apart from *Deadlocked HD*,
which is digital only; an `EBOOT.elf` the launcher does not know gets the warning "Unknown build, may still work". The
port was tested with one copy of each game; the other regions listed share its program but were not run.

### Steps

1. Download `Qwarks-Awakening-<version>-setup-windows-x64.exe` from the
   [Latest release](https://github.com/undecuple/qwarks-awakening/releases/latest).
   You now have one setup file.
2. Run it. The program is not signed, so Windows may show "Windows protected your PC". Choose "More info", then
   "Run anyway". The setup's welcome page opens.
3. Click Next, Next, Install. The default folder is `%LOCALAPPDATA%\Programs\Qwark's Awakening`; you can pick
   another one. No administrator rights are needed. The last page says "Setup is done".
4. Click Finish with "Start Qwark's Awakening" ticked. The launcher opens. On its first start it looks for your
   games in RPCS3's usual folders, reading only, and writes `library.json` in the install folder.
5. Pick a game and click Build. If a game is missing, add its folder under Settings, Locations. The build takes
   a while. When it ends, the launcher says "Finished: ... is built and ready to play." Click **Play**.

Portable (no install): each launcher release also has two zips. The full build zip holds the same files as the
setup. The launcher zip holds only the launcher; it asks before it downloads the build kit on your first Build. Unpack
the whole folder, then start `Qwarks-Awakening-launcher.exe`. `SHA256SUMS` on the release page lists the checksum of
every file.

Linux: download `qwarks-awakening-launcher-<version>-linux-x86_64.tar.gz` from the same release, unpack it and run
`./install.sh` in its folder. It installs the launcher for your user (no administrator rights) with a menu entry;
`install.sh --uninstall` removes it again. Or take `qwarks-awakening-launcher-<version>-x86_64.AppImage`, the same
launcher in one file that runs where you keep it: `chmod +x` it and start it (on NixOS: `appimage-run`).
[docs/LINUX.md](docs/LINUX.md) has the details and the Proton choice.

Uninstall from Windows Settings, Apps, or from the Start menu. The uninstaller removes the program files. It asks
before it deletes your library, your built games with their saves, and the logs. Then it asks before it deletes the
games' settings. Both answers default to No.

### If something goes wrong

| What you see | What to do |
|---|---|
| "Windows protected your PC" | The program is not signed. Choose "More info", then "Run anyway". |
| Your antivirus removes the setup, the launcher or a built game | New programs without a signature are sometimes flagged. Compare the file with `SHA256SUMS` on the release page, then restore it. |
| Setup: "The install folder must be called ..." or "... already holds files that are not from Qwark's Awakening" | Pick an empty folder, or keep the default. |
| Setup: "... is inside OneDrive" or "... contains the character ..." | Pick a folder outside OneDrive whose path has none of `[ ] ;`. |
| Setup stops some other way | Its log is `Setup Log <date> #<n>.txt` in `%TEMP%`. |
| "Last build did not finish" | The reason is shown under it. The build log is `build\firstrun\<game id>\firstrun.log` in the install folder. |
| "Another game is being built. Wait for it to finish, then try again." | One build runs at a time. |
| "Could not start the game", or the game window closes at once | The game's log and any crash report are in `logs\` beside the game's program, under `games\<game id>\` in the install folder. |
| Game exit code 0 | A clean window close or quit can return 0; the game can also return its own status. If it closed unexpectedly, check the last lines of the game log at the location above. |
| Game exit code 1 | The port could not reserve memory or load the game program, or the game returned this status. Check the last log lines: for a memory error, close other programs and retry; for a load error, check whether the build finished. |
| Game exit code 2 | The game program was started without the path to its game executable data. Start it with the launcher's **Play** button. The game can also return this status; check the log if it was started through the launcher. |
| Game exit code 3 | A processor warning naming SSE4.1 means the CPU lacks a required feature; this check happens before the game log opens. Without that warning, check the last lines of the game log at the location above: `window-close shutdown did not finish` after closing or quitting means shutdown hung. An abort or uncaught error can also stop the program; look for `[abort-trap]` in captured output, if available ([Linux logs](docs/LINUX.md#logs-and-troubleshooting)). A stuck game call can also return 3 in builds without fatal-error logging (normally it returns 70). On Linux without GLX, see [Known issues](docs/KNOWN_ISSUES.md#exit-code-3-on-linux-with-a-headless-x-server). The code alone does not identify the cause. |
| Game exit code 4 | The game window or Direct3D 12 renderer could not start, including the fallback renderer if tried. Check the graphics driver and the last game log lines. |
| Game exit code 5 | The game's starting function returned unexpectedly without a normal quit status. Check the last game log lines and any crash report. The game can also return this status itself. |
| Game exit code 70 | Fatal error: check the game log and text crash report at the location above for the reason, such as a stuck game call. The game can also return this status itself. |
| Another game exit code | The game can pass its own exit status through, or Windows/Wine can end the process after a crash. Include the code and the last game log lines when reporting it. |
| "No controller found." | Connect the pad and press any button; the list updates by itself. |

The game logger redacts recognised user-folder and absolute-path patterns in game logs and text crash reports.
The build log, `firstrun.log`, replaces recognised home folders and account names with placeholders while keeping the
path structure below the home folder. Captured Proton output can still contain full paths.
Check any log or report for personal information before attaching it to an [issue](https://github.com/undecuple/qwarks-awakening/issues/new/choose).
To build from source instead,
follow [docs/BUILDING.md](docs/BUILDING.md) (native Windows or Linux with Nix).

<p align="center"><img src="assets/divider-grid.png" width="900" alt=""></p>

## What makes it different

| Claim | Proof |
|---|---|
| The new route will run the recompiled game code in the Godot engine, built on your PC from your own copy; the design goal is that nothing is emulated. In progress: the main-CPU code of *Ratchet & Clank* is lifted and its library loads in Godot; no level boots yet | [ROADMAP](docs/ROADMAP.md), [How it works](#how-it-works) |
| Earlier Windows builds: native code, not an emulator: the game's main-CPU (PPU) code and its SPU programs are recompiled to C ahead of time | [How it works](#how-it-works), [BUILDING.md](docs/BUILDING.md) |
| One runtime and one set of tools for the whole PS3 series, one program per game | [Status](#status), [FEATURE-PARITY.md](docs/FEATURE-PARITY.md) |
| Insomniac's SPU job code runs recompiled: *A Crack in Time*'s loading screen went from about 3 to about 17 frames per second (scripted runs, 2026-11-04; a loading screen, not play) | [CHANGELOG 0.2.1](CHANGELOG.md) |
| Built from your own copy; no game code or data is shipped or downloaded (the launcher's cover-art switch, opt-in and not wired yet, will fetch cover images from IGDB.com) | [NOTICE.md](NOTICE.md), [requirements.md](docs/requirements.md) |
| Run results in this README and in the feature-parity page give their date and how they were run; scripted and hand-play figures are kept apart | [Status](#status), [FEATURE-PARITY.md](docs/FEATURE-PARITY.md) |
| General fixes go back to ps3recomp | [#401](https://github.com/sp00nznet/ps3recomp/pull/401), [#405](https://github.com/sp00nznet/ps3recomp/pull/405), [#408](https://github.com/sp00nznet/ps3recomp/pull/408), [#415](https://github.com/sp00nznet/ps3recomp/pull/415), [#429](https://github.com/sp00nznet/ps3recomp/pull/429), all merged |

<p align="center"><img src="assets/divider-orbit.png" width="900" alt=""></p>

## Status

The Godot route has no game runs yet: *Ratchet & Clank*'s library loads in Godot, and the next step is its first
level ([ROADMAP](docs/ROADMAP.md)). Everything below is the earlier Windows builds, the previous approach: every existing
release stays downloadable, but there will be no more releases or fixes for them (launcher 0.4.3 was the last). In their tables, "first target" is *All 4 One*, their last focus.

| Platform | How it runs | Renderer | State | Tested on |
|---|---|---|---|---|
| Windows 10/11 | native exe | Direct3D 12 | builds; a contributor reports that the native source build builds and boots the game on Windows (their own hardware); the project has not run it on Windows itself | The contributor's machine: Windows build 26200, NVIDIA GeForce RTX 5070, AMD Ryzen 7 9800X3D |
| Linux | the Windows exe under Proton | Direct3D 12 through vkd3d-proton | runs, scripted and by hand | NVIDIA GeForce RTX 4060, driver 595.112.07, GE-Proton11-7, Intel Core i7-12700KF |

Runs of *Tools of Destruction*. Except for the native Windows smoke test, a contributor's report, these ran under
Proton on the hardware above.
A scripted run follows a pad script, or has no input at all; hand play is a person with a pad.

| Date | Kind | What it showed |
|---|---|---|
| 2026-11-15 | native Windows smoke test, 60 s, reported by a contributor | On the contributor's own hardware (the project has not run it on Windows itself), the native setup path built the known BCUS98127 02.00 executable, initialized the D3D12 renderer, rendered the front end and closed cleanly. Setup/build validation, not play. |
| 2026-11-24 | scripted, 300 s per level started directly, 420 s for a new game | With the SPU fix of patch 7120, Zordoom Prison and Meridian City, started with the game's developer level option, drew frames to the end of the run with no input; so did Kerchu City and a new game in Metropolis. Loading and drawing only, not play. |
| 2026-11-12 and 2026-11-13 | scripted, no input, 300 s per level | Started with the game's developer level option: 17 of its 19 levels loaded and drew frames to the end without a crash. About 12 to 59 frames per second over the last two minutes, 11 of the 17 under 30. Zordoom Prison and Meridian City drew their first frames, then stopped drawing (for runs with patch 7120, see the row above). Loading and drawing only, not play. |
| 2026-11-10 | scripted, two runs of 16 minutes | From an empty drive the game installs its data. A new game plays its intro and reaches Metropolis. The player then moves, jumps, swings the wrench and fires for about 11 minutes. No crash; the only error lines are the game's own script messages. |
| 2026-11-04 | scripted, five minutes each (ps3recomp v0.18.0) | A new game reaches Metropolis and goes on to Cobalia. A saved game loads into Fastoon, at 44.5 frames per second over seconds 250 to 269. No crash. |
| 2026-10-22 | by hand | An earlier build played at about 37 frames per second in Fastoon, with a DualShock 4. Alt+Enter fullscreen and in-game saving worked. |

Not reached yet: a chapter played to its end, and the port's own save loaded again after a quit.

| Game | PS3 release | State |
|---|---|---|
| Ratchet & Clank Future: Tools of Destruction | 2007 | earlier focus, work continues in another port effort; played by hand from its first level; a scripted new game from an empty install plays about 11 minutes in Metropolis without a crash; not playable through yet |
| Ratchet & Clank Future: Quest for Booty | 2008 | builds; a scripted new game from a fresh install reaches the ship deck, with about 90 seconds of scripted play without errors (one run); not playable |
| Ratchet & Clank Future: A Crack in Time | 2009 | builds (1.20 update); Clank moved in the first level, great_clock_a, in a scripted new game with ps3recomp 0.19.0 (2026-11-27); not playable yet |
| Ratchet & Clank: All 4 One | 2011 | first target: builds (1.03 update); scripted input moved the character in Luminopolis (2026-11-24), and scripted save starts reached locations 1–8 by 2026-11-30; not playable yet |
| Ratchet & Clank: Full Frontal Assault | 2012 | builds and installs its data (1.05 update); a scripted new game and a campaign save reached phoenix_ph1 and drew to the end of a 420-second run (2026-11-24); movement was not tested; not playable yet |
| Ratchet & Clank: Into the Nexus | 2013 | builds (1.01 update); Ratchet stood and walked in prison_transport (scripted new game, 2026-11-20); leaving the first room is unverified; not playable yet |
| Ratchet & Clank Collection: Ratchet & Clank 1, 2 and 3 (PS2 remasters) | 2012 | each game builds into its own program; a scripted new game reaches its first level with the player under scripted control; not playable |
| Ratchet: Deadlocked HD (PS2 remaster) | 2013 | builds; a scripted new game reached level 1 and drew to the end of the run (2026-11-24); movement was not tested; not playable yet |

Scripted runs of the Collection, 2026-11-10, one build of each game, none played by hand:

| Game | Reached | Frame rate | Result |
|---|---|---|---|
| *Ratchet & Clank 1* | Veldin, about three minutes | about 8 per second | no crash |
| *Ratchet & Clank 2* | Aranos, about a minute under control | 41 to 65 per second | no crash |
| *Ratchet & Clank 3* | Veldin, about three minutes of running, jumping and fighting | about 23 per second | no crash |

Each game's console features and whether they work in the port: [docs/FEATURE-PARITY.md](docs/FEATURE-PARITY.md).
What a release means: [docs/RELEASE-CRITERIA.md](docs/RELEASE-CRITERIA.md).

Planned work ([ROADMAP](docs/ROADMAP.md)):

- first, *Ratchet & Clank* on the Godot route: its first level boots in Godot, without audio or online;
- then its pictures, audio and saves, and play by hand;
- then the other games on the same route;
- PC options such as display settings and rebindable controls in a menu;
- online play, later on the same route ([ONLINE.md](docs/ONLINE.md));
- if it proves possible, an optional co-op mode in the style of *All 4 One* for the single-player games.

Gameplay changes stay optional.

<p align="center"><img src="assets/divider-grid.png" width="900" alt=""></p>

## Settings and known issues

In the earlier Windows builds there is no in-game settings menu. Each game keeps its own `keybinds.ini`, `display.ini` and `settings.ini`.
Display and control settings for all games go in `shared/display.ini` and `shared/keybinds.ini` in the data folder. A
key in a game's own file wins. Alt+Enter toggles fullscreen, and each game remembers its window's place and size.

Controllers: pads are read through SDL3.

- DualShock 4: played by hand (*Tools of Destruction*, 2026-10-22).
- Keyboard: default keys for every pad button, played by hand (*Tools of Destruction*, 2026-11-03).
- Mouse look: off unless `[mouse] look = on` is set in `keybinds.ini`; checked in scripted runs only.
- Other pads SDL3 supports (Xbox, DualSense, Switch Pro and others): not tested.

Known issues in *Tools of Destruction* (earlier Windows builds):

- The picture flickers inside one cave on Fastoon.
- Level loads stall while graphics pipelines are built; the game's own graphics-stall notice can show during them.
- The quit entries of the pause menu (off unless `RC_PAUSE_QUIT=1`) are drawn below the menu's box, and QUIT TO MAIN
  MENU loads the last save again.
- All 19 level starts drew to the end in scripted direct-load checks with the SPU fix (2026-11-24 follow-up).
  Campaign progression still needs a playthrough.

All known issues, with how and when each was measured: [docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md).

**Where your data goes.** The Windows setup keeps your library (`library.json`), built games, build files and logs
in its install folder. Windows games keep their saves in `gamedata\` beside the program unless you choose a saves
folder in Settings, Locations. Their settings are in `%APPDATA%\Qwark's Awakening`. The Linux launcher uses XDG data
and config folders ([Linux folders](docs/LINUX.md#folders)). Each game writes its log and any crash report to
`logs/<game>/` beside its program. The game logger redacts recognised user-folder and absolute-path patterns in
game logs and text crash reports.

**What goes online.** The port has no crash upload and no telemetry; crash reports stay on your PC. The launcher
connects to nothing on its own, only when you choose:

- The launcher zip asks before it downloads the build kit on your first Build. It shows the size and the address on
  this repository's GitHub releases. Every file is checked against a fingerprint built into the launcher. The
  installer and the full build zip already hold the kit.
- "Check for new releases" in Settings is off by default. When on, it asks GitHub's release list once at start which
  release is newest. It never downloads a release or a game update by itself.
- The launcher's own debug information is downloaded only when you press its Download button in Settings.
- The cover-art switch is off by default and not wired yet. Once it works, it will download cover images from IGDB.com.
- The Online settings are off by default and only write a settings file on your PC.

Debug information for your games is off by default; when on, each build writes it to a file beside the game. The
network and PlayStation Network functions the games call answer as a console with no connection does. This was tested
on the host, not yet in a game run, and the developer switch `PS3_NET_ONLINE` changes it. Online play is not
supported yet.

**Where releases come from.** Qwark's Awakening is made by **undecuple**: GitHub [@undecuple](https://github.com/undecuple),
Reddit [u/RelationshipNo4440](https://www.reddit.com/user/RelationshipNo4440), Discord **itekso.** on the undecuple
server, an unofficial fan work community with a forum for this project:
[discord.gg/W8fMT78Q7k](https://discord.gg/W8fMT78Q7k). Releases come only from this repository's [GitHub Releases](https://github.com/undecuple/qwarks-awakening/releases).
We never ask anyone to paste a command into PowerShell or a terminal. Anyone else offering builds, "fixes" or
donations in this project's name is not us.

<p align="center"><img src="assets/divider-orbit.png" width="900" alt=""></p>

## How it works

**The Godot route** (work in progress, *Ratchet & Clank* first; not public yet):

- PPU (main CPU code): lifted to C ahead of time from the decrypted executable and built into a library that the
  Godot engine loads; the build checks the executable by its hash. Done for *Ratchet & Clank*: the library loads in
  Godot. For players, this build is planned to run on your own PC from your own copy.
- SPU (Cell co-processor code): the game's SPU jobs become native code (planned).
- System software: the PS3 libraries the game calls become native services of the port (planned).
- Graphics: the game's drawing is taken above the PS3's graphics command stream and drawn with Godot's renderer
  (planned).
- The design goal is no emulator and no keys, needed or shipped: you supply your own disc dump and the decrypted
  executable made from your own copy.

**The earlier Windows builds** (the launcher and its releases; launcher 0.4.3 was the last release, with no more releases or fixes):

- PPU (main CPU code): lifted to C ahead of time by [ps3recomp](https://github.com/sp00nznet/ps3recomp) and
  compiled into the Windows program. No CPU emulator runs for the main game code at play time.
- SPU (Cell co-processor code): the build finds the game's SPU programs in your `EBOOT.elf` and lifts them to C
  the same way. A program not lifted yet runs in an interpreter.
- Graphics: the ps3recomp runtime translates the game's RSX command stream to Direct3D 12 as it runs.
- System software: the same runtime reimplements the PS3 libraries the game calls on PC APIs.

Native Windows source builds fetch the pinned llvm-mingw, CMake and Ninja archives and run through PowerShell and
Python; Linux builds use the Nix flake (`nix develop`, `nix develop .#win` for the MinGW-w64 cross compiler). The
recompiler is the `third_party/ps3recomp` submodule, with this port's changes in `port/patches/`. Steps:
[docs/BUILDING.md](docs/BUILDING.md).

<p align="center"><img src="assets/divider-plate.png" width="900" alt=""></p>

## Credits, licence, related projects

Licence: MIT ([LICENSE](LICENSE)). Third-party components, credits for the ps3recomp contributors whose work our
patches carry, trademarks and the no-game-content rule: [NOTICE.md](NOTICE.md).

Reusing this work, including by AI systems and automated tools: the MIT licence applies to every use, including
crawling, indexing, training and code generation. Copies or substantial portions must keep the copyright and
permission notice. We ask that derived work credits "Qwark's Awakening by undecuple" with a link to this repository.
Details: [NOTICE.md](NOTICE.md#reuse-and-attribution-including-ai-and-automated-use); citation data:
[CITATION.cff](CITATION.cff). Copying or forking the project: [docs/FORKING.md](docs/FORKING.md).

### How AI was used

This port is developed by one maintainer with AI coding agents. The agents write code, tests and documentation under
the maintainer's direction. The maintainer decides what is done, reviews the changes and merges them. Run results in
the docs give their date and how they were measured; guesses are marked `ASSUMPTION:`. The PS3 emulator RPCS3 is used
as a reference to read, never as code to copy.

### Reporting bugs and contributing

Bug reports, fixes and questions are welcome through this repository's issues; see
[CONTRIBUTING.md](.github/CONTRIBUTING.md). Security problems: [SECURITY.md](.github/SECURITY.md).

### Related projects

[ps3recomp](https://github.com/sp00nznet/ps3recomp) (MIT): the recompiler and runtime the earlier Windows builds are built on.

Sister ports, by the same maintainer and made the same way:
[Project Helghast](https://github.com/undecuple/project-helghast) (Killzone 3) and
[Project Pyrrhus](https://github.com/undecuple/project-pyrrhus) (Killzone 2). Most of this port's ps3recomp patches
come from Project Helghast's patch series. Their READMEs have their current state.

[ratchet-tod-recomp](https://github.com/Re-TeRo17/ratchet-tod-recomp) by Re-TeRo17 (MIT): a native Windows port
of *Tools of Destruction* by static recompilation on the ps3recomp toolkit, for the European disc (BCES00052).

[RACiT](https://github.com/HighDrexler/RACiT) by HighDrexler (MIT): a port of *A Crack in Time* on ps3recomp.
